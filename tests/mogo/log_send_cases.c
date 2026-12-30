// SPDX-License-Identifier: GPL-3.0-only
// Deferred execution, real file reads and parsing, controlled endpoint replies.
#define SYSLOG_DIR "."
#include "cloud_fixture.h"
#ifdef X7P_PUBLIC_OTA
#define epd_app_alloc(n,p) malloc(n)
#endif
#include "../../src/port/log_send.c"

static int scenario,chunk,cancel,finish;
static char captured[180000];
static size_t used;
static receipt_t receipt;
static int64_t now=1800000000;
bool storage_record_save(const char *p,uint32_t m,uint32_t v,const void *b,size_t n) {
    assert(!strcmp(p,RECEIPT_FILE) && m==RECEIPT_MAGIC && v==1 && n==sizeof receipt);
    memcpy(&receipt,b,n);return true;
}
bool storage_record_load(const char *p,uint32_t m,uint32_t v,void *b,size_t n) {
    assert(!strcmp(p,RECEIPT_FILE) && m==RECEIPT_MAGIC && v==1 && n==sizeof receipt);
    memcpy(b,&receipt,n);return true;
}
int64_t system_time_get_utc(void) { return now; }
#ifdef X7P_PUBLIC_OTA
void epd_http_response_clear(epd_http_response_t *resp) { free(resp->body); }
bool epd_http_perform(const epd_http_request_t *r,epd_http_response_t *resp) {
    assert(!locked && guard.held && log_send_busy() && !strcmp(r->method,"POST"));
    assert(!strcmp(r->host,X7P_SITE) && !strcmp(r->path,"/api/v2/diagnostic-logs"));
    assert(r->header_count==6 && !strcmp(r->headers[1].value,"mogo-x7p"));
    assert(!strcmp(r->headers[2].value,"fixture") && !strcmp(r->headers[3].value,"1"));
    assert(strlen(r->headers[5].value)==32 && !r->body);
    if (scenario==1) { resp->status=429; return true; }
    while (used<r->body_size) {
        const void *block=NULL;
        size_t n=r->next_body(r->user,&block);
        assert(!locked && n && n<=LOG_PART_BYTES && used+n<=sizeof captured);
        memcpy(captured+used,block,n); used+=n; chunk++;
        if (scenario==2) card_id++;
        if (scenario==3) log_send_cancel();
        if (scenario==5 || r->cancelled(r->user)) { cancel++; return false; }
    }
    char hash[65];
    unsigned char digest[32];
    assert(!mbedtls_sha256_ret((unsigned char *)captured,used,digest,0));
    x7p_hex(hash,digest,32);
    assert(used==r->body_size && !strcmp(hash,r->headers[4].value));
    finish++;
    resp->status=201;
    resp->body=malloc(160);
    resp->size=snprintf(resp->body,160,"{\"code\":\"2345-X7PA\",\"createdEpoch\":1800000000,\"size\":%zu}",used+(scenario==4));
    return true;
}
#else
bool epd_cloud_signed_request(const char *method,const char *path,const void *body,size_t n,
                              const char *type,const char *encoding,int *status,char **out,size_t *len) {
    assert(!locked && guard.held && log_send_busy() && !strcmp(method,"POST") && !encoding);
    char json[128]={0};
    *status=200;
    if (!strcmp(path,LOG_API "start")) {
        assert(!strcmp(type,"application/json"));
        if (scenario==1) { *status=429; return false; }
        strcpy(json,"{\"ticket\":\"0123456789abcdef01234567\"}");
    } else if (strstr(path,"/finish")) {
        finish++;
        snprintf(json,sizeof json,"{\"size\":%zu,\"createdEpoch\":1800000000,\"code\":\"2345-X7PA\"}",used+(scenario==4));
    } else if (strstr(path,"/cancel")) {
        cancel++;
        strcpy(json,"{}");
    } else {
        char expected[96];
        snprintf(expected,sizeof expected,LOG_API "0123456789abcdef01234567/%zu",used);
        assert(!strcmp(path,expected) && !strcmp(type,"application/octet-stream"));
        assert(n && n<=65536 && used+n<=sizeof captured);
        memcpy(captured+used,body,n);used+=n;chunk++;
        if (scenario==2) card_id++;
        if (scenario==3) log_send_cancel();
        if (scenario==5) return false;
        snprintf(json,sizeof json,"{\"received\":%zu}",used);
    }
    *len=strlen(json);
    *out=malloc(*len+1);
    assert(*out);
    memcpy(*out,json,*len+1);
    return true;
}
#endif
static unsigned sample(const char *file,int records) {
    FILE *out=fopen(file,"wb");
    assert(out);
    fputs("\n# syslog fmt=1 tz=UTC+8 session=5 product=mogo-x7p fw=0.1.1-alpha.2\n",out);
    for (int i=0;i<records;i++) fputs("---- +272ms page=4 from=9\n",out);
    unsigned n=ftell(out);
    assert(!fclose(out));
    return n;
}
int main(void) {
    unsigned a=sample(SYSLOG_BACKUP_PATH,100),b=sample(SYSLOG_PATH,5000);
    log_send_view_t view={0};
    wifi=false; saved_wifi=false; log_send_start(card_id,a+b); log_send_poll(&view);
    assert(view.phase==SEND_OFFLINE && !pending && !lease_acquires);
    saved_wifi=true; scenario=0; used=chunk=cancel=finish=0;
    log_send_start(card_id,a+b);
    assert(pending && log_send_busy());
    pending(NULL); pending=NULL;
    log_send_poll(&view);
    assert(view.phase==SEND_DONE && lease_acquires==1 && lease_releases==1 && !lease_active && !temp_wifi);
    saved_wifi=false; wifi=true;
    hotspot=true; log_send_start(card_id,a+b); log_send_poll(&view);
    assert(view.phase==SEND_BUSY && !pending); hotspot=false;
    upgrade=true; log_send_start(card_id,a+b); log_send_poll(&view);
    assert(view.phase==SEND_BUSY && !pending); upgrade=false;
    log_send_phase_t expected[]={SEND_DONE,SEND_FULL,SEND_CARD,SEND_CANCELLED,SEND_INVALID,SEND_FAILED,SEND_INVALID};
    for (scenario=0;scenario<7;scenario++) {
        if (scenario==6) {
            FILE *bad=fopen(SYSLOG_BACKUP_PATH,"r+b");assert(bad);
            fputs("password=test\n",bad);assert(!fclose(bad));
        }
        used=chunk=cancel=finish=0;
        log_send_start(card_id,a+b);
        assert(pending && log_send_busy());
        log_send_start(card_id,1);
        log_send_poll(&view);
        assert(view.phase==SEND_ACTIVE);
        pending(NULL);pending=NULL;
        log_send_poll(&view);
        assert(!guard.held && !log_send_busy() && !locked);
        assert(view.phase==expected[scenario]);
        if (!scenario) {
            assert(used==a+b && chunk>=3 && finish==1 && !cancel);
            char code[10];
            log_send_last(code);assert(!strcmp(code,"2345-X7PA"));
            now+=30*86400;
            log_send_last(code);assert(!*code);
        } else if (scenario==1 || scenario==6) assert(!used && !finish);
        else if (scenario!=4) assert(cancel && !finish && chunk==1);
        uint32_t x,y;
        syslog_file_stat(SYSLOG_PATH,SYSLOG_BACKUP_PATH,&x,&y);
        assert(x==b && y==a);
    }
    assert(!remove(SYSLOG_PATH) && !remove(SYSLOG_BACKUP_PATH));
    puts("PASS X7P log sender, multi-part receipt, cancellation, swap, invalid data and failures");
}
