// SPDX-License-Identifier: GPL-3.0-only
/* Exercise the production downloader with fragmented responses in the native test's private card. */
#include "storage_file.h"
#undef STORAGE_SD_ROOT
#define STORAGE_SD_ROOT "card"
static rt_tick_t rt_tick_get(void) { return 42; }
#include "../../src/port/font_download.c"
#include <assert.h>

static unsigned requests;
static enum { CANCEL, BAD, SUCCESS } reply;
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
    (void)temporary;
    return open(path,flags,0600);
}
bool storage_file_owned_close(int fd) { return close(fd)==0; }
bool epd_http_stream_perform(const epd_http_stream_request_t *r,epd_http_stream_response_t *res) {
    assert(r->port==443 && r->body_limit==MAX_FONT && !strcmp(r->method,"GET") && strstr(r->path,RECOMMENDED_FONT));
    ++requests;
    assert(guard.held && font_download_busy());
    if (reply==CANCEL) {
        font_download_cancel();
        assert(r->cancelled(r->user));
        return false;
    }
    if (reply==SUCCESS && requests==1) { res->status=503; return false; }
    FILE *source=fopen(DIRECTORY "/source","rb");
    assert(source);
    uint8_t buf[3713];
    while (res->body_bytes<MIN_FONT) {
        memset(buf,0,sizeof buf);
        if (reply==SUCCESS) (void)fread(buf,1,sizeof buf,source);
        bool valid=false;
        assert(r->on_body(r->user,buf,sizeof buf,&valid)==EPD_HTTP_STREAM_CONTINUE && valid);
        res->body_bytes+=sizeof buf;
    }
    fclose(source);
    res->status=200;
    res->http_complete=true;
    return true;
}
void test_font_download(void) {
    assert(!rename(TARGET,DIRECTORY "/source"));
    assert(font_download_start() && !font_download_success() && requests==1 && absent());
    reply=BAD;
    requests=0;
    assert(font_download_start() && !font_download_success() && requests==4 && absent());
    reply=SUCCESS;
    requests=0;
    assert(font_download_start() && font_download_success() && requests==2 && !absent());
    assert(font_download_kib()>=4096 && !guard.held && !font_download_busy());
    assert(font_download_start() && !font_download_success() && requests==2);
    for (unsigned i=0;i<4;i++) {
        char name[96];
        snprintf(name,sizeof name,DIRECTORY "/.lxgw-0000002a-%u.part",i);
        assert(access(name,F_OK)!=0);
    }
    puts("PASS recommended font: cancel, invalid body, mirror failover, existing file and cleanup");
}
