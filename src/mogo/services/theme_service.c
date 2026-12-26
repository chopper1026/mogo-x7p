// SPDX-License-Identifier: GPL-3.0-only
#include "theme_service.h"
#include "theme_bg_release.h"
#include "system_time.h"
#if __has_include("x7p_lab_config.h")
#include "x7p_lab_config.h"
#endif
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "display/theme_draw.h"
#include "weather_http.h"
#include "cover/thumbnail.h"
#include "mogo_memory.h"
#include "sleep_guard.h"
#include "storage_file.h"
#include <stdio.h>
#include <string.h>

#define API "/api/v2/components/theme-backgrounds"
enum { PACK=0x31504742, PREF=0x31464742, CATALOG=0x31434742 };
typedef struct {
    uint32_t magic,revision,rows,count,rotation;
    char code[THEME_BG_CODE_MAX];
    uint8_t slot[THEME_BG_MAX_ITEMS];
    /* No serialized bool, pointer or variable offset from the card. */
    struct { char key[THEME_BG_CODE_MAX],name[THEME_BG_NAME_MAX],subtitle[THEME_BG_SUBTITLE_MAX]; } info[THEME_BG_MAX_ITEMS];
    uint32_t crc[THEME_BG_MAX_ITEMS],header_crc;
    uint8_t data[];
} pack_t;
struct theme_job {
    unsigned stop,done,progress;
    theme_failure_t failure;
    size_t capacity;
    sleep_guard_owner_t guard;
    theme_request_t request;
    weather_status_t status;
    bool nav;
    uint32_t session;
    theme_bg_catalog_t catalog;
    theme_bg_catalog_pack_t pack;
    char path[144];
    const char *prefs;
    theme_bg_release_t release;
    bool mirror,signed_route,unreachable;
    int http_status;
    char key[THEME_BG_CODE_MAX];
    unsigned downloaded,skipped,failed;
    uint8_t *body;
    size_t size;
};
static bool ready(uint32_t session) {
    return storage_card_io_available() && storage_session_valid(STORAGE_SD,session);
}
static bool running(const theme_job_t *j) {
    return !__atomic_load_n(&j->stop,__ATOMIC_ACQUIRE);
}
static unsigned rows(bool nav) { return nav?THEME_BG_NAV_HEIGHT:THEME_BG_HEIGHT; }
static unsigned bytes(bool nav) { return rows(nav)*THEME_BG_WIDTH/2; }
static bool path_for(const theme_layer_t *l,const char *code,char path[144]) {
    if (!theme_bg_identifier_valid(code)) return false;
    int n=snprintf(path,144,"%s/%s-%s.bin",l->directory,l->nav?"nav":"head",code);
    return n>0 && n<144;
}
static bool get(theme_job_t *j,const char *path,size_t limit) {
    if (!running(j)) return false;
    if (limit>j->capacity) {
        mogo_free(j->body);
        j->body=mogo_alloc(limit);
        j->capacity=j->body?limit:0;
        if (!j->body) { j->failure=THEME_MEMORY; return false; }
    }
    asset_result_t res;
    j->status=component_get(j->mirror?ASSET_EDGE:ASSET_PRIMARY,path,j->body,limit,&j->size,NULL,&j->stop,&res);
    j->http_status=res.status;
    j->unreachable=res.retry;
    if (j->status!=WX_READY) return false;
    j->status=WX_FAILED;
    return running(j) && j->size && j->size<=limit;
}
static bool matches(theme_job_t *j,const char *hex) {
    uint8_t hash[32];
    char digest[65];
    if (!weather_digest(j->body,j->size,hash)) return false;
    theme_bg_sha256_hex(hash,digest);
    return !strcmp(digest,hex);
}
bool component_accept_version(const char *prefs,uint64_t version) {
    char path[144];
    int n=snprintf(path,sizeof path,component_signed()?"%s.official.ver":"%s.ver",prefs);
    if (n<1 || (size_t)n>=sizeof path) return false;
    uint64_t floor=0;
    struct stat st;
    storage_lock();
    bool ok=storage_file_recover(path);
    if (ok && stat(path,&st)==0) ok=storage_record_load(path,0x31564742,1,&floor,sizeof floor);
    else if (ok) ok=errno==ENOENT || errno==-ENOENT;

    ok=ok && version>=floor && (version==floor ||
        storage_record_save(path,0x31564742,1,&version,sizeof version));
    storage_unlock();
    return ok;
}
static bool signed_index(theme_job_t *j) {
    const char *key=theme_public_key();
    int64_t now=system_time_get_utc();
    j->failure=THEME_INDEX;
    if (!get(j,j->nav?NAV_RELEASE_ROOT "index":THEME_RELEASE_INDEX,THEME_RELEASE_LIMIT)) return false;
    return running(j) && (j->nav?nav_bg_release_verify:theme_bg_release_verify)
        ((char *)j->body,j->size,key,now,&j->release) &&
        component_accept_version(j->prefs,j->release.version);
}
static bool begin_release(theme_job_t *j) {
    j->signed_route=component_signed() && weather_clock_valid(system_time_get_utc());
    if (!j->signed_route || signed_index(j)) return true;
    if (j->nav && j->http_status==404) {
        j->signed_route=false;
        return true;
    }
    if (!j->unreachable || !running(j)) return false;
    j->mirror=true;
    return signed_index(j);
}
static bool current(theme_job_t *j) {
    int64_t now=system_time_get_utc();
    return now>=j->release.issued && now<j->release.expires;
}
static bool object(theme_job_t *j,const char *primary,const char *digest,size_t limit) {
    if (!j->signed_route) return get(j,primary,limit);
    if (!digest || !current(j)) return false;
    char expected[65],path[144];
    strcpy(expected,digest);
    snprintf(path,sizeof path,"%sobjects/%s",j->nav?NAV_RELEASE_ROOT:THEME_RELEASE_ROOT,expected);
    if (!get(j,path,limit)) {
        if (j->mirror || !j->unreachable || !running(j)) return false;
        /* Bind the whole request to the same catalog/pack across origins. */
        char pin[65],pack_pin[65]={0};
        const char *code=j->request==THEME_CATALOG?NULL:j->pack.code;
        const char *before=theme_bg_release_digest(&j->release,code);
        if (!before) return false;
        strcpy(pin,before);
        if (!code && j->pack.code[0]) strcpy(pack_pin,expected);
        j->mirror=true;
        if (!signed_index(j)) return false;
        const char *after=theme_bg_release_digest(&j->release,code);
        if (!after || strcmp(pin,after)) return false;
        if (pack_pin[0]) {
            after=theme_bg_release_digest(&j->release,j->pack.code);
            if (!after || strcmp(pack_pin,after)) return false;
        }
        if (!get(j,path,limit)) return false;
    }
    if (!current(j) || !matches(j,expected)) { j->failure=THEME_HASH; return false; }
    return true;
}
static bool image(theme_job_t *j,const theme_bg_pack_manifest_item_t *item,uint8_t *dst) {
    if (!ready(j->session)) { j->status=WX_NO_CARD; return false; }
    j->failure=THEME_ART;
    if (!object(j,item->url,item->sha256,item->size_bytes)) return false;
    j->failure=THEME_HASH;
    if (j->size!=item->size_bytes || (!j->signed_route && !matches(j,item->sha256))) return false;
    j->failure=THEME_DECODE;
    if (!theme_bg_png_valid_for_height(rows(j->nav),j->body,j->size)) return false;
    cover_image_t im={0};
    if (!cover_portrait(j->body,j->size,&im)) return false;
    bool ok=im.width==THEME_BG_WIDTH && im.height==rows(j->nav);
    if (ok) theme_pack_gray8(im.gray,im.width,im.height,dst);
    mogo_free(im.gray);
    return ok;
}
static bool commit(theme_job_t *j,const void *data,size_t size) {
    j->status=WX_STORAGE;
    return running(j) && ready(j->session) &&
           storage_file_replace_session(j->path,data,size,j->session);
}
// One decoded tile at a time. Close before each HTTPS request, and never
// publish the partial bundle. Offset zero is reserved for its final index.
static bool write_part(theme_job_t *j,const char *part,size_t offset,const void *data,size_t size) {
    storage_lock();
    struct stat st;
    bool ok=running(j) && ready(j->session) && !storage_file_writers(part) &&
            !stat(part,&st) && S_ISREG(st.st_mode) && (!offset || (size_t)st.st_size==offset);
    int fd=ok?storage_file_owned_open(part,O_WRONLY,true):-1;
    ok=fd>=0 && (!offset || lseek(fd,offset,SEEK_SET)==(off_t)offset);
    storage_unlock();
    for (size_t i=0;ok && i<size;) {
        size_t n=size-i>4096?4096:size-i;
        storage_lock();
        ok=running(j) && ready(j->session) && write(fd,(const uint8_t *)data+i,n)==(ssize_t)n;
        storage_unlock();
        i+=n;
    }
    storage_lock();
    ok=ok && running(j) && ready(j->session) && !fsync(fd);
    if (fd>=0 && !storage_file_owned_close(fd)) ok=false;
    storage_unlock();
    if (!ok) j->status=WX_STORAGE;
    return ok;
}
/* The v1 prefix stays readable. A footer binds the source PNG digests to the
 * decoded slots, so partial updates never require all pixels in RAM. */
typedef struct {
    char sha[THEME_BG_MAX_ITEMS][65];
    uint32_t header_crc,crc;
} sources_t;
static bool unpack(const pack_t *,const char *,bool,theme_gallery_t *);
static bool read_item(FILE *,const pack_t *,unsigned,uint8_t *);
static bool manifest(theme_job_t *j,theme_bg_pack_manifest_t *m) {
    char path[128];
    snprintf(path,sizeof path,API "/%s",j->pack.code);
    j->failure=THEME_NETWORK;
    if (!object(j,path,theme_bg_release_digest(&j->release,j->pack.code),THEME_BG_BODY_LIMIT)) return false;
    j->failure=THEME_METADATA;
    bool ok=(j->nav?theme_bg_nav_pack_manifest_parse:theme_bg_pack_manifest_parse)
        ((char *)j->body,j->size,j->pack.code,m);
    if (!ok || m->height!=rows(j->nav) || m->revision<j->pack.revision ||
        (!j->nav && m->rotation!=j->pack.rotation)) return false;
    if (!m->enabled || !m->item_count) { j->status=m->enabled?WX_EMPTY:WX_DISABLED; return false; }
    if (j->nav) m->rotation=THEME_BG_ROTATION_DAILY;
    for (unsigned i=1;i<m->item_count;i++) {
        theme_bg_pack_manifest_item_t tmp=m->items[i];
        unsigned p=i;
        while (p && m->items[p-1].order>tmp.order) { m->items[p]=m->items[p-1]; p--; }
        m->items[p]=tmp;
    }
    return true;
}
static bool describe(const theme_bg_pack_manifest_t *m,pack_t *b) {
    memset(b,0,sizeof *b);
    b->magic=PACK;
    b->rows=m->height;
    b->rotation=m->rotation;
    b->revision=m->revision;
    strcpy(b->code,m->code);
    bool solar=m->rotation==THEME_BG_ROTATION_SOLAR_TERM;
    b->count=solar?THEME_BG_TERM_COUNT:m->item_count;
    for (unsigned i=0;i<m->item_count;i++) {
        const theme_bg_pack_manifest_item_t *it=&m->items[i];
        unsigned k=solar?(unsigned)theme_bg_term_find_key(it->key):i;
        if (k>=b->count || b->info[k].key[0]) return false;
        strcpy(b->info[k].key,it->key);
        strcpy(b->info[k].name,it->name);
        strcpy(b->info[k].subtitle,it->subtitle);
    }
    b->header_crc=storage_crc32(b,offsetof(pack_t,header_crc));
    return true;
}
static bool read_index(const char *path,const char *code,bool nav,pack_t *b,sources_t *hashes) {
    bool ok=false;
    theme_gallery_t *v=mogo_calloc(1,sizeof *v);
    storage_lock();
    FILE *f=v && storage_card_io_available() && storage_file_recover(path)?fopen(path,"rb"):NULL;
    if (f) {
        ok=fread(b,1,sizeof *b,f)==sizeof *b && unpack(b,code,nav,v);
        if (ok && hashes) {
            if (fseek(f,-(long)sizeof *hashes,SEEK_END) || fread(hashes,1,sizeof *hashes,f)!=sizeof *hashes ||
                hashes->header_crc!=b->header_crc || hashes->crc!=storage_crc32(hashes,offsetof(sources_t,crc)))
                memset(hashes,0,sizeof *hashes);
        }
        if (fclose(f)) ok=false;
    }
    storage_unlock();
    mogo_free(v);
    if (!ok) memset(b,0,sizeof *b);
    return ok;
}
static bool reuse(theme_job_t *j,const pack_t *old,unsigned k,uint8_t *pixels) {
    storage_lock();
    FILE *f=running(j) && ready(j->session)?fopen(j->path,"rb"):NULL;
    bool ok=f && read_item(f,old,k,pixels);
    if (f && fclose(f)) ok=false;
    storage_unlock();
    return ok;
}
static bool install(theme_job_t *j,theme_bg_pack_manifest_t *m) {
    if (!manifest(j,m)) return false;
    unsigned stride=bytes(j->nav);
    pack_t *b=mogo_calloc(1,sizeof *b),*old=mogo_calloc(1,sizeof *old);
    sources_t *src=mogo_calloc(1,sizeof *src),*prev=mogo_calloc(1,sizeof *prev);
    uint8_t *dst=mogo_alloc(stride);
    bool ok=false;
    if (!b || !dst || !old || !src || !prev) { j->failure=THEME_MEMORY; goto finish; }
    if (!describe(m,b)) goto finish;
    read_index(j->path,m->code,j->nav,old,prev);
    char part[160];
    snprintf(part,sizeof part,"%s.part",j->path);
    ok=running(j) && ready(j->session) && storage_file_replace_session(part,b,sizeof *b,j->session);
    if (!ok) j->status=WX_STORAGE;
    unsigned stored=0;
    bool one=j->request==THEME_ITEM;
    theme_failure_t reason=THEME_NONE;
    for (unsigned i=0;ok && i<m->item_count;i++) {
        theme_bg_pack_manifest_item_t *it=&m->items[i];
        unsigned k=b->rotation==THEME_BG_ROTATION_SOLAR_TERM?(unsigned)theme_bg_term_find_key(it->key):i;
        unsigned prior=0;
        while (prior<old->count && strcmp(old->info[prior].key,it->key)) prior++;
        bool local=prior<old->count && old->slot[prior] && reuse(j,old,prior,dst);
        bool want=!one || !strcmp(j->key,it->key);
        if (want) {
            __atomic_store_n(&j->progress,one?257u:((i+1)<<8)|m->item_count,__ATOMIC_RELEASE);
            if (local && !memcmp(prev->sha[prior],it->sha256,65)) j->skipped++;
            else if (image(j,it,dst)) {
                strcpy(src->sha[k],it->sha256);
                j->downloaded++;
                local=true;
            } else {
                reason=j->failure;
                j->failed++;
                if (!running(j) || !ready(j->session) || j->status==WX_OFFLINE ||
                    j->failure==THEME_INDEX || j->unreachable) { ok=false; break; }
            }
        }
        if (!local) continue;
        if (!src->sha[k][0]) memcpy(src->sha[k],prev->sha[prior],65);
        ok=write_part(j,part,sizeof *b+stored*stride,dst,stride);
        b->slot[k]=++stored;
        b->crc[k]=storage_crc32(dst,stride);
    }
    if (ok && !(j->downloaded+j->skipped)) {
        ok=false;
        if (!j->failed) j->status=WX_EMPTY;
    }
    if (j->failed) j->failure=reason;
    size_t size=sizeof *b+stride*stored;
    src->header_crc=b->header_crc=storage_crc32(b,offsetof(pack_t,header_crc));
    src->crc=storage_crc32(src,offsetof(sources_t,crc));
    if (ok) ok=write_part(j,part,size,src,sizeof *src) && write_part(j,part,0,b,sizeof *b);
    storage_lock();
    if (ok) {
        struct stat st;
        ok=running(j) && ready(j->session) && !storage_file_writers(part) &&
           !stat(part,&st) && (size_t)st.st_size==size+sizeof *src && storage_file_commit(part,j->path);
        if (!ok) j->status=WX_STORAGE;
    }
    if (!ok && ready(j->session) && !storage_file_writers(part)) (void)unlink(part);
    storage_unlock();
finish:
    mogo_free(dst);
    mogo_free(old);
    mogo_free(src);
    mogo_free(prev);
    mogo_free(b);
    return ok && !j->failed;
}
static weather_status_t work(theme_job_t *j) {
    if (j->request==THEME_CLEAR) return commit(j,"",0)?WX_CLEARED:WX_STORAGE;
    if (!begin_release(j)) return j->status;
    theme_bg_pack_manifest_t *m=mogo_alloc(sizeof *m);
    if (!m) { j->failure=THEME_MEMORY; return WX_FAILED; }
    if (j->request==THEME_CATALOG) {
        j->failure=THEME_NETWORK;
        if (!object(j,j->nav?API "?slot=nav":API,j->release.catalog,THEME_BG_BODY_LIMIT)) goto done;
        j->failure=THEME_METADATA;
        if (!(j->nav?theme_bg_nav_catalog_parse:theme_bg_catalog_parse)((char *)j->body,j->size,&j->catalog))
            goto done;
        pack_t *meta=mogo_alloc(sizeof *meta);
        if (!meta) { j->failure=THEME_MEMORY; goto done; }
        for (unsigned i=0;i<j->catalog.pack_count && running(j) && ready(j->session);i++) {
            j->pack=j->catalog.packs[i];
            if (!j->pack.enabled || (!j->nav && !strcmp(j->pack.code,THEME_BG_DEFAULT_PACK))) continue;
            char path[208];
            snprintf(path,sizeof path,"%s/%s-%s.bin.meta",j->path,j->nav?"nav":"head",j->pack.code);
            if (!manifest(j,m) || !describe(m,meta) || !running(j) ||
                !storage_file_replace_session(path,meta,sizeof *meta,j->session)) j->failed++;
        }
        mogo_free(meta);
        j->status=!ready(j->session)?WX_NO_CARD:j->catalog.pack_count?WX_READY:WX_EMPTY;
    } else if (install(j,m)) j->status=WX_SYNCED;
done:
    mogo_free(m);
    return j->status;
}
static void run_theme(void *ctx) {
    theme_job_t *j=ctx;
    if (!running(j)) j->status=WX_IDLE;
    else if (j->request==THEME_CLEAR) j->status=work(j);
    else {
        component_net_t net={0};
        if (!component_net_acquire(&net,&j->stop)) {
            j->failure=THEME_NETWORK;
            j->status=WX_OFFLINE;
        } else {
            j->status=running(j)?work(j):WX_IDLE;
            component_net_release(&net);
        }
    }
    mogo_free(j->body);
    sleep_guard_release(&j->guard);
    __atomic_store_n(&j->done,1,__ATOMIC_RELEASE);
}
bool theme_start(theme_service_t *s,bool nav,theme_request_t request,unsigned index,const char *key) {
    if (s->job) return false;
    s->failure=THEME_NONE;
    s->position=s->total=0;
    theme_layer_t *l=nav?&s->menu:&s->header;
    s->status=WX_FAILED;
    s->downloaded=s->skipped=s->failed=0;
    if (request!=THEME_CATALOG && index>=l->catalog.pack_count) return false;
    if (request==THEME_ITEM && (!key || !theme_bg_identifier_valid(key))) return false;
    if (request!=THEME_CLEAR && !component_host()[0]) { s->status=WX_NO_CHANNEL; return false; }
    if (!storage_card_io_available()) { s->status=WX_NO_CARD; return false; }
    theme_job_t *j=mogo_calloc(1,sizeof *j);
    if (!j) { s->failure=THEME_MEMORY; return false; }
    j->guard.id="mogo_themes";
    j->request=request;
    if (request==THEME_ITEM) strcpy(j->key,key);
    j->nav=nav;
    j->session=storage_card_session();
    j->prefs=l->prefs;
    j->status=WX_FAILED;
    if (request==THEME_CATALOG) snprintf(j->path,sizeof j->path,"%s",l->directory);
    if (request!=THEME_CATALOG) {
        j->pack=l->catalog.packs[index];
        if (request!=THEME_CLEAR && !j->pack.enabled) { s->status=WX_DISABLED; goto fail; }
        if (!path_for(l,j->pack.code,j->path)) goto fail;
    }
    if (!sleep_guard_acquire_drain(&j->guard)) goto fail;
    if (!weather_submit(run_theme,j)) { sleep_guard_release(&j->guard); goto fail; }
    s->status=APP_WEATHER_LOADING;
    s->job=j;
    return true;
fail:
    mogo_free(j);
    return false;
}
void theme_cancel(theme_service_t *s) {
    if (s->job) __atomic_store_n(&s->job->stop,1,__ATOMIC_RELEASE);
}

static bool valid_choice(const theme_choice_t *c) {
    return c->mode<=THEME_BG_MODE_OFF && memchr(c->code,0,sizeof c->code) &&
        memchr(c->key,0,sizeof c->key) && theme_bg_identifier_valid(c->code) &&
        (c->mode!=THEME_BG_MODE_FIXED || theme_bg_identifier_valid(c->key));
}
static void invalidate(theme_layer_t *l) {
    mogo_free(l->pixels);
    l->pixels=NULL;
    l->name[0]=l->active_key[0]=0;
    l->session=0;
}
bool theme_choose(theme_layer_t *l,theme_bg_mode_t mode,const char *code,const char *key) {
    if ((unsigned)mode>THEME_BG_MODE_OFF || !theme_bg_identifier_valid(code) ||
        (key && !theme_bg_identifier_valid(key))) return false;
    theme_choice_t next={.mode=mode};
    strcpy(next.code,code);
    if (key) strcpy(next.key,key);
    if (!valid_choice(&next) || !storage_record_save(l->prefs,PREF,1,&next,sizeof next)) return false;
    l->choice=next;
    invalidate(l);
    return true;
}
static bool catalog_io(theme_layer_t *l,theme_bg_catalog_t *cat,bool write) {
    char path[144];
    int n=snprintf(path,sizeof path,"%s.list",l->prefs);
    if (n<1 || (size_t)n>=sizeof path) return false;
    if (write) return storage_record_save(path,CATALOG,1,cat,sizeof *cat);
    if (!storage_record_load(path,CATALOG,1,cat,sizeof *cat) ||
        cat->pack_count>THEME_BG_MAX_PACKS) return false;
    for (unsigned i=0;i<cat->pack_count;i++) {
        theme_bg_catalog_pack_t *p=&cat->packs[i];
        if (!memchr(p->code,0,sizeof p->code) || !theme_bg_identifier_valid(p->code) ||
            !memchr(p->name,0,sizeof p->name) || !memchr(p->description,0,sizeof p->description)) return false;
    }
    return true;
}
void theme_init(theme_service_t *s,const char *head,const char *menu,const char *dir) {
    memset(s,0,sizeof *s);
    for (int i=0;i<2;i++) {
        theme_layer_t *l=i?&s->menu:&s->header;
        l->nav=i;
        l->directory=dir;
        l->prefs=i?menu:head;
        if (!storage_record_load(l->prefs,PREF,1,&l->choice,sizeof l->choice) || !valid_choice(&l->choice)) {
            l->choice=(theme_choice_t){.mode=i?THEME_BG_MODE_OFF:THEME_BG_MODE_AUTO};
            strcpy(l->choice.code,i?THEME_BG_NAV_PACK:THEME_BG_DEFAULT_PACK);
        }
        if (!catalog_io(l,&l->catalog,false)) {
            memset(&l->catalog,0,sizeof l->catalog);
            theme_bg_catalog_pack_t *p=l->catalog.packs;
            l->catalog.pack_count=1;
            strcpy(p->code,i?THEME_BG_NAV_PACK:THEME_BG_DEFAULT_PACK);
            strcpy(p->name,i?"黑白淡墨":"二十四节气");
            p->enabled=true;
            p->rotation=i?THEME_BG_ROTATION_DAILY:THEME_BG_ROTATION_SOLAR_TERM;
            p->total_count=i?0:THEME_BG_TERM_COUNT;
        }
    }
}
static bool unpack(const pack_t *b,const char *code,bool nav,theme_gallery_t *v) {
    if (b->magic!=PACK || b->header_crc!=storage_crc32(b,offsetof(pack_t,header_crc)) ||
        !memchr(b->code,0,sizeof b->code) || strcmp(code,b->code) || b->rows!=rows(nav) ||
        !b->count || b->count>THEME_BG_MAX_ITEMS || b->rotation>THEME_BG_ROTATION_DAILY) return false;
    for (unsigned i=0;i<b->count;i++) {
        theme_bg_item_view_t *it=&v->items[i];
        if (!b->slot[i] && !b->info[i].key[0]) continue;
        if (b->slot[i]>b->count || !memchr(b->info[i].key,0,sizeof it->key) ||
            !theme_bg_identifier_valid(b->info[i].key) || !memchr(b->info[i].name,0,sizeof it->name) ||
            !memchr(b->info[i].subtitle,0,sizeof it->subtitle)) return false;
        strcpy(it->key,b->info[i].key);
        strcpy(it->name,b->info[i].name);
        strcpy(it->subtitle,b->info[i].subtitle);
        it->installed=b->slot[i]!=0;
    }
    v->count=b->count;
    v->revision=b->revision;
    return true;
}
static bool read_item(FILE *f,const pack_t *b,unsigned i,uint8_t *dst) {
    size_t size=b->rows*THEME_BG_WIDTH/2;
    return b->slot[i] && !fseek(f,sizeof *b+size*(b->slot[i]-1),SEEK_SET) &&
        fread(dst,1,size,f)==size && storage_crc32(dst,size)==b->crc[i];
}
static void load(const theme_layer_t *l,const char *code,theme_gallery_t *v,
                 theme_layer_t *active) {
    uint32_t session=storage_card_session();
    char path[144];
    if (!ready(session) || !path_for(l,code,path)) return;
    pack_t *b=mogo_alloc(sizeof *b);
    uint8_t *pixels=mogo_alloc(bytes(l->nav));
    if (pixels && b) {
        storage_lock();
        FILE *f=ready(session) && storage_file_recover(path)?fopen(path,"rb"):NULL;
        bool ok=f && fread(b,1,sizeof *b,f)==sizeof *b && unpack(b,code,l->nav,v);
        int index=-1;
        if (ok && active) {
            index=theme_bg_resolve_pack_item(l->choice.mode,b->rotation,l->choice.key,l->term,l->day,v->items,v->count);
            ok=index>=0 && read_item(f,b,index,pixels);
        }
        if (f && fclose(f)) ok=false;
        storage_unlock();
        if (!ok || !ready(session)) theme_gallery_close(v);
        else if (active) {
            ++active->generation;
            active->pixels=pixels;
            pixels=NULL;
            strcpy(active->name,v->items[index].name);
            strcpy(active->active_key,v->items[index].key);
        }
    }
    mogo_free(pixels);
    mogo_free(b);
}
void theme_gallery_close(theme_gallery_t *v) {
    mogo_free(v->thumbs);
    memset(v,0,sizeof *v);
}
void theme_counts(theme_layer_t *l) {
    memset(l->installed,0,sizeof l->installed);
    if (!storage_card_io_available()) return;
    pack_t *b=mogo_alloc(sizeof *b);
    if (!b) return;
    for (unsigned i=0;i<l->catalog.pack_count;i++) {
        const char *code=l->catalog.packs[i].code;
        char path[144];
        if (path_for(l,code,path) && read_index(path,code,l->nav,b,NULL))
            for (unsigned k=0;k<b->count;k++) l->installed[i]+=b->slot[k]!=0;
    }
    mogo_free(b);
}
void theme_gallery(theme_gallery_t *v,const theme_layer_t *l,unsigned pack,unsigned first,unsigned count) {
    theme_gallery_close(v);
    if (pack>=l->catalog.pack_count || count>12) return;
    const char *code=l->catalog.packs[pack].code;
    char path[144],meta[160];
    if (!path_for(l,code,path)) return;
    uint32_t session=storage_card_session();
    snprintf(meta,sizeof meta,"%s.meta",path);
    pack_t *b=mogo_alloc(sizeof *b),*list=mogo_alloc(sizeof *list);
    if (!b || !list) goto done;
    bool has=read_index(path,code,l->nav,b,NULL);
    bool newer=read_index(meta,code,l->nav,list,NULL) && (!has || list->revision>b->revision);
    pack_t *display=newer?list:b;
    if (newer || has) unpack(display,code,l->nav,v);
    if (!l->nav && !strcmp(code,THEME_BG_DEFAULT_PACK)) {
        v->count=THEME_BG_TERM_COUNT;
        for (unsigned i=0;i<v->count;i++) {
            const theme_bg_term_info_t *term=theme_bg_term_at(i);
            strcpy(v->items[i].key,term->key);
            strcpy(v->items[i].name,term->name);
        }
    }
    if (!has) goto done;
    /* Only the nav gallery shows bitmap banners. Keep its four visible
     * originals in GRAY4 and scale exactly once at draw time. */
    if (l->nav && count && count<=4) v->thumbs=mogo_calloc(count,THEME_BANNER_BYTES);
    storage_lock();
    FILE *f=v->thumbs && ready(session)?fopen(path,"rb"):NULL;
    for (unsigned i=0;i<v->count;i++) {
        theme_bg_item_view_t *it=&v->items[i];
        unsigned k=0;
        while (k<b->count && strcmp(b->info[k].key,it->key)) k++;
        it->installed=k<b->count && b->slot[k];
        if (!f || !it->installed || i<first || i-first>=count) continue;
        if (!read_item(f,b,k,v->thumbs+(i-first)*THEME_BANNER_BYTES)) it->installed=false;
    }
    if (f) fclose(f);
    else { mogo_free(v->thumbs); v->thumbs=NULL; }
    storage_unlock();
done:
    if (session && !ready(session) && v->revision) theme_gallery_close(v);
    mogo_free(b);
    mogo_free(list);
}
static bool refresh(theme_layer_t *l,int32_t day,int term) {
    uint32_t session=storage_card_io_available()?storage_card_session():0;
    if (l->session==session && (l->choice.mode!=THEME_BG_MODE_AUTO ||
        (l->day==day && l->term==term))) return false;
    invalidate(l);
    l->day=day;
    l->term=term;
    l->session=session;
    if (session && l->choice.mode!=THEME_BG_MODE_OFF) {
        theme_gallery_t *v=mogo_calloc(1,sizeof *v);
        if (v) {
            load(l,l->choice.code,v,l);
            if (l->nav && l->choice.mode==THEME_BG_MODE_AUTO && l->pixels) {
                theme_choice_t fixed=l->choice;
                fixed.mode=THEME_BG_MODE_FIXED;
                strcpy(fixed.key,l->active_key);
                if (storage_record_save(l->prefs,PREF,1,&fixed,sizeof fixed)) l->choice=fixed;
            }
            mogo_free(v);
        }
    }
    return true;
}
bool theme_poll(theme_service_t *s,int32_t day,int term) {
    theme_job_t *j=s->job;
    bool changed=false;
    if (j) {
        unsigned p=__atomic_load_n(&j->progress,__ATOMIC_ACQUIRE);
        if (s->position!=(p>>8) || s->total!=(p&255)) {
            s->position=p>>8;
            s->total=p&255;
            changed=true;
        }
    }
    if (j && __atomic_load_n(&j->done,__ATOMIC_ACQUIRE)) {
        theme_layer_t *l=j->nav?&s->menu:&s->header;
        s->status=running(j)?j->status:WX_IDLE;
        s->failure=s->status==WX_FAILED?j->failure:THEME_NONE;
        s->downloaded=j->downloaded;
        s->skipped=j->skipped;
        s->failed=j->failed;
        if (s->status==WX_SYNCED && j->request==THEME_ITEM && ready(j->session) &&
            !theme_choose(l,THEME_BG_MODE_FIXED,j->pack.code,j->key)) s->status=WX_STORAGE;
        if (s->status==WX_CLEARED && l->nav && !strcmp(l->choice.code,j->pack.code) &&
            !theme_choose(l,THEME_BG_MODE_OFF,l->choice.code,NULL)) s->status=WX_STORAGE;
        if (j->request==THEME_CATALOG && (s->status==WX_READY || s->status==WX_EMPTY)) {
            if (catalog_io(l,&j->catalog,true)) l->catalog=j->catalog;
            else s->status=WX_STORAGE;
        }
        if (j->request!=THEME_CATALOG) {
            if (!ready(j->session)) s->status=WX_NO_CARD;
            invalidate(l);
        }
        mogo_free(j);
        s->job=NULL;
        changed=true;
    }
    changed|=refresh(&s->header,day,term);
    changed|=refresh(&s->menu,day,term);
    return changed;
}
