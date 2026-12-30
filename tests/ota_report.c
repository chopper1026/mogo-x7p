/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include "epd_http.h"
#include "x7p_public_ota.h"
#include "x7p_public_report.h"
#include "x7p_ota_policy.h"
#include "app/upgrade_view.h"

#define EPD_FW_VERSION "0.1.1-beta.7"
#define PUBLIC_REPORT_FILE "test"
#define PUBLIC_REPORT_MAGIC 1
#define rt_tick_get() 42
#define rt_tick_from_millisecond(n) (n)
#define storage_lock() ((void)0)
#define storage_unlock() ((void)0)
#define unlink(path) ((void)0)
static struct {
    bool boot_pending_confirm;
    x7p_receipt_t receipt;
    x7p_report_t boot_report;
} s_ota;
static bool connected, storage_ok;
static int64_t now=1800000000;
static int response, posts;
static char captured[256];
static uint32_t code=10136;
static int64_t system_time_get_utc(void) { return now; }
static uint32_t epd_cloud_fw_version_code(void) { return code; }
static bool network_ready(void) { return connected; }
static bool storage_record_save(const char *path,unsigned magic,unsigned fmt,const void *data,size_t n) {
    assert(!strcmp(path,"test") && magic==1 && fmt==1 && data==&s_ota.boot_report && n==sizeof(x7p_report_t));
    return storage_ok;
}
bool epd_http_perform(const epd_http_request_t *req,epd_http_response_t *resp) {
    assert(connected && !strcmp(req->host,X7P_SITE) && !strcmp(req->method,"POST"));
    assert(!strcmp(req->path,"/api/v2/statistics/ota-events") && req->header_count==1);
    assert(req->body_size<sizeof captured && req->body_size==strlen(req->body));
    strcpy(captured,req->body);
    posts++;
    resp->status=response;
    return response!=0;
}
void epd_http_response_clear(epd_http_response_t *r) { (void)r; }
#include "report.inc"

static void pending(void) {
    memset(&s_ota,0,sizeof s_ota);
    assert(x7p_report_start(&s_ota.boot_report,true,"12345678123442348234123456789012",EPD_FW_VERSION,10136,now));
    s_ota.boot_report.routes=X7P_DIRECT;
    s_ota.boot_pending_confirm=true;
    storage_ok=true;
}
int main(void) {
    assert(upgrade_hit(EPD_OTA_AVAILABLE,UPGRADE_VIEW_CONFIRM,true,false,342,800)==UPGRADE_SHARE_ONCE);
    assert(upgrade_hit(EPD_OTA_AVAILABLE,UPGRADE_VIEW_SHARE,true,false,342,800)==UPGRADE_SHARE_ONCE);
    assert(upgrade_hit(EPD_OTA_AVAILABLE,UPGRADE_VIEW_CONFIRM,true,false,500,936)==UPGRADE_DOWNLOAD);
    assert(upgrade_hit(EPD_OTA_AVAILABLE,UPGRADE_VIEW_SHARE,true,false,60,936)==UPGRADE_LATER);
    assert(upgrade_hit(EPD_OTA_PAUSED,UPGRADE_VIEW_MAIN,true,false,342,450)==UPGRADE_CONFIRM);
    pending();
    confirm_boot_worker();
    assert(!posts && s_ota.boot_pending_confirm);
    connected=true;
    response=503;
    confirm_boot_worker();
    assert(posts==1 && s_ota.receipt.delay==15000 && s_ota.boot_pending_confirm);
    response=204;
    confirm_boot_worker();
    assert(posts==2 && !s_ota.boot_pending_confirm && strstr(captured,"\"outcome\":\"INSTALLED\""));
    pending();
    --code;
    confirm_boot_worker();
    assert(posts==3 && !s_ota.boot_pending_confirm && strstr(captured,"VERSION_MISMATCH"));
    pending();
    storage_ok=false;
    confirm_boot_worker();
    assert(posts==3 && !s_ota.boot_pending_confirm);
    pending();
    s_ota.boot_report.attempts=2;
    confirm_boot_worker();
    assert(posts==3 && !s_ota.boot_pending_confirm);
    pending();
    now+=86400;
    confirm_boot_worker();
    assert(posts==3 && !s_ota.boot_pending_confirm);
    puts("PASS opt-in, result verification, offline, expiry and retry budget");
}
