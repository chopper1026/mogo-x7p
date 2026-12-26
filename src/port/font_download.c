// SPDX-License-Identifier: GPL-3.0-only
/* User-triggered E4P font download. Never replace an existing user file. */
#include "font_download.h"
#include "weather_http.h"
#include "net/wlan_service.h"
#include "net/network_time.h"
#include "system_time.h"
#include <mbedtls/x509.h>
#include <strings.h>
#include <stdlib.h>
#include "storage_file.h"
#include "sleep_guard.h"
#include "epd_http_stream.h"
#include "mogo_memory.h"
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <sys/stat.h>

#define DIRECTORY STORAGE_SD_ROOT "/fonts"
#define TARGET DIRECTORY "/" RECOMMENDED_FONT
#define SUFFIX "/fonts/lxgw-fonts/" RECOMMENDED_FONT
static const struct { const char *host,*path; } mirrors[]={
    {"mirrors.huaweicloud.com","/repository/toolkit/CTAN" SUFFIX},
    {"mirrors.cloud.tencent.com","/CTAN" SUFFIX},
    {"mirrors.pku.edu.cn","/ctan" SUFFIX},
    {"mirrors.ustc.edu.cn","/CTAN" SUFFIX}
};
enum { MIN_FONT=4*1024*1024, MAX_FONT=24*1024*1024, BLOCK=8192, NOMINAL=7666968 };
typedef struct {
    char part[96];
    int fd;
    bool write_failed;
    unsigned used,written;
    uint8_t bytes[BLOCK];
} download_t;
static sleep_guard_owner_t guard={.id="mogo_font"};
static unsigned busy,stop,progress,total,mirror,stage;
static uint32_t session;
static bool success;

static void publish(font_download_stage_t value) { __atomic_store_n(&stage,value,__ATOMIC_RELEASE); }
font_download_stage_t font_download_stage(void) { return __atomic_load_n(&stage,__ATOMIC_ACQUIRE); }
unsigned font_download_mirror(void) { return __atomic_load_n(&mirror,__ATOMIC_ACQUIRE); }
unsigned font_download_percent(void) {
    unsigned bytes=__atomic_load_n(&progress,__ATOMIC_ACQUIRE);
    unsigned size=__atomic_load_n(&total,__ATOMIC_ACQUIRE);
    if (!bytes || !size) return 0;
    if (font_download_stage()==FONT_NET_DONE) return 100;
    if (bytes>=size) return 99;
    return 1+(bytes*99u)/size;
}
bool font_download_busy(void) { return __atomic_load_n(&busy,__ATOMIC_ACQUIRE)!=0; }
void font_download_cancel(void) { __atomic_store_n(&stop,1,__ATOMIC_RELEASE); }
unsigned font_download_kib(void) { return __atomic_load_n(&progress,__ATOMIC_ACQUIRE)/1024; }
bool font_download_success(void) {
    return !font_download_busy() && success && storage_session_valid(STORAGE_SD,session);
}
static bool same_card(void) {
    return storage_card_io_available() && storage_session_valid(STORAGE_SD,session);
}
static bool cancelled(void *user) {
    (void)user;
    return __atomic_load_n(&stop,__ATOMIC_ACQUIRE) || !same_card();
}
static bool absent(void) {
    struct stat st;
    return stat(TARGET,&st)!=0 && (errno==ENOENT || errno==-ENOENT);
}
static bool flush(download_t *d) {
    if (!d->used) return true;
    storage_lock();
    bool ok=!cancelled(NULL) && write(d->fd,d->bytes,d->used)==(ssize_t)d->used;
    storage_unlock();
    if (!ok) { d->write_failed=true; return false; }
    d->written+=d->used;
    d->used=0;
    return true;
}
static bool header(void *ctx,const char *name,const char *value) {
    (void)ctx;
    if (!strcasecmp(name,"Content-Length")) {
        unsigned long n=strtoul(value,NULL,10);
        if (n>=MIN_FONT && n<=MAX_FONT) __atomic_store_n(&total,n,__ATOMIC_RELEASE);
    }
    return true;
}
static epd_http_stream_action_t receive(void *ctx,const unsigned char *data,size_t n,bool *valid) {
    download_t *d=ctx;
    if (n>MAX_FONT-d->written-d->used) return EPD_HTTP_STREAM_ERROR;
    *valid=n>0;
    while (n) {
        if (cancelled(ctx)) return EPD_HTTP_STREAM_CANCEL;
        size_t take=n>BLOCK-d->used?BLOCK-d->used:n;
        memcpy(d->bytes+d->used,data,take);
        d->used+=take;
        n-=take;
        data+=take;
        if (d->used==BLOCK && !flush(d)) return EPD_HTTP_STREAM_ERROR;
    }
    __atomic_store_n(&progress,d->written+d->used,__ATOMIC_RELEASE);
    publish(FONT_NET_TRANSFER);
    return EPD_HTTP_STREAM_CONTINUE;
}
static uint32_t be32(const uint8_t *s) {
    return (uint32_t)s[0]<<24 | (uint32_t)s[1]<<16 | (uint32_t)s[2]<<8 | s[3];
}
static bool validate(int fd,unsigned size) {
    uint8_t r[16];
    if (read(fd,r,12)!=12 || be32(r)!=0x10000) return false;
    unsigned tables=r[4]*256u+r[5],found=0,head=0;
    if (tables<7 || tables>32) return false;
    const char *required[]={"head","cmap","glyf","loca","hhea","hmtx","maxp"};
    for (unsigned i=0;i<tables;i++) {
        if (read(fd,r,16)!=16) return false;
        unsigned off=be32(r+8),len=be32(r+12);
        if (off>size || len>size-off) return false;
        for (unsigned j=0;j<7;j++) if (!memcmp(required[j],r,4) && len) {
            found|=1u<<j;
            if (!j && len>=54) head=off;
        }
    }
    return found==127 && head && lseek(fd,head+12,SEEK_SET)>=0 && read(fd,r,4)==4 && be32(r)==0x5f0f3cf5;
}
static font_download_stage_t attempt(download_t *d,unsigned i) {
    d->written=d->used=0;
    d->write_failed=false;
    __atomic_store_n(&progress,0,__ATOMIC_RELEASE);
    __atomic_store_n(&total,NOMINAL,__ATOMIC_RELEASE);
    __atomic_store_n(&mirror,i+1,__ATOMIC_RELEASE);
    publish(FONT_NET_CONNECT);
    snprintf(d->part,sizeof d->part,DIRECTORY "/.lxgw-%08lx-%u.part",(unsigned long)rt_tick_get(),i);
    storage_lock();
    /* Keep one owned handle on the original session. Reopening in append
     * mode after each 8 KiB would walk the FAT chain hundreds of times. */
    d->fd=!cancelled(NULL) && storage_mkdirs(DIRECTORY) && absent()?
        storage_file_owned_open(d->part,O_WRONLY|O_CREAT|O_EXCL,true):-1;
    storage_unlock();
    if (d->fd<0) return FONT_NET_CARD;
    epd_http_stream_request_t req={
        .struct_size=sizeof req,.version=EPD_HTTP_STREAM_VERSION,.options=EPD_HTTP_STREAM_FIRST_BODY_DATA,
        .host=mirrors[i].host,.port=443,.path=mirrors[i].path,.method="GET",.body_limit=MAX_FONT,
        .connect_timeout_ms=15000,.first_data_timeout_ms=15000,.idle_timeout_ms=15000,
        .total_timeout_ms=240000,.cancelled=cancelled,.on_header=header,.on_body=receive,.user=d
    };
    epd_http_stream_response_t res={.struct_size=sizeof res,.version=EPD_HTTP_STREAM_VERSION};
    bool ok=epd_http_stream_perform(&req,&res) && res.status==200 && res.http_complete && !res.verify_flags &&
            flush(d) && res.body_bytes==d->written && d->written>=MIN_FONT;
    font_download_stage_t result=FONT_NET_FAILED;
    if (res.verify_flags && res.verify_flags!=UINT32_MAX)
        result=(res.verify_flags & (MBEDTLS_X509_BADCERT_EXPIRED | MBEDTLS_X509_BADCERT_FUTURE))?
            FONT_NET_CLOCK:FONT_NET_TLS;
    if (ok) publish(FONT_NET_VERIFY);
    storage_lock();
    if (!storage_file_owned_close(d->fd) || d->write_failed) { result=FONT_NET_CARD; ok=false; }
    if (ok && !cancelled(NULL)) {
        struct stat st;
        result=FONT_NET_CARD;
        if (!storage_file_writers(d->part) && !stat(d->part,&st) && S_ISREG(st.st_mode) && st.st_size==d->written) {
            int fd=storage_file_owned_open(d->part,O_RDONLY,false);
            if (fd>=0) {
                bool valid=validate(fd,d->written);
                if (storage_file_owned_close(fd)) {
                    if (!valid) result=FONT_NET_INVALID;
                    else if (!cancelled(NULL) && absent() && !rename(d->part,TARGET)) result=FONT_NET_DONE;
                }
            }
        }
    }
    if (result!=FONT_NET_DONE && same_card() && !storage_file_writers(d->part)) unlink(d->part);
    storage_unlock();
    return result;
}

static bool sync_clock(void) {
    system_time_settings_t cfg;
    system_time_get_settings(&cfg);
    if (!cfg.automatic || cancelled(NULL)) return false;
    publish(FONT_NET_TIME);
    network_sync_t status=network_time_sync_now();
    for (unsigned i=0;status==SYNC_BUSY && i<150 && !cancelled(NULL);i++) {
        rt_thread_mdelay(100);
        status=network_time_sync_status();
    }
    return status==SYNC_DONE && system_time_valid();
}
static void worker(void *arg) {
    download_t *d=arg;
    wlan_lease_t lease={0};
    font_download_stage_t result=FONT_NET_OFFLINE;
    if (!cancelled(NULL) && wlan_service_lease_acquire(&lease)==RT_EOK) {
        if (wlan_service_lease_wait_ready(&lease,15000,cancelled,NULL)) {
            bool tried_sync=!system_time_valid();
            result=FONT_NET_CLOCK;
            if (!tried_sync || sync_clock() || system_time_valid()) {
                for (unsigned i=0;i<sizeof mirrors/sizeof *mirrors && !cancelled(NULL);i++) {
                    result=attempt(d,i);
                    /* A first boot can also have a plausible but stale RTC. */
                    if (result==FONT_NET_CLOCK && !tried_sync && !cancelled(NULL)) {
                        tried_sync=true;
                        if (sync_clock() && !cancelled(NULL)) result=attempt(d,i);
                    }
                    if (result==FONT_NET_DONE || result==FONT_NET_CARD) break;
                }
            }
        }
        wlan_service_lease_release(&lease);
    }
    success=result==FONT_NET_DONE;
    if (!success && cancelled(NULL)) result=same_card()?FONT_NET_CANCELLED:FONT_NET_CARD;
    publish(result);
    mogo_free(d);
    sleep_guard_release(&guard);
    __atomic_store_n(&busy,0,__ATOMIC_RELEASE);
}
bool font_download_start(void) {
    if (font_download_busy() || !storage_card_io_available() || !sleep_guard_acquire_drain(&guard)) return false;
    session=storage_card_session();
    success=false;
    __atomic_store_n(&stop,0,__ATOMIC_RELEASE);
    __atomic_store_n(&progress,0,__ATOMIC_RELEASE);
    __atomic_store_n(&mirror,0,__ATOMIC_RELEASE);
    publish(FONT_NET_WAIT);
    __atomic_store_n(&busy,1,__ATOMIC_RELEASE);
    download_t *d=mogo_alloc(sizeof *d);
    if (d && weather_submit(worker,d)) return true;
    publish(FONT_NET_FAILED);
    mogo_free(d);
    sleep_guard_release(&guard);
    __atomic_store_n(&busy,0,__ATOMIC_RELEASE);
    return false;
}
