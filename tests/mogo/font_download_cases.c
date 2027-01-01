// SPDX-License-Identifier: GPL-3.0-only
/* Exercise the production downloader with fragmented responses in the native test's private card. */
#include "storage_file.h"
#undef STORAGE_SD_ROOT
#define STORAGE_SD_ROOT "card"
static rt_tick_t rt_tick_get(void) { return 42; }
static void rt_thread_mdelay(unsigned ms);
#include "../../src/port/font_download.c"
#include <assert.h>

static unsigned requests;
static enum { CANCEL, BAD, SUCCESS, OFFLINE, TLS_ERROR, RTC_ERROR } reply;
static bool clock_ready=true;
static unsigned sleeps,writes_opened;
static void rt_thread_mdelay(unsigned ms) { assert(ms==100); sleeps++; }
bool system_time_valid(void) { return clock_ready; }
bool wlan_service_lease_wait_ready(wlan_lease_t *lease,uint32_t ms,bool (*stop_cb)(void *),void *ctx) {
    assert(lease->active && ms==15000 && !stop_cb(ctx) && font_download_stage()==FONT_NET_WAIT);
    return reply!=OFFLINE;
}
bool sleep_guard_acquire_drain(sleep_guard_owner_t *owner) {
    assert(!owner->held);
    owner->held=true;
    return true;
}
void sleep_guard_release(sleep_guard_owner_t *owner) {
    assert(owner->held);
    owner->held=false;
}
bool weather_submit(void (*run)(void *),void *arg) {
    run(arg);
    return true;
}
bool storage_mkdirs(const char *path) { return !access(path,F_OK); }
int storage_file_owned_open(const char *path,int flags,bool temporary) {
    if (temporary) { assert(flags&O_EXCL); ++writes_opened; }
    return open(path,flags,0600);
}
bool storage_file_owned_close(int fd) { return close(fd)==0; }
bool test_mimo_stream(const epd_http_stream_request_t *,epd_http_stream_response_t *);
bool epd_http_stream_perform(const epd_http_stream_request_t *r,epd_http_stream_response_t *res) {
    if (!strcmp(r->host,"api.xiaomimimo.com")) return test_mimo_stream(r,res);
    assert(r->port==443 && r->body_limit==MAX_FONT && !strcmp(r->method,"GET") && strstr(r->path,RECOMMENDED_FONT));
    ++requests;
    assert(guard.held && font_download_busy() && font_download_stage()==FONT_NET_CONNECT);
    assert(font_download_mirror()>=1 && font_download_mirror()<=4);
    if (reply==TLS_ERROR) { res->verify_flags=8; return false; }
    if (reply==CANCEL) {
        font_download_cancel();
        assert(r->cancelled(r->user));
        return false;
    }
    if (reply==SUCCESS && requests==1) { res->status=503; return false; }
    const char *fixture=getenv("MOGO_FONT_FIXTURE");
    FILE *source=fopen(fixture?fixture:DIRECTORY "/source","rb");
    assert(source);
    uint8_t buf[3713];
    assert(!fseek(source,0,SEEK_END));
    size_t length=fixture?(size_t)ftell(source):MIN_FONT+1221;
    rewind(source);
    char value[32];
    snprintf(value,sizeof value,"%zu",length);
    assert(r->on_header(r->user,"Content-Length",value));
    while (res->body_bytes<length) {
        memset(buf,0,sizeof buf);
        size_t n=length-res->body_bytes;
        if (n>sizeof buf) n=sizeof buf;
        if (reply==SUCCESS) (void)fread(buf,1,n,source);
        bool valid=false;
        assert(r->on_body(r->user,buf,n,&valid)==EPD_HTTP_STREAM_CONTINUE && valid);
        res->body_bytes+=n;
        assert(font_download_stage()==FONT_NET_TRANSFER && font_download_percent()>0 &&
               font_download_percent()<100 && font_download_kib()==res->body_bytes/1024);
    }
    fclose(source);
    res->status=200;
    res->http_complete=true;
    return true;
}
void test_font_download(void (*get_from_setup)(void)) {
    assert(!rename(TARGET,DIRECTORY "/source"));
    reply=OFFLINE;
    assert(font_download_start() && font_download_stage()==FONT_NET_OFFLINE && !requests);
    reply=RTC_ERROR;
    clock_ready=false;
    assert(font_download_start() && font_download_stage()==FONT_NET_CLOCK && !requests && sleeps<=150);
    clock_ready=true;
    reply=TLS_ERROR;
    assert(font_download_start() && font_download_stage()==FONT_NET_TLS && requests==4 && absent());
    requests=0;
    reply=CANCEL;
    assert(font_download_start() && !font_download_success() && requests==1 && absent());
    assert(font_download_stage()==FONT_NET_CANCELLED);
    reply=BAD;
    requests=0;
    assert(font_download_start() && !font_download_success() && requests==4 && absent());
    assert(font_download_stage()==FONT_NET_INVALID);
    reply=SUCCESS;
    writes_opened=0;
    requests=0;
    get_from_setup();
    assert(font_download_success() && requests==2 && !absent());
    assert(writes_opened==2 && font_download_percent()==100);
    assert(font_download_kib()>=4096 && !guard.held && !font_download_busy());
    assert(font_download_start() && !font_download_success() && requests==2);
    for (unsigned i=0;i<4;i++) {
        char name[96];
        snprintf(name,sizeof name,DIRECTORY "/.lxgw-0000002a-%u.part",i);
        assert(access(name,F_OK)!=0);
    }
    puts("PASS recommended font: cancel, invalid body, mirror failover, existing file and cleanup");
}
