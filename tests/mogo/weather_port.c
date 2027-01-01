// SPDX-License-Identifier: GPL-3.0-only
/* Exercise the firmware request, stream callbacks and completion policy with
 * a deferred worker and a loopback-only TLS transport. */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <curl/curl.h>
#include "sleep_guard.h"
#include "epd_http_stream.h"
#ifdef __APPLE__
#include <CommonCrypto/CommonDigest.h>
#else
#include <openssl/sha.h>
#endif

const char *theme_public_key(void) { return getenv("THEME_PUBLIC"); }
const char *wx_scenario="ok";
static void (*pending)(void *);
static void *arg;
static sleep_guard_owner_t *guard;
enum { RT_EOK=0 };
typedef int rt_thread_t;
typedef struct { bool connected; } wlan_radio_status_t;
typedef struct { bool active; } wlan_lease_t;
static bool wx_lease_active, wx_temp_wifi;
static unsigned wx_lease_acquires, wx_lease_releases;
static int wlan_service_radio_status(wlan_radio_status_t *s) {
    if (!strcmp(wx_scenario,"offline") || !strcmp(wx_scenario,"no-wifi")) s->connected=false;
    else if (!strcmp(wx_scenario,"auto-wifi")) s->connected=wx_temp_wifi;
    else s->connected=true;
    return RT_EOK;
}
static bool wlan_service_has_saved_network(void) {
    return strcmp(wx_scenario,"no-wifi")!=0;
}
static int wlan_service_lease_acquire(wlan_lease_t *lease) {
    assert(lease && !wx_lease_active);
    lease->active=false;
    if (!strcmp(wx_scenario,"no-wifi")) return -1;
    lease->active=true;
    wx_lease_active=true;
    ++wx_lease_acquires;
    if (!strcmp(wx_scenario,"auto-wifi")) wx_temp_wifi=true;
    return RT_EOK;
}
static bool wlan_service_lease_wait_ready(wlan_lease_t *lease,uint32_t timeout_ms,
                                          bool (*cancelled)(void *),void *ctx) {
    assert(lease && lease->active && wx_lease_active && timeout_ms>=10000);
    if (cancelled && cancelled(ctx)) return false;
    return strcmp(wx_scenario,"offline")!=0;
}
static void wlan_service_lease_release(wlan_lease_t *lease) {
    if (!lease || !lease->active) return;
    assert(wx_lease_active);
    lease->active=false;
    wx_lease_active=false;
    wx_temp_wifi=false;
    ++wx_lease_releases;
}
static int epd_thread_create_psram(const char *name,void (*run)(void *),void *ctx,int stack,int priority,int slice) {
    assert(name && stack>=16384 && priority && slice && !pending);
    pending=run;
    arg=ctx;
    return 1;
}
static int rt_thread_startup(int t) { assert(t); return RT_EOK; }
static void rt_thread_delete(int t) { (void)t; assert(false); }
static int mbedtls_sha256_ret(const uint8_t *data,size_t n,uint8_t *digest,int short_form) {
    assert(!short_form);
#ifdef __APPLE__
    return CC_SHA256(data,(CC_LONG)n,digest)?0:-1;
#else
    return SHA256(data,n,digest)?0:-1;
#endif
}
#include "../../src/port/weather_http.c"

const char *component_host(void) { return !strcmp(wx_scenario,"unset")?"":"localhost"; }
bool sleep_guard_acquire_drain(sleep_guard_owner_t *owner) {
    assert(!guard);
    guard=owner;
    return true;
}
void sleep_guard_release(sleep_guard_owner_t *owner) {
    assert(owner==guard);
    guard=NULL;
}
void weather_run_pending(void) {
    assert(pending && guard);
    pending(arg);
    pending=NULL;
    assert(!guard && !wx_lease_active && wx_lease_acquires==wx_lease_releases);
}
unsigned weather_lease_acquires(void) { return wx_lease_acquires; }
bool weather_temp_wifi_on(void) { return wx_temp_wifi; }
typedef struct {
    const epd_http_stream_request_t *req;
    size_t size;
} stream_t;
static size_t headers_received(char *p,size_t width,size_t count,void *ctx) {
    stream_t *s=ctx;
    size_t n=width*count;
    if (n==37 && !memcmp(p,"Date: ",6) && s->req->on_header) {
        char value[30]={0};
        memcpy(value,p+6,29);
        if (!s->req->on_header(s->req->user,"Date",value)) return 0;
    }
    return n;
}
static size_t deliver(char *p,size_t width,size_t count,void *ctx) {
    stream_t *s=ctx;
    size_t bytes=width*count;
    for (size_t i=0;i<bytes;) {
        size_t n=bytes-i>113?113:bytes-i;
        bool valid=false;
        if (s->req->on_body(s->req->user,(unsigned char *)p+i,n,&valid)!=EPD_HTTP_STREAM_CONTINUE) return 0;
        assert(valid);
        s->size+=n;
        i+=n;
    }
    return bytes;
}
bool test_mimo_stream(const epd_http_stream_request_t *,epd_http_stream_response_t *);
bool epd_http_stream_perform(const epd_http_stream_request_t *req,epd_http_stream_response_t *res) {
    if (!strcmp(req->host,"api.xiaomimimo.com")) return test_mimo_stream(req,res);
    assert(!strcmp(req->host,"localhost") && req->port==443 && !strcmp(req->method,"GET"));
    assert(req->header_count==2 && req->body_limit && req->total_timeout_ms<=30000);
    CURL *c=curl_easy_init();
    assert(c);
    char url[900],line[192];
    snprintf(url,sizeof(url),"https://127.0.0.1:%d%s",atoi(getenv("WX_PORT")),req->path);
    struct curl_slist *headers=NULL;
    for (unsigned i=0;i<req->header_count;i++) {
        snprintf(line,sizeof(line),"%s: %s",req->headers[i].name,req->headers[i].value);
        headers=curl_slist_append(headers,line);
    }
    snprintf(line,sizeof(line),"Test-Scenario: %s",wx_scenario);
    headers=curl_slist_append(headers,line);
    stream_t stream={req,0};
    curl_easy_setopt(c,CURLOPT_URL,url);
    curl_easy_setopt(c,CURLOPT_PROXY,"");
    curl_easy_setopt(c,CURLOPT_HTTPHEADER,headers);
    curl_easy_setopt(c,CURLOPT_TIMEOUT,5L);
    curl_easy_setopt(c,CURLOPT_CAINFO,getenv("WX_CA"));
    curl_easy_setopt(c,CURLOPT_HEADERFUNCTION,headers_received);
    curl_easy_setopt(c,CURLOPT_HEADERDATA,&stream);
    curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,deliver);
    curl_easy_setopt(c,CURLOPT_WRITEDATA,&stream);
    CURLcode rc=curl_easy_perform(c);
    long code=0;
    curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,&code);
    curl_slist_free_all(headers);
    curl_easy_cleanup(c);
    res->status=(int)code;
    res->body_bytes=stream.size;
    res->verify_flags=!strcmp(wx_scenario,"tls");
    res->http_complete=rc==CURLE_OK && strcmp(wx_scenario,"short");
    return rc==CURLE_OK;
}

uint32_t edge_ms;
uint32_t component_ms(void) { return edge_ms; }
bool component_signed(void) { return !strncmp(wx_scenario,"mirror",6); }
/* Exercise the production nonblocking HTTP client over loopback. */
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <time.h>
#include "component_origin.h"
#undef COMPONENT_EDGE
#undef COMPONENT_PORT
#define COMPONENT_EDGE "127.0.0.1"
#define COMPONENT_PORT atoi(getenv("EDGE_PORT"))
#define closesocket close
#define lwip_ioctl ioctl
typedef uint32_t rt_tick_t;
static rt_tick_t rt_tick_get(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC,&ts);
    return (rt_tick_t)(ts.tv_sec*1000+ts.tv_nsec/1000000);
}
#define rt_tick_from_millisecond(x) (x)
#define component_edge_get loopback_http
#include "../../src/port/component_edge.c"
#undef component_edge_get
static unsigned edge_calls;
bool component_edge_get(const char *path,uint8_t *body,size_t limit,size_t *size,const unsigned *stop,int *status) {
    edge_calls++;
    if (!strcmp(wx_scenario,"edge-down")) return false;
    return loopback_http(path,body,limit,size,stop,status);
}
void test_weather_routes(void) {
    uint8_t buf[2048];
    int64_t utc=0;
    unsigned stop=0;
    size_t n;
    asset_result_t res;
    unsigned initial=edge_calls;
    assert(component_get(ASSET_EDGE,"/api/v2/ota",buf,sizeof buf,&n,&utc,&stop,&res)==WX_FAILED);
    assert(component_get(ASSET_EDGE,WX_PATH "backgrounds",buf,sizeof buf,&n,&utc,&stop,&res)==WX_FAILED);
#define CATALOG() weather_get(WX_BASE,buf,sizeof buf,&n,&utc,&stop)
    wx_scenario="tls";
    assert(CATALOG()==WX_FAILED);
    wx_scenario="business";
    assert(CATALOG()==WX_SELECT_CITY);
    wx_scenario="gateway";
    stop=1;
    assert(CATALOG()==WX_FAILED && edge_calls==initial);
    stop=0;
    assert(CATALOG()==WX_READY && !utc && edge_calls==initial+1);
    wx_scenario="ok";
    edge_ms=899999;
    assert(CATALOG()==WX_READY && !utc && edge_calls==initial+2);
    edge_ms++;
    assert(CATALOG()==WX_READY && utc>0 && edge_calls==initial+2);
    wx_scenario="gateway";
    assert(CATALOG()==WX_READY && !utc);
    wx_scenario="edge-down";
    assert(CATALOG()==WX_READY && utc>0 && edge_calls==initial+4);
    wx_scenario="ok";
#undef CATALOG
    puts("PASS read-only weather fallback, 15-minute hold, no edge clock, TLS, business errors and cancellation");
}
