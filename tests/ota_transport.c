/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <fcntl.h>
#include <strings.h>
#include <unistd.h>
#include "epd_http_stream.h"
#include "epd_ota.h"
#include "x7p_public_ota.h"
#include "x7p_ota_policy.h"
#include "x7p_public_report.h"
#ifdef X7P_PUBLIC_OTA
static bool share;
#endif

#define OTA_WRITE_BUF_SIZE 4
#define STORAGE_SD 1
#define rt_snprintf snprintf
#define rt_mutex_take(m,t) ((void)0)
#define rt_mutex_release(m) ((void)0)
#define rt_thread_mdelay(ms) ((void)0)
#define storage_lock() ((void)0)
#define storage_unlock() ((void)0)
#define epd_power_notify() ((void)0)

static struct {
    bool cancel_requested, pause_requested;
    unsigned card_session, downloaded_bytes, total_bytes, revision;
} s_ota;
static unsigned calls, card, auth;
static enum { SUFFIX, RESTART, WRONG, MISSING, DUPLICATE, PAUSE, CANCEL, SWAP,
              EXHAUSTED, CERTIFICATE, UNAUTHORIZED, COMPACT, IGNORED, BAD_PREFIX, RECONNECT } scenario;
static bool storage_card_io_available(void) { return true; }
static bool storage_session_valid(int volume,unsigned session) { return volume==1 && session==card; }
static bool network_ready(void) { return scenario!=RECONNECT; }
static void wlan_service_lease_release(int *lease) { *lease=0; }
static bool ota_acquire_network(int *lease,epd_http_cancelled_fn cancel,void *user) {
    assert(!*lease && !cancel(user));
    *lease=2;
    return true;
}
#ifndef X7P_PUBLIC_OTA
static const char *epd_device_id_get(void) { return "fixture"; }
static bool epd_cloud_download_auth(const char *path,char *stamp,char *sig) {
    assert(!strcmp(path,"/lab"));
    ++auth;
    strcpy(stamp,"1");
    strcpy(sig,"signature");
    return true;
}
#endif
#include "callbacks.inc"

bool epd_http_stream_perform(const epd_http_stream_request_t *r,epd_http_stream_response_t *res) {
    bool valid=false;
    unsigned i=calls++;
    assert(i<4 && !r->cancelled(r->user));
#ifdef X7P_PUBLIC_OTA
    assert(!strcmp(r->host,i%2?X7P_CNB:X7P_SITE));
    assert(!strcmp(r->path,i%2?X7P_CNB_ROOT "77.zip":X7P_SITE_ROOT "77.zip"));
    unsigned start=share && !(i%2);
    if (start) {
        assert(r->header_count && !strcmp(r->headers[0].name,"X-Mogo-Ota-Task"));
        assert(!strcmp(r->headers[0].value,"12345678-1234-4234-8234-123456789012"));
    }
    if (i%2 || !share)
        for (size_t k=0;k<r->header_count;k++) assert(!strcmp(r->headers[k].name,"Range"));
#else
    assert(auth==calls && !strcmp(r->host,"lab"));
    unsigned start=3;
#endif
    if (scenario>=COMPACT && scenario<=BAD_PREFIX) {
        assert(r->header_count==start+1 && !strcmp(r->headers[start].name,"Range"));
        assert(!strcmp(r->headers[start].value,i?"bytes=3-5":"bytes=0-5") && r->body_limit==12);
        if (i && scenario==IGNORED) {
            res->status=200;
            assert(r->on_body(r->user,(const unsigned char *)"abcdef123456",12,&valid)==EPD_HTTP_STREAM_COMPLETE);
            res->protocol_complete=true;
            return true;
        }
        res->status=206;
        if (!r->on_header(r->user,"Content-Range",i?"bytes 3-5/12":
                          scenario==BAD_PREFIX?"bytes 0-6/12":"bytes 0-5/12")) return false;
        assert(r->on_body(r->user,(const unsigned char *)(i?"def":"abc"),3,&valid)==EPD_HTTP_STREAM_CONTINUE);
        res->http_complete=i!=0;
        return res->http_complete;
    }
    if (scenario==EXHAUSTED) { res->status=503; return false; }
    if (scenario==CERTIFICATE) { res->verify_flags=1; return false; }
    if (scenario==UNAUTHORIZED) { res->status=401; return false; }
    res->status=200;
    if (!i) {
        assert(r->header_count==start);
        assert(r->on_body(r->user,(const unsigned char *)"abcde",5,&valid)==EPD_HTTP_STREAM_CONTINUE);
        if (scenario==PAUSE) s_ota.pause_requested=true;
        if (scenario==CANCEL) s_ota.cancel_requested=true;
        if (scenario==SWAP) ++card;
        return false;
    }
    assert(i==1 && !strcmp(r->headers[start].name,"Range") && !strcmp(r->headers[start].value,"bytes=5-"));
    assert(r->header_count==(start?5:1));
    const char *body="abcdefgh";
    if (scenario!=RESTART) {
        res->status=206;
        body+=5;
        if (scenario!=MISSING && !r->on_header(r->user,"Content-Range",
                scenario==WRONG?"bytes 4-7/8":"bytes 5-7/8")) return false;
        if (scenario==DUPLICATE && !r->on_header(r->user,"Content-Range","bytes 5-7/8")) return false;
    }
    if (r->on_body(r->user,(const unsigned char *)body,strlen(body),&valid)!=EPD_HTTP_STREAM_CONTINUE)
        return false;
    res->http_complete=true; return true;
}

static void download(void) {
    int connection=1,*lease=&connection;
    unsigned port=443, existing=0;
    const char *part_path="test.part";
    int fd=open(part_path,O_WRONLY|O_CREAT|O_TRUNC,0600);
    assert(fd>=0);
    const char *host="lab";
    char dl_path[192]="/lab";
    epd_ota_offer_t offer={.release_id=77,.package_size=8,.package_sha256="12345678901234567890"};
    const x7p_compact_t *compact = &(x7p_compact_t){0};
    if (scenario>=COMPACT && scenario<=BAD_PREFIX)
        compact=&(x7p_compact_t){.full_size=12,.prefix=6,.tail_size=2,.tail="gh"};
    uint8_t wbuf[OTA_WRITE_BUF_SIZE];
    calls=auth=0;
    memset(&s_ota,0,sizeof(s_ota));
    s_ota.total_bytes=8;
    s_ota.card_session=card=1;
#ifdef X7P_PUBLIC_OTA
    x7p_report_t active,*report=&active;
    const char *random="12345678123442348234123456789012";
    assert(x7p_report_start(report,share,random,"0.1.1-beta.7",77,1800000000)==share);
#endif
#include "download.inc"
#ifdef X7P_PUBLIC_OTA
    char json[256];
    if (!share || scenario==CERTIFICATE || scenario==EXHAUSTED) {
        assert(!report->routes && !x7p_report_body(report,1800000001,X7P_INSTALLED,json,sizeof json));
    } else if (scenario==SUFFIX) {
        assert(report->routes==(X7P_DIRECT|X7P_MIRROR));
        assert(x7p_report_body(report,1800000001,X7P_SOURCE_ONLY,json,sizeof json));
        assert(strstr(json,"OFFICIAL_CNB") && !strstr(json,"outcome"));
        assert(x7p_report_body(report,1800000001,X7P_INSTALLED,json,sizeof json));
        assert(strstr(json,"\"consent\":true") && strstr(json,"\"outcome\":\"INSTALLED\""));
        assert(!x7p_report_body(report,1800086400,X7P_INSTALLED,json,sizeof json));
        report->routes=X7P_MIRROR;
        assert(x7p_report_body(report,1800000001,X7P_VERSION_MISMATCH,json,sizeof json));
        assert(strstr(json,"\"source\":\"CNB\"") && strstr(json,"VERSION_MISMATCH"));
        report->version[0]='"';
        assert(!x7p_report_body(report,1800000001,X7P_INSTALLED,json,sizeof json));
    }
#endif
    bool short_ok=scenario==COMPACT || scenario==IGNORED;
    assert(ok==(scenario==SUFFIX || scenario==RESTART || scenario==RECONNECT || short_ok));
    if (scenario==RECONNECT) assert(connection==2);
    assert(calls==(scenario==EXHAUSTED?4:scenario<=DUPLICATE || scenario==RECONNECT || short_ok?2:1));
    fd=open(part_path,O_RDONLY);
    char buf[16]={0};
    ssize_t n=read(fd,buf,sizeof(buf));
    assert(n==(ssize_t)ctx.written_total && n<=8 && !memcmp(buf,"abcdefgh",n));
    if (scenario==PAUSE || scenario==WRONG || scenario==MISSING || scenario==DUPLICATE) assert(n==5);
    close(fd);
}
int main(void) {
#ifdef X7P_PUBLIC_OTA
    assert(x7p_download_retry(0,404,false,false,false));
#else
    assert(!x7p_download_retry(0,404,false,false,false));
#endif
    for (scenario=SUFFIX;scenario<=RECONNECT;scenario++) {
#ifndef X7P_PUBLIC_OTA
        if (scenario>=COMPACT && scenario<=BAD_PREFIX) continue;
#endif
#ifdef X7P_PUBLIC_OTA
        share=true;
        download();
        share=false;
#endif
        download();
    }
    puts("PASS OTA resume, reconnect, fallback, bad ranges, card change, pause and retry limits");
}
