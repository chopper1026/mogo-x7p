// SPDX-License-Identifier: GPL-3.0-only
#include "weather_http.h"
#include "epd_http_stream.h"
#include "epd_memory.h"
#include "mbedtls/sha256.h"
#include "wlan_service.h"
#ifndef MOGO_HOST
#include "battery.h"
#endif
#include <string.h>
#include <strings.h>

static bool net_cancelled(void *ctx) {
    const unsigned *stop=ctx;
    return stop && __atomic_load_n(stop,__ATOMIC_ACQUIRE)!=0;
}
bool component_net_acquire(component_net_t *lease,const unsigned *cancel) {
    if (!lease) return false;
    lease->active=false;
    if (net_cancelled((void *)cancel)) return false;
    wlan_lease_t wlan={0};
    if (wlan_service_lease_acquire(&wlan)!=RT_EOK) return false;
    if (!wlan_service_lease_wait_ready(&wlan,30000,net_cancelled,(void *)cancel)) {
        wlan_service_lease_release(&wlan);
        return false;
    }
    lease->active=true;
    return true;
}
void component_net_release(component_net_t *lease) {
    if (!lease || !lease->active) return;
    lease->active=false;
    wlan_lease_t wlan={.active=true};
    wlan_service_lease_release(&wlan);
}
bool component_auto_network_ready(void) {
#ifndef MOGO_HOST
    battery_snapshot_t bat={0};
    battery_get_snapshot(&bat);
    if (bat.running && bat.percentage_valid && bat.percentage<10 &&
        !(bat.usb_present || (bat.charge_valid && bat.charging))) return false;
#endif
    wlan_radio_status_t radio={0};
    if (wlan_service_radio_status(&radio)==RT_EOK && radio.connected) return true;
    return wlan_service_has_saved_network();
}

bool weather_submit(void (*run)(void *),void *arg) {
    rt_thread_t thread=epd_thread_create_psram("mogo_wx",run,arg,32768,24,10);
    if (!thread) return false;
    if (rt_thread_startup(thread)==RT_EOK) return true;
    rt_thread_delete(thread);
    return false;
}
bool weather_digest(const uint8_t *body,size_t size,uint8_t digest[32]) {
    return mbedtls_sha256_ret(body,size,digest,0)==0;
}
typedef struct {
    uint8_t *data;
    size_t used,limit;
    const unsigned *stop;
    int64_t utc;
    bool date_seen;
} receiver_t;

static bool header(void *ctx,const char *name,const char *value) {
    receiver_t *r=ctx;
    if (!strcasecmp(name,"Date")) {
        r->utc=r->date_seen?0:weather_http_date(value);
        r->date_seen=true;
    }
    return true;
}
static bool cancelled(void *ctx) {
    return __atomic_load_n(((receiver_t *)ctx)->stop,__ATOMIC_ACQUIRE)!=0;
}
static epd_http_stream_action_t receive(void *ctx,const unsigned char *data,size_t n,bool *valid) {
    receiver_t *r=ctx;
    if (cancelled(ctx)) return EPD_HTTP_STREAM_CANCEL;
    if (n>r->limit-r->used) return EPD_HTTP_STREAM_ERROR;
    if (n) memcpy(r->data+r->used,data,n);
    r->used+=n;
    *valid=n>0;
    return EPD_HTTP_STREAM_CONTINUE;
}

#define WX_BASE "/api/v2/components"
#define WX_PATH WX_BASE "/weather/"
static bool weather_path(const char *p) {
    return !strcmp(p,WX_BASE) || !strcmp(p,WX_PATH "auto-location") ||
        !strncmp(p,WX_PATH "locations?q=",sizeof(WX_PATH "locations?q=")-1) ||
        !strncmp(p,WX_PATH "forecast?locationId=",sizeof(WX_PATH "forecast?locationId=")-1);
}
static bool release_path(const char *p) {
    const char *roots[]={"/api/v2/theme-releases/","/api/v2/nav-background-releases/",
                         "/api/v2/weather-background-releases/"};
    for (unsigned i=0;i<3;i++) {
        if (strncmp(p,roots[i],strlen(roots[i]))) continue;
        const char *part=p+strlen(roots[i]);
        return !strcmp(part,"index") || (!strncmp(part,"objects/",8) && strlen(part+8)==64 &&
               strspn(part+8,"0123456789abcdef")==64);
    }
    return false;
}
static bool safe_path(const char *path) {
    if (!path) return false;
    for (const unsigned char *p=(const unsigned char *)path;*p;p++)
        if (*p<=32 || *p>=127 || *p=='\\' || *p=='#') return false;
    size_t n=strcspn(path,"?");
    const char *dots=strstr(path,"..");
    return !memchr(path,'%',n) && (!dots || (size_t)(dots-path)>=n);
}
bool component_edge_allowed(const char *path) {
    return safe_path(path) && (weather_path(path) || release_path(path));
}
static bool public_background(const char *path) {
    const char *header=WX_BASE "/theme-backgrounds",*weather=WX_PATH "backgrounds";
    return !strcmp(path,header) || !strcmp(path,weather) || !strcmp(path,WX_BASE "/theme-backgrounds?slot=nav") ||
        !strncmp(path,WX_BASE "/theme-backgrounds/",sizeof(WX_BASE "/theme-backgrounds/")-1) ||
        !strncmp(path,WX_PATH "backgrounds/",sizeof(WX_PATH "backgrounds/")-1);
}
static bool transport_error(const char *stage) {
    return stage && (!strcmp(stage,"dns") || !strcmp(stage,"network-changed") ||
        !strcmp(stage,"tcp-connect") ||
        !strcmp(stage,"tcp-select") || strstr(stage,"timeout") || !strcmp(stage,"request-write") ||
        !strcmp(stage,"status-read") || !strcmp(stage,"body-read") || !strcmp(stage,"chunk-read") ||
        !strcmp(stage,"headers-read") || !strcmp(stage,"body-eof"));
}
weather_status_t component_get(asset_route_t route,const char *path,uint8_t *body,size_t limit,
        size_t *size,int64_t *utc,const unsigned *cancel,asset_result_t *result) {
    *result=(asset_result_t){0};
    *size=0;
    if (utc) *utc=0;
    if (!path || !limit || !*component_host()) return WX_NO_CHANNEL;
    if (route==ASSET_EDGE) {
        if (!component_edge_allowed(path)) return WX_FAILED;
    } else if (route!=ASSET_PRIMARY || !safe_path(path) ||
               !(weather_path(path) || release_path(path) || public_background(path))) return WX_FAILED;
    bool wx=weather_path(path);
    wlan_radio_status_t radio={0};
    if (wlan_service_radio_status(&radio)!=RT_EOK || !radio.connected) return WX_OFFLINE;
    receiver_t r={.data=body,.limit=limit,.stop=cancel};
    if (cancelled(&r)) return WX_FAILED;
    bool ok;
    if (route==ASSET_EDGE) {
        ok=component_edge_get(path,body,limit,&r.used,cancel,&result->status);
        result->retry=!ok && (!result->status || result->status==200);
    } else {
        epd_http_header_t headers[]={{"User-Agent","Mogo-X7pro/1.0"},{"X-Mogo-Device","x7p"}};
        epd_http_stream_request_t req={
            .struct_size=sizeof(req),.version=EPD_HTTP_STREAM_VERSION,.options=EPD_HTTP_STREAM_FIRST_BODY_DATA,
            .host=component_host(),.port=443,.path=path,.method="GET",.headers=headers,.header_count=2,
            .body_limit=limit,.connect_timeout_ms=10000,.first_data_timeout_ms=12000,
            .idle_timeout_ms=8000,.total_timeout_ms=30000,.cancelled=cancelled,.on_header=utc?header:NULL,
            .on_body=receive,.user=&r
        };
        epd_http_stream_response_t res={.struct_size=sizeof(res),.version=EPD_HTTP_STREAM_VERSION};
        for (unsigned attempt=0;attempt<2;attempt++) {
            r.used=0; r.utc=0; r.date_seen=false;
            memset(&res,0,sizeof res);
            res.struct_size=sizeof(res);
            res.version=EPD_HTTP_STREAM_VERSION;
            ok=epd_http_stream_perform(&req,&res);
            if (ok || cancelled(&r) || attempt>0) break;
            if (!res.stage || (strcmp(res.stage,"network-changed") && strcmp(res.stage,"dns"))) break;
            if (wlan_service_radio_status(&radio)!=RT_EOK || !radio.connected) break;
#ifndef MOGO_HOST
            rt_thread_mdelay(400);
#endif
        }
        if (res.verify_flags || (res.stage && !strcmp(res.stage,"tls-verify"))) return WX_FAILED;
        result->status=res.status;
        ok=ok && res.http_complete && r.used==res.body_bytes && !res.error_body_truncated;
        result->retry=!ok && transport_error(res.stage) && (!res.status || res.status==200);
    }
    if (cancelled(&r)) { result->retry=false; return WX_FAILED; }
    if (result->status>=500 && result->status<600) {
        char code[65]={0};
        if (wx && r.used) weather_error_code((const char *)body,r.used,code,sizeof code);
        result->retry=!code[0];
        if (!strcmp(code,"CITY_SELECTION_REQUIRED")) return WX_SELECT_CITY;
    }
    if (!ok || !r.used || result->status!=200) return WX_FAILED;
    *size=r.used;
    if (utc && route==ASSET_PRIMARY) *utc=r.utc;
    return WX_READY;
}
#ifdef MOGO_HOST
extern uint32_t component_ms(void);
#else
static uint32_t component_ms(void) { return (uint32_t)((uint64_t)rt_tick_get()*1000/RT_TICK_PER_SECOND); }
#endif
/* Only the serialized weather worker owns the hold. Never route background
 * manifests or image URLs through the plain weather proxy. */
weather_status_t weather_get(const char *path,uint8_t *body,size_t limit,size_t *size,int64_t *utc,const unsigned *cancel) {
    static bool hold;
    static uint32_t since;
    if (hold && component_ms()-since>=900000u) hold=false;
    bool edge=hold && weather_path(path);
    asset_result_t res;
    weather_status_t state=component_get(edge?ASSET_EDGE:ASSET_PRIMARY,path,body,limit,size,utc,cancel,&res);
    if (!res.retry || !weather_path(path) || __atomic_load_n(cancel,__ATOMIC_ACQUIRE)) return state;
    hold=false;
    state=component_get(edge?ASSET_PRIMARY:ASSET_EDGE,path,body,limit,size,utc,cancel,&res);
    if (!edge && state==WX_READY) { hold=true; since=component_ms(); }
    return state;
}
