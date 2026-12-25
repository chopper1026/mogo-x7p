// SPDX-License-Identifier: GPL-3.0-only
/* User-triggered E4P font download. Never replace an existing user file. */
#include "font_download.h"
#include "weather_http.h"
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
enum { MIN_FONT=4*1024*1024, MAX_FONT=24*1024*1024, BLOCK=8192 };
typedef struct {
    char part[96];
    unsigned used,written;
    uint8_t bytes[BLOCK];
} download_t;
static sleep_guard_owner_t guard={.id="mogo_font"};
static unsigned busy,stop,progress;
static uint32_t session;
static bool success;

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
    struct stat st;
    bool ok=!cancelled(NULL) && !storage_file_writers(d->part) && !stat(d->part,&st) &&
            S_ISREG(st.st_mode) && st.st_size==d->written;
    int fd=ok?storage_file_owned_open(d->part,O_WRONLY|O_APPEND,true):-1;
    ok=fd>=0 && write(fd,d->bytes,d->used)==(ssize_t)d->used;
    if (fd>=0 && !storage_file_owned_close(fd)) ok=false;
    storage_unlock();
    if (!ok) return false;
    d->written+=d->used;
    d->used=0;
    __atomic_store_n(&progress,d->written,__ATOMIC_RELEASE);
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
static bool attempt(download_t *d,unsigned i) {
    d->written=d->used=0;
    __atomic_store_n(&progress,0,__ATOMIC_RELEASE);
    snprintf(d->part,sizeof d->part,DIRECTORY "/.lxgw-%08lx-%u.part",(unsigned long)rt_tick_get(),i);
    storage_lock();
    int fd=!cancelled(NULL) && storage_mkdirs(DIRECTORY) && absent()?
        storage_file_owned_open(d->part,O_WRONLY|O_CREAT|O_EXCL,true):-1;
    bool created=fd>=0 && storage_file_owned_close(fd);
    storage_unlock();
    if (!created) return false;
    epd_http_stream_request_t req={
        .struct_size=sizeof req,.version=EPD_HTTP_STREAM_VERSION,.options=EPD_HTTP_STREAM_FIRST_BODY_DATA,
        .host=mirrors[i].host,.port=443,.path=mirrors[i].path,.method="GET",.body_limit=MAX_FONT,
        .connect_timeout_ms=10000,.first_data_timeout_ms=15000,.idle_timeout_ms=15000,
        .total_timeout_ms=240000,.cancelled=cancelled,.on_body=receive,.user=d
    };
    epd_http_stream_response_t res={.struct_size=sizeof res,.version=EPD_HTTP_STREAM_VERSION};
    bool ok=epd_http_stream_perform(&req,&res) && res.status==200 && res.http_complete && !res.verify_flags &&
            flush(d) && res.body_bytes==d->written && d->written>=MIN_FONT;
    storage_lock();
    struct stat st;
    ok=ok && !cancelled(NULL) && !storage_file_writers(d->part) && !stat(d->part,&st) &&
        S_ISREG(st.st_mode) && st.st_size==d->written;
    fd=ok?storage_file_owned_open(d->part,O_RDONLY,false):-1;
    ok=fd>=0 && validate(fd,d->written);
    if (fd>=0 && !storage_file_owned_close(fd)) ok=false;
    ok=ok && !cancelled(NULL) && absent() && !rename(d->part,TARGET);
    if (!ok && same_card() && !storage_file_writers(d->part)) unlink(d->part);
    storage_unlock();
    return ok;
}
static void worker(void *arg) {
    download_t *d=arg;
    for (unsigned i=0;i<sizeof mirrors/sizeof *mirrors && !cancelled(NULL);i++)
        if (attempt(d,i)) { success=true; break; }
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
    __atomic_store_n(&busy,1,__ATOMIC_RELEASE);
    download_t *d=mogo_alloc(sizeof *d);
    if (d && weather_submit(worker,d)) return true;
    mogo_free(d);
    sleep_guard_release(&guard);
    __atomic_store_n(&busy,0,__ATOMIC_RELEASE);
    return false;
}
