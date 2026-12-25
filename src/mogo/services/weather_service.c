// SPDX-License-Identifier: GPL-3.0-only
#include "weather_service.h"
#include "weather_http.h"
#include "theme_bg_release.h"
#include "cover/thumbnail.h"
#include "mogo_memory.h"
#include "sleep_guard.h"
#include "storage_file.h"
#include "system_time.h"
#include <stdio.h>
#include <string.h>

#define COMPONENTS "/api/v2/components"
#define WEATHER_API COMPONENTS "/weather/"
enum { RECORD_MAGIC=0x3157584d, ART_MAGIC=0x3141584d, PIXELS=WEATHER_BG_WIDTH*WEATHER_BG_HEIGHT,
       SCENE_BYTES=PIXELS/2, RETRY_MS=300000, AUTO_SECONDS=6*3600 };

/* A single replacement commits the complete manifest. Offsets never come from
 * URLs. A failed sync or a card change leaves the old bundle intact. */
typedef struct {
    uint32_t magic,revision,count,slot[WEATHER_BG_SCENE_COUNT],crc[WEATHER_BG_SCENE_COUNT],header_crc;
    uint8_t data[];
} bundle_t;
struct weather_job {
    unsigned done,stop;
    int64_t reference,date;
    sleep_guard_owner_t guard;
    weather_request_t request;
    weather_status_t status;
    const char *path,*prefs;
    theme_bg_release_t release;
    bool edge;
    uint32_t session;
    char query[193];
    unsigned page,total,count,known_total;
    weather_location_t results[WEATHER_CITY_LIMIT],city;
    weather_forecast_t forecast;
    uint8_t *body;
    size_t size;
};

static bool stopped(const weather_job_t *j) {
    return __atomic_load_n(&j->stop,__ATOMIC_ACQUIRE)!=0;
}
static bool card_ready(uint32_t session) {
    return storage_card_io_available() && storage_session_valid(STORAGE_SD,session);
}
/* Only the authenticated forecast may advance weather time. Do not set the
 * device RTC. A sleeping clock or a late response cannot extend serveUntil. */
int64_t weather_now(const weather_service_t *w,uint32_t ms) {
    int64_t rtc=system_time_get_utc();
    if (!weather_clock_valid(rtc)) rtc=0;
    uint32_t elapsed=ms-w->server_ms;
    if (w->server_time && elapsed<86400000u) {
        int64_t estimated=w->server_time+elapsed/1000;
        if (estimated>rtc) return estimated;
    }
    return rtc;
}
static bool get(weather_job_t *j,const char *path,size_t limit) {
    if (stopped(j)) return false;
    j->status=weather_get(path,j->body,limit,&j->size,&j->date,&j->stop);
    if (j->status!=WX_READY) return false;
    j->status=WX_FAILED; /* A response must pass its own schema before handoff. */
    return !stopped(j) && j->size && j->size<=limit;
}
static bool fetch_page(weather_job_t *j) {
    char encoded[577],path[704];
    if (!weather_url_encode(j->query,encoded,sizeof(encoded))) return false;
    weather_location_t *batch=mogo_calloc(WEATHER_SEARCH_BATCH_SIZE,sizeof(*batch));
    if (!batch) return false;
    unsigned start=j->page*WEATHER_CITY_LIMIT;
    bool ok=false;
    while (j->count<WEATHER_CITY_LIMIT) {
        unsigned i=start+j->count,request=i/WEATHER_SEARCH_BATCH_SIZE,count,total,page;
        snprintf(path,sizeof(path),WEATHER_API "locations?q=%s&page=%u&pageSize=%u",
                 encoded,request,WEATHER_SEARCH_BATCH_SIZE);
        if (!get(j,path,WEATHER_BODY_LIMIT) ||
            !weather_locations_parse((char *)j->body,j->size,batch,WEATHER_SEARCH_BATCH_SIZE,&count,&total,&page) ||
            page!=request || (j->known_total && j->known_total!=total) || (j->count && total!=j->total) || (start && start>=total)) break;
        j->total=total;
        for (unsigned k=i%WEATHER_SEARCH_BATCH_SIZE;k<count && j->count<WEATHER_CITY_LIMIT;k++)
            j->results[j->count++]=batch[k];
        if (j->count==WEATHER_CITY_LIMIT || start+j->count>=total) { ok=true; break; }
    }
    mogo_free(batch);
    return ok;
}
static bool fetch_art(weather_job_t *j,asset_route_t route,const char *path,size_t limit,asset_result_t *res) {
    j->status=component_get(route,path,j->body,limit,&j->size,NULL,&j->stop,res);
    if (j->status!=WX_READY) return false;
    j->status=WX_FAILED;
    return !stopped(j);
}
static bool valid_release(const weather_job_t *j) {
    int64_t now=system_time_get_utc();
    return !j->release.version || (now>=j->release.issued && now<j->release.expires);
}
static bool edge_object(weather_job_t *j,const char *hex,size_t limit,asset_result_t *res) {
    char path[144];
    snprintf(path,sizeof path,WEATHER_RELEASE_ROOT "objects/%s",hex);
    if (!valid_release(j)) return false;
    if (!fetch_art(j,ASSET_EDGE,path,limit,res)) return false;
    uint8_t sum[32];
    char actual[65];
    if (!weather_digest(j->body,j->size,sum)) return false;
    weather_bg_sha256_hex(sum,actual);
    return !strcmp(actual,hex) && valid_release(j);
}
static bool scene_manifest(weather_job_t *j,weather_bg_manifest_t *m) {
    asset_result_t res={0};
    if (fetch_art(j,ASSET_PRIMARY,WEATHER_API "backgrounds",WEATHER_BG_BODY_LIMIT,&res))
        return weather_bg_manifest_parse((char *)j->body,j->size,m);
    int64_t now=system_time_get_utc();
    if (!res.retry || stopped(j) || !weather_clock_valid(now) ||
        !fetch_art(j,ASSET_EDGE,WEATHER_RELEASE_ROOT "index",THEME_RELEASE_LIMIT,&res) ||
        !weather_bg_release_verify((char *)j->body,j->size,theme_public_key(),now,&j->release) ||
        !edge_object(j,j->release.catalog,WEATHER_BG_BODY_LIMIT,&res) ||
        !weather_bg_manifest_parse((char *)j->body,j->size,m)) return false;
    storage_lock();
    bundle_t old;
    FILE *f=card_ready(j->session) && storage_file_recover(j->path)?fopen(j->path,"rb"):NULL;
    bool rollback=f && fread(&old,1,sizeof old,f)==sizeof old && old.magic==ART_MAGIC &&
        old.header_crc==storage_crc32(&old,offsetof(bundle_t,header_crc)) && old.revision>m->revision;
    if (f) fclose(f);
    storage_unlock();
    j->edge=!rollback && card_ready(j->session) && !stopped(j) &&
        component_accept_version(j->prefs,j->release.version);
    return j->edge;
}
static bool fetch_scene(weather_job_t *j,const weather_bg_manifest_item_t *item,uint8_t *packed) {
    if (!card_ready(j->session)) return false;
    asset_result_t res={0};
    if (j->edge) {
        if (!edge_object(j,item->sha256,item->size_bytes,&res)) {
            if ((!res.retry && res.status!=404) || j->release.version || !fetch_art(j,ASSET_PRIMARY,item->url,item->size_bytes,&res))
                return false;
            j->edge=false;
        }
    } else if (!fetch_art(j,ASSET_PRIMARY,item->url,item->size_bytes,&res)) {
        if (!res.retry || !edge_object(j,item->sha256,item->size_bytes,&res)) return false;
        j->edge=true;
    }
    uint8_t digest[32];
    char hex[65];
    if (!card_ready(j->session) || j->size!=item->size_bytes ||
        !weather_bg_png_header_valid(j->body,j->size) || !weather_digest(j->body,j->size,digest)) return false;
    weather_bg_sha256_hex(digest,hex);
    if (strcmp(hex,item->sha256) || stopped(j)) return false;
    cover_image_t image={0};
    if (!cover_portrait(j->body,j->size,&image)) return false;
    bool ok=image.width==WEATHER_BG_WIDTH && image.height==WEATHER_BG_HEIGHT;
    if (ok) for (unsigned i=0;i<SCENE_BYTES;i++)
        packed[i]=(image.gray[2*i]&240)|(image.gray[2*i+1]>>4);
    mogo_free(image.gray);
    return ok;
}
static bool sync_scenes(weather_job_t *j) {
    weather_bg_manifest_t manifest;
    if (!scene_manifest(j,&manifest)) return false;
    if (!manifest.enabled) { j->status=WX_DISABLED; return false; }
    if (!manifest.item_count) { j->status=WX_EMPTY; return false; }
    size_t n=sizeof(bundle_t)+manifest.item_count*SCENE_BYTES;
    bundle_t *b=mogo_calloc(1,n);
    if (!b) return false;
    b->magic=ART_MAGIC;
    b->revision=manifest.revision;
    b->count=manifest.item_count;
    bool ok=true;
    for (unsigned i=0;ok && i<b->count;i++) {
        unsigned scene=manifest.items[i].scene_index;
        uint8_t *dst=b->data+i*SCENE_BYTES;
        ok=fetch_scene(j,&manifest.items[i],dst);
        if (ok) {
            b->slot[scene]=i+1;
            b->crc[scene]=storage_crc32(dst,SCENE_BYTES);
        }
    }
    b->header_crc=storage_crc32(b,offsetof(bundle_t,header_crc));
    if (ok && !stopped(j)) {
        j->status=WX_STORAGE;
        ok=card_ready(j->session) && storage_file_replace_session(j->path,b,n,j->session);
    }
    mogo_free(b);
    return ok && !stopped(j);
}

static weather_status_t request(weather_job_t *j) {
    if (j->request==WX_CLEAR) {
        /* Replace with an empty file using the same media-session transaction. */
        return !stopped(j) && card_ready(j->session) &&
               storage_file_replace_session(j->path,"",0,j->session)?WX_CLEARED:WX_STORAGE;
    }
    if (j->request==WX_SYNC) return sync_scenes(j)?WX_SYNCED:j->status;
    bool enabled,available;
    if (!get(j,COMPONENTS,WEATHER_BODY_LIMIT) ||
        !weather_catalog_parse((char *)j->body,j->size,&enabled,&available)) return j->status;
    if (!enabled) return WX_DISABLED;
    if (!available) return WX_FAILED;
    switch (j->request) {
    case WX_SEARCH: return fetch_page(j)?(j->count?WX_READY:WX_EMPTY):j->status;
    case WX_LOCATE:
        return get(j,WEATHER_API "auto-location",WEATHER_BODY_LIMIT) &&
               weather_location_parse((char *)j->body,j->size,&j->city)?WX_READY:j->status;
    case WX_FETCH: {
        char path[128];
        snprintf(path,sizeof(path),WEATHER_API "forecast?locationId=%s&maxAgeHours=%d",
                 j->city.id,WEATHER_MAX_AGE_HOURS);
        if (!get(j,path,WEATHER_BODY_LIMIT)) return j->status;
        int64_t now=j->date>j->reference?j->date:j->reference;
        if (!weather_clock_valid(now)) return WX_CLOCK;
        return weather_forecast_parse((char *)j->body,j->size,now,&j->city,&j->forecast)?WX_READY:WX_FAILED;
    }
    default: return WX_FAILED;
    }
}
static void worker(void *arg) {
    weather_job_t *j=arg;
    if (!stopped(j)) {
        if (j->request==WX_CLEAR) {
            j->status=request(j);
        } else {
            component_net_t net={0};
            if (!component_net_acquire(&net,&j->stop)) {
                j->status=WX_OFFLINE;
            } else {
                j->body=mogo_alloc(j->request==WX_SYNC?WEATHER_BG_PNG_MAX_BYTES:WEATHER_BODY_LIMIT);
                if (j->body) j->status=request(j);
                mogo_free(j->body);
                component_net_release(&net);
            }
        }
    }
    sleep_guard_release(&j->guard);
    __atomic_store_n(&j->done,1,__ATOMIC_RELEASE);
}

void weather_init(weather_service_t *w,const char *flash_path,const char *card_path) {
    memset(w,0,sizeof(*w));
    w->flash_path=flash_path;
    w->card_path=card_path;
    weather_record_t *r=&w->view.record;
    if (!storage_record_load(flash_path,RECORD_MAGIC,1,r,sizeof(*r)) || r->auto_refresh>1 ||
        r->has_city>1 || (r->has_city && !weather_location_valid(&r->city))) {
        memset(r,0,sizeof(*r));
        r->auto_refresh=1;
    }
    if (!r->has_city || r->has_forecast!=1 || !weather_forecast_valid(&r->forecast,r->forecast.fetched) ||
        memcmp(&r->forecast.location,&r->city,sizeof(r->city))) r->has_forecast=0;
}
static bool save(weather_service_t *w,const weather_record_t *next) {
    if (!storage_record_save(w->flash_path,RECORD_MAGIC,1,next,sizeof(*next))) {
        w->view.state=WX_STORAGE;
        return false;
    }
    w->view.record=*next;
    return true;
}
bool weather_toggle_auto(weather_service_t *w) {
    if (w->job) return false;
    weather_record_t next=w->view.record;
    next.auto_refresh=!next.auto_refresh;
    if (!save(w,&next)) return false;
    w->attempted=false;
    w->view.state=WX_IDLE;
    return true;
}
bool weather_select(weather_service_t *w,const weather_location_t *city,uint32_t ms) {
    if (w->job || !weather_location_valid(city)) return false;
    weather_record_t next={.has_city=1,.city=*city,.auto_refresh=w->view.record.auto_refresh};
    if (!save(w,&next)) return false;
    w->view.tomorrow=false;
    weather_release_art(&w->view);
    weather_start(w,WX_FETCH,NULL,0,ms);
    return true;
}

bool weather_start(weather_service_t *w,weather_request_t type,const char *query,unsigned page,uint32_t ms) {
    app_weather_view_t *v=&w->view;
    if (w->job || (type==WX_FETCH && !v->record.has_city)) return false;
    if (type==WX_SEARCH && (!weather_query_valid(query) || page>=WEATHER_SEARCH_TOTAL_LIMIT/WEATHER_CITY_LIMIT)) {
        v->state=WX_QUERY;
        return false;
    }
    if (type==WX_FETCH) {
        w->attempted=true;
        w->last_attempt=ms;
    }
    if ((type==WX_SYNC || type==WX_CLEAR) && !storage_card_io_available()) { v->state=WX_NO_CARD; return false; }
    if (type!=WX_CLEAR && !*component_host()) { v->state=WX_NO_CHANNEL; return false; }
    v->state=WX_FAILED;
    weather_job_t *j=mogo_calloc(1,sizeof(*j));
    if (!j) return false;
    j->guard.id="mogo_weather";
    j->status=WX_FAILED;
    j->session=storage_card_session();
    j->path=w->card_path;
    j->prefs=w->flash_path;
    j->request=type;
    j->reference=weather_now(w,ms);
    j->city=v->record.city;
    j->page=page;
    if (type==WX_SEARCH) {
        strcpy(j->query,query);
        if (page && !strcmp(query,w->query)) j->known_total=v->result_total;
    }
    if (!sleep_guard_acquire_drain(&j->guard)) { mogo_free(j); return false; }
    if (!weather_submit(worker,j)) {
        sleep_guard_release(&j->guard);
        mogo_free(j);
        return false;
    }
    w->job=j;
    v->bg_busy=type==WX_SYNC;
    v->state=APP_WEATHER_LOADING;
    return true;
}
void weather_cancel(weather_service_t *w) {
    if (w->job) __atomic_store_n(&w->job->stop,1,__ATOMIC_RELEASE);
}

static uint8_t count_installed_scenes(const char *path,uint32_t session);

bool weather_poll(weather_service_t *w,uint32_t ms,bool auto_allowed) {
    weather_job_t *j=w->job;
    app_weather_view_t *v=&w->view;
    if (j) {
        if (!__atomic_load_n(&j->done,__ATOMIC_ACQUIRE)) return false;
        w->job=NULL;
        v->bg_busy=false;
        if (j->request==WX_SYNC || j->request==WX_CLEAR) {
            weather_release_art(v);
            uint32_t session=storage_card_io_available()?storage_card_session():0;
            if (!session) v->bg_installed=0;
            else {
                storage_lock();
                v->bg_installed=count_installed_scenes(w->card_path,session);
                storage_unlock();
            }
        }
        v->state=stopped(j)?WX_IDLE:j->status;
        if (v->state==WX_DISABLED && j->request==WX_FETCH && v->record.has_forecast) {
            weather_record_t next=v->record;
            next.has_forecast=0;
            memset(&next.forecast,0,sizeof(next.forecast));
            save(w,&next);
        }
        if (v->state==WX_READY) {
            if (j->request==WX_LOCATE) weather_select(w,&j->city,ms);
            if (j->request==WX_FETCH) {
                weather_record_t next=v->record;
                next.has_forecast=1;
                next.forecast=j->forecast;
                int64_t current=weather_now(w,ms);
                if (j->date>current) {
                    w->server_time=j->date;
                    w->server_ms=ms;
                    current=j->date;
                }
                if (weather_forecast_valid(&next.forecast,current)) save(w,&next);
                else v->state=WX_FAILED;
            }
        }
        if (j->request==WX_SEARCH && (v->state==WX_READY || v->state==WX_EMPTY)) {
            strcpy(w->query,j->query);
            v->result_count=j->count;
            v->result_page=j->page;
            v->result_total=j->total;
            memcpy(v->results,j->results,sizeof(v->results));
        }
        mogo_free(j);
        return true;
    }
    if (!auto_allowed || !v->record.has_city || !v->record.auto_refresh ||
        (w->attempted && (uint32_t)(ms-w->last_attempt)<RETRY_MS)) return false;
    int64_t now=weather_now(w,ms);
    if (v->record.has_forecast && weather_forecast_valid(&v->record.forecast,now) &&
        now-v->record.forecast.fetched<AUTO_SECONDS && weather_day_for(&v->record.forecast,now,true)) return false;
    if (!component_auto_network_ready()) return false;
    weather_status_t old=v->state;
    return weather_start(w,WX_FETCH,NULL,0,ms) || v->state!=old;
}

void weather_release_art(app_weather_view_t *v) {
    mogo_free(v->packed);
    v->packed=NULL;
    v->scene=WEATHER_SCENE_NEUTRAL;
    v->session=0;
}
static uint8_t count_installed_scenes(const char *path,uint32_t session) {
    if (!path || !card_ready(session) || !storage_file_recover(path)) return 0;
    FILE *file=fopen(path,"rb");
    if (!file) return 0;
    bundle_t h;
    uint8_t installed=0;
    if (fread(&h,1,sizeof(h),file)==sizeof(h) && h.magic==ART_MAGIC &&
        h.count<=WEATHER_BG_SCENE_COUNT &&
        h.header_crc==storage_crc32(&h,offsetof(bundle_t,header_crc))) {
        for (unsigned i=0;i<WEATHER_BG_SCENE_COUNT;i++)
            if (h.slot[i] && h.slot[i]<=h.count) installed++;
    }
    fclose(file);
    return installed;
}
static uint8_t *load_scene(const char *path,uint32_t session,unsigned index) {
    if (index>=WEATHER_BG_SCENE_COUNT || !card_ready(session) || !storage_file_recover(path)) return NULL;
    FILE *file=fopen(path,"rb");
    if (!file) return NULL;
    bundle_t h;
    uint8_t *p=NULL;
    if (fread(&h,1,sizeof(h),file)==sizeof(h) && h.magic==ART_MAGIC && h.count<=WEATHER_BG_SCENE_COUNT &&
        h.header_crc==storage_crc32(&h,offsetof(bundle_t,header_crc)) && h.slot[index] && h.slot[index]<=h.count &&
        !fseek(file,sizeof(h)+(h.slot[index]-1)*SCENE_BYTES,SEEK_SET)) p=mogo_alloc(SCENE_BYTES);
    bool ok=p && fread(p,1,SCENE_BYTES,file)==SCENE_BYTES && storage_crc32(p,SCENE_BYTES)==h.crc[index];
    if (fclose(file) || !ok || !card_ready(session)) { mogo_free(p); return NULL; }
    return p;
}
void weather_prepare_art(weather_service_t *w,int64_t now) {
    app_weather_view_t *v=&w->view;
    const weather_day_t *day=v->record.has_forecast?weather_day_for(&v->record.forecast,now,v->tomorrow):NULL;
    weather_scene_t scene=day?weather_scene(day->code):WEATHER_SCENE_NEUTRAL;
    uint32_t session=storage_card_io_available()?storage_card_session():0;
    if (v->session==session && v->scene==scene) return;
    bool session_changed=v->session!=session;
    weather_release_art(v);
    v->scene=scene;
    v->session=session;
    if (!session) {
        v->bg_installed=0;
        return;
    }
    if (session_changed || scene!=WEATHER_SCENE_NEUTRAL) {
        storage_lock();
        if (session_changed) v->bg_installed=count_installed_scenes(w->card_path,session);
        if (scene!=WEATHER_SCENE_NEUTRAL) v->packed=load_scene(w->card_path,session,scene-WEATHER_SCENE_SUN);
        storage_unlock();
    }
}
