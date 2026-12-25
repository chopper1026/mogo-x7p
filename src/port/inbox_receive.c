// SPDX-License-Identifier: GPL-3.0-only
#include "services/inbox.h"
#include "mogo_memory.h"
#include "storage_file.h"
#include "sleep_guard.h"
#include "epd_memory.h"
#include "epd_json.h"
#include "epd_http_stream.h"
#include "epd_device_id.h"
#include "cloud/epd_cloud.h"
#include "cloud/epd_ota.h"
#include "portal/portal.h"
#include "wlan_service.h"
#include "mbedtls/sha256.h"
#include <cJSON.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

#define INBOX_API "/api/v1/inbox/"
#ifndef INBOX_ROOT
#define INBOX_ROOT STORAGE_SD_ROOT
#endif
#define PART_DIR INBOX_ROOT "/.mogo-x7p/inbox"
enum { BLOCK=4096 };

static sleep_guard_owner_t guard={.id="mogo_inbox"};
static unsigned busy,stop,progress,phase;
static inbox_list_t *list;
static inbox_item_t item;
static uint32_t session;
static bool listing;
static inbox_phase_t finished;

bool inbox_available(void) { return epd_cloud_is_configured(); }
bool inbox_busy(void) { return __atomic_load_n(&busy,__ATOMIC_ACQUIRE)!=0; }
void inbox_cancel(void) { __atomic_store_n(&stop,1,__ATOMIC_RELEASE); }
static bool stopped(void) { return __atomic_load_n(&stop,__ATOMIC_ACQUIRE)!=0; }
static bool current(void) {
    return storage_card_io_available() && storage_session_valid(STORAGE_SD,session);
}
static bool cancelled(void *user) { (void)user; return stopped() || !current(); }
static void stage(inbox_phase_t next) {
    __atomic_store_n(&progress,0,__ATOMIC_RELEASE);
    __atomic_store_n(&phase,next,__ATOMIC_RELEASE);
}
inbox_status_t inbox_poll(void) {
    if (!inbox_busy()) return (inbox_status_t){finished,0};
    return (inbox_status_t){__atomic_load_n(&phase,__ATOMIC_ACQUIRE),
                            __atomic_load_n(&progress,__ATOMIC_ACQUIRE)};
}
const inbox_list_t *inbox_results(void) { return inbox_busy()?NULL:list; }
void inbox_release(void) {
    if (inbox_busy()) { inbox_cancel(); return; }
    mogo_free(list);
    list=NULL;
}

static inbox_phase_t request(const char *path,const char *payload) {
    char *body=NULL;
    int status=0;
    size_t n=0;
    cJSON *root=NULL;
    inbox_phase_t result=IB_FAILED;
    bool ok=epd_cloud_signed_request(payload?"POST":"GET",path,payload,payload?strlen(payload):0,
        payload?"application/json":NULL,NULL,&status,&body,&n);
    if (ok && status==200 && body) {
        result=IB_BAD_LIST;
        // cJSON strings cannot represent embedded NUL characters.
        if (!memchr(body,0,n) && !strstr(body,"\\u0000") && epd_json_parse(body,n,&root)==EPD_JSON_OK) {
            if (!payload) result=inbox_decode(list,root)?IB_LIST:IB_BAD_LIST;
            else {
                const cJSON *receipt=cJSON_GetObjectItemCaseSensitive(root,"received");
                if (cJSON_IsString(receipt) && !strcmp(receipt->valuestring,item.id)) result=IB_DONE;
            }
        }
    }
    if (root) epd_json_delete(root);
    if (body) epd_app_free(body);
    return result;
}

typedef struct {
    const char *part;
    unsigned char *buffer;
    uint32_t written,used;
    bool failed;
    epd_http_stream_response_t response;
} download_t;

// No open handle and no card lock between callbacks. Only append to our exact prefix.
static bool flush_block(download_t *d) {
    if (!d->used) return true;
    storage_lock();
    struct stat st;
    bool ok=!cancelled(NULL) && !storage_file_writers(d->part) && !stat(d->part,&st) &&
            S_ISREG(st.st_mode) && st.st_size==d->written;
    int fd=ok?storage_file_owned_open(d->part,O_WRONLY|O_APPEND,true):-1;
    ok=fd>=0 && write(fd,d->buffer,d->used)==(ssize_t)d->used;
    if (fd>=0 && !storage_file_owned_close(fd)) ok=false;
    storage_unlock();
    if (!ok) { d->failed=true; return false; }
    d->written+=d->used;
    d->used=0;
    __atomic_store_n(&progress,d->written,__ATOMIC_RELEASE);
    return true;
}

static epd_http_stream_action_t receive(void *arg,const unsigned char *data,size_t n,bool *valid) {
    download_t *d=arg;
    if (cancelled(NULL)) return EPD_HTTP_STREAM_CANCEL;
    if (d->response.status!=200 || n>item.size-d->written-d->used) return EPD_HTTP_STREAM_ERROR;
    if (valid) *valid=true;
    while (n) {
        size_t part=BLOCK-d->used;
        if (part>n) part=n;
        memcpy(d->buffer+d->used,data,part);
        d->used+=part;
        data+=part;
        n-=part;
        if (d->used==BLOCK && !flush_block(d)) return EPD_HTTP_STREAM_ERROR;
    }
    return EPD_HTTP_STREAM_CONTINUE;
}

static inbox_phase_t download(const char *part,unsigned char *buffer) {
    char host[128],prefix[64],path[160],timestamp[24],signature[65];
    uint16_t port=0;
    if (!epd_cloud_get_endpoint(host,sizeof host,&port,prefix,sizeof prefix)) return IB_OFFLINE;
    snprintf(path,sizeof path,"%s" INBOX_API "data/%s",prefix,item.id);
    if (!epd_cloud_download_auth(path,timestamp,signature) || cancelled(NULL)) return IB_FAILED;
    epd_http_header_t headers[]={{"X-EPD-Chip-ID",epd_device_id_get()},
        {"X-EPD-Timestamp",timestamp},{"X-EPD-Signature",signature}};
    download_t d={.part=part,.buffer=buffer,.response={.struct_size=sizeof d.response,
                                                     .version=EPD_HTTP_STREAM_VERSION}};
    epd_http_stream_request_t req={
        .struct_size=sizeof req,.version=EPD_HTTP_STREAM_VERSION,.options=EPD_HTTP_STREAM_FIRST_BODY_DATA,
        .host=host,.port=port,.path=path,.method="GET",.headers=headers,.header_count=3,
        .connect_timeout_ms=15000,.send_idle_timeout_ms=15000,.first_data_timeout_ms=30000,
        .idle_timeout_ms=30000,.total_timeout_ms=900000,.cancelled=cancelled,.on_body=receive,
        .body_limit=item.size,.user=&d
    };
    bool ok=epd_http_stream_perform(&req,&d.response) && d.response.http_complete &&
            !d.response.verify_flags && d.response.status==200 && d.written+d.used==item.size;
    if (!ok) return d.failed?IB_CARD:IB_FAILED;
    return flush_block(&d)?IB_VERIFYING:IB_CARD;
}

static bool absent(const char *path) {
    struct stat st;
    errno=0;
    return stat(path,&st)!=0 && (errno==ENOENT || errno==-ENOENT);
}

static bool stable(const char *path,uint32_t revision) {
    return !cancelled(NULL) && revision && revision==storage_path_revision(path) &&
           !storage_file_writers(path);
}

// Re-read TF bytes, including when retrying a lost acknowledgement. Publish only
// after the complete read and the final session/revision check under the card lock.
static inbox_phase_t verify(const char *file,const char *dest,unsigned char *buffer) {
    stage(IB_VERIFYING);
    storage_lock();
    struct stat st;
    bool pinned=!cancelled(NULL) && storage_path_pin(file);
    uint32_t rev=pinned?storage_path_revision(file):0;
    bool ok=stable(file,rev) && !stat(file,&st) && S_ISREG(st.st_mode) && st.st_size==item.size;
    int fd=ok?storage_file_owned_open(file,O_RDONLY,false):-1;
    storage_unlock();
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    ok=fd>=0 && !mbedtls_sha256_starts_ret(&ctx,0);
    for (uint32_t pos=0;ok && pos<item.size;) {
        uint32_t n=item.size-pos;
        if (n>BLOCK) n=BLOCK;
        storage_lock();
        ok=stable(file,rev) && read(fd,buffer,n)==(ssize_t)n;
        storage_unlock();
        if (ok) ok=!mbedtls_sha256_update_ret(&ctx,buffer,n);
        pos+=n;
        __atomic_store_n(&progress,pos,__ATOMIC_RELEASE);
    }
    unsigned char hash[32];
    ok=ok && !mbedtls_sha256_finish_ret(&ctx,hash);
    mbedtls_sha256_free(&ctx);
    bool match=ok;
    const char hex[]="0123456789abcdef";
    for (unsigned i=0;match && i<32;i++)
        match=hex[hash[i]>>4]==item.sha256[i*2] && hex[hash[i]&15]==item.sha256[i*2+1];
    storage_lock();
    if (fd>=0 && !storage_file_owned_close(fd)) ok=false;
    inbox_phase_t result=IB_CARD;
    if (ok && stable(file,rev)) {
        if (!match) result=dest?IB_DIGEST:IB_CONFLICT;
        else if (!dest) result=IB_ACK;
        else if (!absent(dest)) result=IB_CONFLICT;
        else if (!rename(file,dest)) result=IB_ACK;
    }
    if (pinned) storage_path_unpin(file);
    storage_unlock();
    return result;
}

static inbox_phase_t transfer(unsigned char *buffer) {
    const char *folder=inbox_folder(item.name,item.size);
    if (!folder) return IB_BAD_LIST;
    char dir[64],dest[208],part[128];
    snprintf(dir,sizeof dir,INBOX_ROOT "/%s",folder);
    snprintf(dest,sizeof dest,"%s/%s",dir,item.name);
    snprintf(part,sizeof part,PART_DIR "/%s.part",item.id);
    storage_lock();
    struct stat st;
    bool ready=!cancelled(NULL) && storage_mkdirs(dir);
    bool exists=ready && !stat(dest,&st);
    bool candidate=exists && S_ISREG(st.st_mode) && st.st_size==item.size;
    storage_unlock();
    if (!ready) return IB_CARD;
    if (exists) return candidate?verify(dest,NULL,buffer):IB_CONFLICT;
    storage_info_t info;
    if (!storage_info(STORAGE_SD,&info) || info.used>info.total) return IB_CARD;
    if (info.total-info.used<item.size+65536u) return IB_SPACE;

    storage_lock();
    ready=!cancelled(NULL) && absent(dest) && storage_mkdirs(PART_DIR) && !storage_file_writers(part);
    // A previously interrupted delivery can only leave a private, per-ticket staging file.
    if (ready && !absent(part))
        ready=!stat(part,&st) && S_ISREG(st.st_mode) && !unlink(part);
    int fd=ready?storage_file_owned_open(part,O_WRONLY|O_CREAT|O_EXCL,true):-1;
    ready=fd>=0 && storage_file_owned_close(fd);
    storage_unlock();
    if (!ready) return IB_CARD;
    inbox_phase_t result=download(part,buffer);
    if (result==IB_VERIFYING) result=verify(part,dest,buffer);
    if (result!=IB_ACK) {
        storage_lock();
        if (current() && !storage_file_writers(part)) (void)unlink(part);
        storage_unlock();
    }
    return result;
}

static inbox_phase_t run_job(void) {
    if (cancelled(NULL)) return IB_CANCELLED;
    if (listing) return request(INBOX_API "list",NULL);
    unsigned char *buffer=mogo_alloc(BLOCK);
    if (!buffer) return IB_BUSY;
    inbox_phase_t result=transfer(buffer);
    mogo_free(buffer);
    if (result!=IB_ACK) return result;
    if (cancelled(NULL)) return IB_UNCONFIRMED;
    stage(IB_ACK);
    char path[80],body[96];
    snprintf(path,sizeof path,INBOX_API "ack/%s",item.id);
    snprintf(body,sizeof body,"{\"sha256\":\"%s\"}",item.sha256);
    return request(path,body)==IB_DONE?IB_DONE:IB_UNCONFIRMED;
}

static void worker(void *arg) {
    (void)arg;
    finished=run_job();
    if (finished!=IB_DONE && finished!=IB_UNCONFIRMED) {
        if (!current()) finished=IB_CARD;
        else if (stopped()) finished=IB_CANCELLED;
    }
    sleep_guard_release(&guard);
    __atomic_store_n(&busy,0,__ATOMIC_RELEASE);
}

void inbox_start(const inbox_item_t *selected,uint32_t card) {
    if (inbox_busy()) return;
    session=card;
    listing=!selected;
    finished=IB_CARD;
    if (!current()) return;
    if (listing) {
        if (!list) list=mogo_alloc(sizeof *list);
        if (!list) { finished=IB_BUSY; return; }
        list->count=0;
    } else {
        // Accept only a selection from the last authenticated catalogue.
        finished=IB_BAD_LIST;
        unsigned i=0;
        if (!list) return;
        while (i<list->count && selected!=&list->items[i]) i++;
        if (i==list->count) return;
        item=*selected;
    }
    finished=IB_OFFLINE;
    wlan_radio_status_t wifi={0};
    if (!inbox_available() || wlan_service_radio_status(&wifi)!=RT_EOK || !wifi.connected) return;
    finished=IB_BUSY;
    epd_ota_snapshot_t ota;
    portal_snapshot_t portal;
    epd_ota_get_snapshot(&ota);
    portal_snapshot(&portal);
    if (portal.hotspot_requested || portal.clients || ota.state==EPD_OTA_DOWNLOADING ||
        ota.state==EPD_OTA_VERIFYING || ota.state==EPD_OTA_REBOOTING || ota.state==EPD_OTA_CHECKING ||
        !sleep_guard_acquire_drain(&guard)) return;
    stage(listing?IB_CHECKING:IB_RECEIVING);
    __atomic_store_n(&stop,0,__ATOMIC_RELEASE);
    __atomic_store_n(&busy,1,__ATOMIC_RELEASE);
    rt_thread_t thread=epd_thread_create_psram("inbox",worker,NULL,16384,24,10);
    if (thread && rt_thread_startup(thread)==RT_EOK) return;
    if (thread) rt_thread_delete(thread);
    sleep_guard_release(&guard);
    __atomic_store_n(&busy,0,__ATOMIC_RELEASE);
}
