// SPDX-License-Identifier: GPL-3.0-only
#include "services/log_send.h"
#include "services/log_protocol.h"
#include "services/system_log_core.h"
#include "mogo_memory.h"
#include "storage_file.h"
#include "sleep_guard.h"
#include "epd_memory.h"
#include "epd_json.h"
#include "cloud/epd_cloud.h"
#include "cloud/epd_ota.h"
#include "portal/portal.h"
#include "system_time.h"
#include "wlan_service.h"
#include <cJSON.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>

#if __has_include("x7p_lab_config.h")
#include "x7p_lab_config.h"
#endif
#ifdef X7P_PUBLIC_OTA
#include "cloud/x7p_public_ota.h"
#include "cloud/x7p_public_random.h"
#include "epd_app_profile.h"
#include "epd_http.h"
#include "mbedtls/sha256.h"
#define RECEIPT_FILE STORAGE_FLASH_ROOT "/mogo/log-public.bin"
#else
#define RECEIPT_FILE STORAGE_FLASH_ROOT "/mogo/log-receipt.bin"
#endif
#define RECEIPT_MAGIC 0x31524358u
#define LOG_API "/api/v1/logs/"
typedef struct { uint32_t created; char code[10]; } receipt_t;
static sleep_guard_owner_t guard={.id="mogo_log_send"};
// Only the native UI thread can start a job or read its published result.
static log_send_view_t result;
static unsigned busy,stop,sent;

bool log_send_available(void) {
#ifdef X7P_PUBLIC_OTA
    return true;
#else
    return epd_cloud_is_configured();
#endif
}
bool log_send_busy(void) { return __atomic_load_n(&busy,__ATOMIC_ACQUIRE)!=0; }
void log_send_cancel(void) { __atomic_store_n(&stop,1,__ATOMIC_RELEASE); }
static bool cancelled(void) { return __atomic_load_n(&stop,__ATOMIC_ACQUIRE)!=0; }
static bool same_card(void) {
    return storage_card_io_available() && storage_session_valid(STORAGE_SD,result.session);
}
void log_send_poll(log_send_view_t *view) {
    if (log_send_busy()) {
        view->phase=SEND_ACTIVE;
        view->sent=__atomic_load_n(&sent,__ATOMIC_ACQUIRE);
    } else *view=result;
}
void log_send_last(char code[10]) {
    receipt_t last={0};
    int64_t now=system_time_get_utc();
    code[0]=0;
    if (log_send_available() && storage_record_load(RECEIPT_FILE,RECEIPT_MAGIC,1,&last,sizeof last) &&
        !last.code[9] && log_receipt_code(last.code) && last.created>=1704067200 &&
        now>=(int64_t)last.created-300 && now<(int64_t)last.created+30*86400)
        memcpy(code,last.code,sizeof last.code);
}

#ifndef X7P_PUBLIC_OTA
static cJSON *post(const char *path,const void *data,size_t size,bool binary,int *status) {
    char *body=NULL;
    size_t bytes=0;
    cJSON *root=NULL;
    *status=0;
    bool ok=epd_cloud_signed_request("POST",path,data,size,
        binary?"application/octet-stream":"application/json",NULL,status,&body,&bytes);
    if (!ok || *status!=200 || !body || epd_json_parse(body,bytes,&root)!=EPD_JSON_OK ||
        !cJSON_IsObject(root)) {
        if (root) epd_json_delete(root);
        root=NULL;
    }
    if (body) epd_app_free(body);
    return root;
}

#endif

// Reopen under the card lock for each chunk. No handle or storage lock crosses HTTPS.
static size_t read_part(const char *path,uint32_t offset,uint32_t total,char *data) {
    if (offset>=total || !same_card()) return 0;
    size_t size=total-offset;
    if (size>LOG_PART_BYTES) size=LOG_PART_BYTES;
    storage_lock();
    struct stat st;
    bool valid=same_card() && stat(path,&st)==0 && S_ISREG(st.st_mode) && st.st_size==total;
    FILE *f=valid?fopen(path,"rb"):NULL;
    bool ok=f && !fseek(f,offset,SEEK_SET) && fread(data,1,size,f)==size;
    if (f && fclose(f)) ok=false;
    storage_unlock();
    if (!ok || !same_card()) return 0;
    if (offset+size<total)
        while (size && data[size-1]!='\n') size--;
    return size;
}

#ifndef X7P_PUBLIC_OTA
static log_send_phase_t transmit(const char *ticket,char *data,uint32_t sizes[2]) {
    char path[96];
    int status;
    unsigned position=0;
    const char *files[]={SYSLOG_BACKUP_PATH,SYSLOG_PATH};
    for (unsigned i=0;i<2;i++) {
        log_parser_t parser={0};
        for (unsigned off=0;off<sizes[i];) {
            if (cancelled()) return SEND_CANCELLED;
            size_t n=read_part(files[i],off,sizes[i],data);
            if (!n) return SEND_CARD;
            if (!log_part_valid(&parser,data,n)) return SEND_INVALID;
            if (cancelled() || !same_card()) return SEND_CANCELLED;
            snprintf(path,sizeof path,LOG_API "%s/%u",ticket,position);
            cJSON *root=post(path,data,n,true,&status);
            if (!root) return SEND_FAILED;
            const cJSON *value=cJSON_GetObjectItemCaseSensitive(root,"received");
            bool ok=cJSON_IsNumber(value) && value->valuedouble==position+n;
            epd_json_delete(root);
            if (!ok) return SEND_INVALID;
            off+=n;
            position+=n;
            __atomic_store_n(&sent,position,__ATOMIC_RELEASE);
        }
        if (sizes[i] && !parser.event) return SEND_INVALID;
    }
    if (cancelled() || !same_card()) return SEND_CANCELLED;
    snprintf(path,sizeof path,LOG_API "%s/finish",ticket);
    cJSON *root=post(path,"{}",2,false,&status);
    if (!root) return SEND_FAILED;
    const cJSON *code=cJSON_GetObjectItemCaseSensitive(root,"code");
    const cJSON *size=cJSON_GetObjectItemCaseSensitive(root,"size");
    const cJSON *created=cJSON_GetObjectItemCaseSensitive(root,"createdEpoch");
    bool ok=cJSON_IsString(code) && log_receipt_code(code->valuestring) &&
        cJSON_IsNumber(size) && size->valuedouble==position && position==result.size &&
        cJSON_IsNumber(created) && created->valuedouble>=1704067200 && created->valuedouble<4102444800.0;
    if (ok) {
        receipt_t r={.created=(uint32_t)created->valuedouble};
        memcpy(r.code,code->valuestring,sizeof r.code);
        memcpy(result.code,r.code,sizeof r.code);
        (void)storage_record_save(RECEIPT_FILE,RECEIPT_MAGIC,1,&r,sizeof r);
    }
    epd_json_delete(root);
    return ok?SEND_DONE:SEND_INVALID;
}
#else
typedef struct {
    char *data;
    const uint32_t *sizes;
    unsigned file, offset, position;
    log_parser_t parser;
    log_send_phase_t error;
} public_log_t;

static bool stopped(void *arg) {
    (void)arg;
    return cancelled() || !same_card();
}

/* Repeat validation during transmission in case the card was modified after hashing. */
static size_t next_log(void *arg,const void **block) {
    public_log_t *s=arg;
    const char *paths[]={SYSLOG_BACKUP_PATH,SYSLOG_PATH};
    if (stopped(arg)) return 0;
    while (s->file<2 && s->offset==s->sizes[s->file]) {
        s->file++;
        s->offset=0;
        s->parser=(log_parser_t){0};
    }
    if (s->file==2) return 0;
    size_t n=read_part(paths[s->file],s->offset,s->sizes[s->file],s->data);
    if (!n) { s->error=SEND_CARD; return 0; }
    s->offset+=n;
    if (!log_part_valid(&s->parser,s->data,n) ||
        (s->offset==s->sizes[s->file] && !s->parser.event)) {
        s->error=SEND_INVALID;
        return 0;
    }
    s->position+=n;
    *block=s->data;
    return n;
}
static size_t send_log(void *arg,const void **block) {
    size_t n=next_log(arg,block);
    if (n) __atomic_store_n(&sent,((public_log_t *)arg)->position,__ATOMIC_RELEASE);
    return n;
}
static log_send_phase_t public_upload(char *data,const uint32_t *sizes) {
    char id[33],hash[65];
    unsigned char digest[32];
    public_log_t stream={.data=data,.sizes=sizes};
    mbedtls_sha256_context sha;
    mbedtls_sha256_init(&sha);
    bool ok=mbedtls_sha256_starts_ret(&sha,0)==0;
    while (ok && stream.position<result.size) {
        const void *block=NULL;
        size_t n=next_log(&stream,&block);
        ok=n && !mbedtls_sha256_update_ret(&sha,block,n);
    }
    ok=ok && !mbedtls_sha256_finish_ret(&sha,digest);
    mbedtls_sha256_free(&sha);
    if (cancelled()) return SEND_CANCELLED;
    if (!same_card()) return SEND_CARD;
    if (!ok) return stream.error?stream.error:SEND_FAILED;
    if (!x7p_random_id(id)) return SEND_FAILED;
    x7p_hex(hash,digest,sizeof digest);
    const epd_http_header_t headers[]={
        {"Content-Type","application/octet-stream"},{"X-Mogo-Device","mogo-x7p"},
        {"X-Mogo-Firmware",EPD_FW_VERSION},{"X-Mogo-Consent","1"},
        {"X-Content-SHA256",hash},{"Idempotency-Key",id}
    };
    stream=(public_log_t){.data=data,.sizes=sizes};
    epd_http_request_t req={.host=X7P_SITE,.path="/api/v2/diagnostic-logs",.method="POST",
        .headers=headers,.header_count=sizeof headers/sizeof *headers,.body_size=result.size,
        .body_limit=2048,.timeout_ms=180000,.cancelled=stopped,.user=&stream,.next_body=send_log};
    epd_http_response_t resp={0};
    bool complete=epd_http_perform(&req,&resp);
    cJSON *root=NULL;
    log_send_phase_t phase=SEND_FAILED;
    if (cancelled()) phase=SEND_CANCELLED;
    else if (!same_card()) phase=SEND_CARD;
    else if (stream.error) phase=stream.error;
    else if (resp.status==429 || resp.status==507) phase=SEND_FULL;
    else if (complete && resp.status==201 && stream.position==result.size && resp.body) {
        phase=SEND_INVALID;
        if (epd_json_parse(resp.body,resp.size,&root)==EPD_JSON_OK && cJSON_IsObject(root)) {
            const cJSON *code=cJSON_GetObjectItemCaseSensitive(root,"code");
            const cJSON *size=cJSON_GetObjectItemCaseSensitive(root,"size");
            const cJSON *created=cJSON_GetObjectItemCaseSensitive(root,"createdEpoch");
            if (cJSON_IsString(code) && log_receipt_code(code->valuestring) &&
                cJSON_IsNumber(size) && size->valuedouble==result.size &&
                cJSON_IsNumber(created) && created->valuedouble>=1704067200 && created->valuedouble<4102444800.0) {
                receipt_t r={.created=(uint32_t)created->valuedouble};
                memcpy(r.code,code->valuestring,sizeof r.code);
                memcpy(result.code,r.code,sizeof r.code);
                (void)storage_record_save(RECEIPT_FILE,RECEIPT_MAGIC,1,&r,sizeof r);
                phase=SEND_DONE;
            }
        }
    }
    if (root) epd_json_delete(root);
    epd_http_response_clear(&resp);
    return phase;
}
#endif
static log_send_phase_t upload(char *data) {
    uint32_t size[2]={0};
    storage_lock();
    if (same_card()) syslog_file_stat(SYSLOG_PATH,SYSLOG_BACKUP_PATH,&size[1],&size[0]);
    storage_unlock();
    if (!same_card() || size[0]>SYSLOG_FILE_LIMIT || size[1]>SYSLOG_FILE_LIMIT ||
        size[0]+size[1]!=result.size || !result.size) return SEND_CARD;
    if (cancelled()) return SEND_CANCELLED;
#ifdef X7P_PUBLIC_OTA
    return public_upload(data,size);
#else
    char request[64],ticket[25]={0};
    int status;
    snprintf(request,sizeof request,"{\"size\":%lu}",(unsigned long)result.size);
    cJSON *root=post(LOG_API "start",request,strlen(request),false,&status);
    if (!root) return status==429?SEND_FULL:SEND_FAILED;
    const cJSON *token=cJSON_GetObjectItemCaseSensitive(root,"ticket");
    if (cJSON_IsString(token) && log_ticket_valid(token->valuestring))
        memcpy(ticket,token->valuestring,sizeof ticket);
    epd_json_delete(root);
    if (!ticket[0]) return SEND_INVALID;
    log_send_phase_t state=transmit(ticket,data,size);
    if (state!=SEND_DONE) {
        char path[72];
        snprintf(path,sizeof path,LOG_API "%s/cancel",ticket);
        root=post(path,"{}",2,false,&status);
        if (root) epd_json_delete(root);
    }
    return state;
#endif
}
static bool wait_cancelled(void *arg) { (void)arg; return cancelled(); }

static void worker(void *arg) {
    (void)arg;
    wlan_lease_t lease={0};
    if (wlan_service_lease_acquire(&lease)!=RT_EOK ||
        !wlan_service_lease_wait_ready(&lease,25000,wait_cancelled,NULL)) {
        wlan_service_lease_release(&lease);
        result.phase=cancelled()?SEND_CANCELLED:SEND_OFFLINE;
    } else {
        char *data=mogo_alloc(LOG_PART_BYTES);
        result.phase=data?upload(data):SEND_BUSY;
        mogo_free(data);
        wlan_service_lease_release(&lease);
    }
    result.sent=__atomic_load_n(&sent,__ATOMIC_ACQUIRE);
    sleep_guard_release(&guard);
    __atomic_store_n(&busy,0,__ATOMIC_RELEASE);
}

void log_send_start(uint32_t session,uint32_t bytes) {
    if (log_send_busy()) return;
    result=(log_send_view_t){.phase=SEND_CARD,.size=bytes,.session=session};
    if (!bytes || !same_card()) return;
    result.phase=SEND_OFFLINE;
    wlan_radio_status_t wifi={0};
    bool online=wlan_service_radio_status(&wifi)==RT_EOK && wifi.connected;
    if (!log_send_available() || (!online && !wlan_service_has_saved_network())) return;
    result.phase=SEND_BUSY;
    epd_ota_snapshot_t ota;
    portal_snapshot_t portal;
    epd_ota_get_snapshot(&ota);
    portal_snapshot(&portal);
    if (portal.hotspot_requested || portal.clients || ota.state==EPD_OTA_DOWNLOADING ||
        ota.state==EPD_OTA_VERIFYING || ota.state==EPD_OTA_REBOOTING || ota.state==EPD_OTA_CHECKING ||
        !sleep_guard_acquire_drain(&guard)) return;
    __atomic_store_n(&sent,0,__ATOMIC_RELEASE);
    __atomic_store_n(&stop,0,__ATOMIC_RELEASE);
    __atomic_store_n(&busy,1,__ATOMIC_RELEASE);
    rt_thread_t thread=epd_thread_create_psram("log_send",worker,NULL,16384,24,10);
    if (thread && rt_thread_startup(thread)==RT_EOK) return;
    if (thread) rt_thread_delete(thread);
    sleep_guard_release(&guard);
    __atomic_store_n(&busy,0,__ATOMIC_RELEASE);
}
