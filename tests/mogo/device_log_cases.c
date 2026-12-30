// SPDX-License-Identifier: GPL-3.0-only
#include <assert.h>
#include <sys/stat.h>
#include <errno.h>
#include <unistd.h>
#define SYSLOG_DIR "diag"
#include "../../src/mogo/services/device_log.c"

static bool busy,locked,unavailable,refuse,bad_dir,sending;
bool log_send_busy(void) { return sending; }
static uint32_t card=81;
static uint8_t saved;
static unsigned attempted;
bool storage_record_load(const char *path,uint32_t magic,uint32_t version,void *v,size_t n) {
    assert(!strcmp(path,PREF_FILE) && magic==PREF_MAGIC && version==1 && n==1);
    *(uint8_t *)v=saved;
    return true;
}
bool storage_record_save(const char *path,uint32_t magic,uint32_t version,const void *v,size_t n) {
    assert(!strcmp(path,PREF_FILE) && magic==PREF_MAGIC && version==1 && n==1);
    if (refuse) return false;
    saved=*(const uint8_t *)v;
    return true;
}
bool storage_mkdirs(const char *path) {
    if (!strcmp(path,PREF_DIR)) return true;
    assert(locked && !unavailable && !strcmp(path,SYSLOG_DIR));
    attempted++;
    return !bad_dir && (mkdir(path,0700)==0 || errno==EEXIST);
}
bool storage_try_lock(void) {
    assert(!locked);
    locked=!busy;
    return locked;
}
void storage_unlock(void) { assert(locked); locked=false; }
uint32_t storage_card_session(void) { return card; }
bool storage_card_io_available(void) { return !unavailable; }
bool storage_session_valid(storage_volume_t v,uint32_t session) { return v==STORAGE_SD && session==card && !unavailable; }
bool storage_session_preserved(storage_volume_t v,uint32_t session) { return v==STORAGE_SD && session==card; }
int64_t system_time_get_utc(void) { return 1764244800; }
void epd_crash_get_boot_stats(uint32_t *b,uint32_t *c,uint32_t *r) { *b=3; *c=1; *r=2; }

static void contents(const char *wanted,const char *excluded) {
    char buf[8192]={0};
    FILE *f=fopen(SYSLOG_PATH,"rb");
    assert(f && fread(buf,1,sizeof buf-1,f)>0 && feof(f) && !fclose(f));
    assert(strstr(buf,wanted) && !strstr(buf,excluded));
}

int main(void) {
    device_log_init();
    device_log_tick(10000,90,false);
    assert(!device_log_enabled() && !attempted && access(SYSLOG_DIR,F_OK));
    refuse=true;
    assert(!device_log_enable(true) && !device_log_enabled());
    refuse=false;
    assert(device_log_enable(true) && saved);
    busy=true;
    device_log_tick(12000,90,false);
    assert(!attempted && !locked);
    busy=false;
    device_log_tick(13000,90,false);
    assert(device_log_status().lines==2);
    sending=true;
    assert(!device_log_clear(card));
    sending=false;
    contents("boot=3 crashes=1 reset=2","battery=");
    device_log_event(LOG_PANEL_FAILURE,1,0,0);
    device_log_tick(14000,90,false);
    contents("display_failed full=1","battery=");
    device_log_tick(61000,88,true);
    contents("awake battery=88 charging=1","page=912");
    unavailable=true;
    unsigned writes=attempted;
    device_log_event(LOG_PAGE_CHANGE,912,1,0);
    device_log_flush();
    assert(!device_log_status().ready && attempted==writes && !device_log_clear(card));
    unavailable=false;
    card++;
    device_log_tick(70000,82,false);
    assert(!device_log_clear(card-1) && !locked);
    contents("session=82","page=912 from=1");
    assert(device_log_status().dropped==1);
    bad_dir=true;
    device_log_resume(70999,1);
    device_log_event(LOG_SLEEP_REPORT,25200,17,16);
    device_log_event(LOG_SLEEP_VOLTAGE,4130,4041,0);
    device_log_tick(71000,82,false);
    assert(device_log_status().errors==1);
    writes=attempted;
    device_log_tick(100999,81,false);
    assert(writes==attempted);
    bad_dir=false;
    device_log_tick(101000,81,false);
    assert(attempted==writes+1);
    contents("+70999ms resume user=1","from=1");
    contents("sleep elapsed_s=25200 deep_returns=17 timer_wakes=16","from=1");
    contents("sleep before_mv=4130 wake_mv=4041","from=1");
    device_log_event(LOG_WIRELESS,19,4,-7);
    device_log_flush();
    contents("wireless page=19 phase=4 rc=-7","ssid=");
    device_log_event(LOG_SLEEP_START,0,0,0);
    assert(device_log_clear(card));
    assert(!device_log_status().bytes && !device_log_status().lines && !access(SYSLOG_DIR,F_OK));
    device_log_flush();
    assert(access(SYSLOG_PATH,F_OK));
    mogo_free(log_state);
    log_state=NULL;
    device_log_init();
    assert(device_log_enabled());
    device_log_tick(5000,77,false);
    refuse=true;
    assert(!device_log_enable(false) && saved && device_log_enabled());
    refuse=false;
    assert(device_log_enable(false) && !saved && !device_log_enabled());
    writes=attempted;
    device_log_tick(66000,70,false);
    assert(writes==attempted && !locked);
    assert(device_log_clear(card) && !rmdir(SYSLOG_DIR));
    puts("PASS opt-in diagnostic preferences, restart, USB, swap, delayed retry and clear");
    return 0;
}
