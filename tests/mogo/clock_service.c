// SPDX-License-Identifier: GPL-3.0-only
#include <assert.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>
#include <string.h>
#include "system_time_internal.h"
#include "preference_store.h"
#include "storage_file.h"

#define RT_EOK 0
#define RT_ERROR 1
#define RT_EIO 2
#define RTM_EXPORT(name)
#define rt_mutex_init(...) 0
#define rt_mutex_take(...) 0
#define rt_mutex_release(...) ((void)0)
struct rt_mutex { int unused; };
typedef int rt_device_t;
#define rt_device_find(name) 1
#define rt_device_control(device,op,ptr) (sim_rtc=*(ptr),0)
static time_t sim_rtc=1704067200+SYSTEM_TIME_RTC_OFFSET;
static bool fail;
static uint32_t stamp;
void ui_app_status_changed(void) {}
void reminder_time_changed(void) {}
void network_time_settings_changed(void) {}
void storage_lock(void) {}
void storage_unlock(void) {}
bool storage_file_recover(const char *path) { return true; }
bool storage_path_available(const char *path) { return true; }
bool preference_store_prepare(void) { return true; }
bool preference_store_begin_sync(preference_id_t id) { return true; }
void preference_store_end_sync(preference_id_t id,preference_sync_result_t r) {}
uint32_t storage_crc32(const void *data,size_t n) {
    const unsigned char *s=data;
    uint32_t h=0;
    for (size_t i=0;i<n;i++) h=h*31+s[i];
    return h;
}
bool storage_record_load(const char *path,uint32_t magic,uint32_t ver,void *out,size_t n) {
    assert(strstr(path,"last-sync") && n==4);
    memcpy(out,&stamp,n);
    return stamp!=0;
}
bool storage_record_save(const char *path,uint32_t magic,uint32_t ver,const void *in,size_t n) {
    if (fail) return false;
    if (strstr(path,"last-sync")) { assert(n==4); memcpy(&stamp,in,n); return true; }
    int fd=open("record",O_WRONLY|O_CREAT|O_TRUNC,0600);
    uint32_t h[]={magic,ver,n,storage_crc32(in,n)};
    assert(fd>=0 && write(fd,h,sizeof h)==sizeof h && write(fd,in,n)==(ssize_t)n && !close(fd));
    return true;
}
bool preference_store_submit(preference_id_t id,const char *path,uint32_t magic,uint32_t ver,const void *in,size_t n) {
    return storage_record_save(path,magic,ver,in,n);
}
#undef SYSTEM_TIME_SETTINGS_PATH
#define SYSTEM_TIME_SETTINGS_PATH "record"
#define time(ptr) sim_rtc
#include "system_time.c"
#undef time
int main(void) {
    assert(system_time_init()==RT_EOK && system_time_zone()==ZONE_BEIJING);
    uint8_t old[]={0xef,1,0,1};
    assert(storage_record_save("record",TIME_MAGIC,1,old,4));
    assert(system_time_reload()==SYSTEM_TIME_RELOAD_LOADED && system_time_zone()==ZONE_CUSTOM);
    system_time_settings_t s;
    system_time_get_settings(&s);
    assert(s.timezone_minutes==495 && !s.automatic && s.hour24);
    assert(system_time_request_city(16) && system_time_request_hour24(false));
    assert(system_time_reload()==SYSTEM_TIME_RELOAD_LOADED && system_time_zone()==16);
    system_time_get_settings(&s);
    assert(s.timezone_minutes==-300 && !s.hour24);
    struct tm tm;
    assert(system_time_local_from_utc(1719792000,&tm) && tm.tm_hour==20 && tm.tm_mday==30);
    assert(!system_time_edit_local(&(struct tm){.tm_year=124,.tm_mon=2,.tm_mday=10,.tm_hour=2,.tm_min=30}));
    assert(system_time_edit_local(&(struct tm){.tm_year=124,.tm_mon=10,.tm_mday=3,.tm_hour=1,.tm_min=30}));
    assert(system_time_get_utc()==1730611800);
    fail=true;
    assert(!system_time_request_timezone(300) && system_time_zone()==16);
    fail=false;
    assert(!system_time_ntp_token() && system_time_begin_once() && !system_time_begin_once());
    uint32_t token=system_time_ntp_token();
    assert(system_time_once_pending(token) && system_time_ntp_current(token));
    assert(!system_time_apply_ntp(token,0) && !system_time_last_sync());
    assert(system_time_apply_ntp(token,1797899220) && system_time_last_sync()==1797899220);
    system_time_end_once(token);
    assert(!system_time_apply_ntp(token,1797899221) && !system_time_ntp_token());
    assert(system_time_request_automatic(true));
    token=system_time_ntp_token();
    assert(token && system_time_request_automatic(false) && !system_time_ntp_current(token));
    assert(system_time_reload()==SYSTEM_TIME_RELOAD_LOADED && system_time_last_sync()==1797899220);
    assert(system_time_request_timezone(-720) && !system_time_request_timezone(-721) && !system_time_request_city(32));
    assert(system_time_reload()==SYSTEM_TIME_RELOAD_LOADED && system_time_zone()==ZONE_CUSTOM);
    system_time_get_settings(&s);
    assert(s.timezone_minutes==-720 && !s.automatic);
    puts("PASS RTC, persisted v1 offsets and v2 cities, DST edits, one-shot sync and stale NTP rejection");
}
