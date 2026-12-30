// SPDX-License-Identifier: GPL-3.0-only
#include "device_log.h"
#include "log_send.h"
#include "system_log_core.h"
#include "mogo_memory.h"
#include "storage_file.h"
#include "system_time.h"
#include "platform/epd_crash_capture.h"
#include "epd_app_profile.h"
#include <stdio.h>
#include <string.h>

#define PREF_DIR STORAGE_FLASH_ROOT "/mogo"
#define PREF_FILE PREF_DIR "/diagnostics.bin"
#define PREF_MAGIC 0x31474C58u

typedef struct {
    syslog_ring_t normal;
    syslog_crit_ring_t important;
    syslog_file_t file;
    uint8_t bytes[SYSLOG_RING_DEFAULT_BYTES];
    char slots[SYSLOG_CRIT_SLOTS][SYSLOG_CRIT_LINE_MAX], batch[SYSLOG_FLUSH_CHUNK_BYTES];
    size_t pending;
    uint32_t session, last_write, last_sample, lines, lost, errors;
    bool attached, failed;
} recorder_t;
static recorder_t *log_state;
static uint32_t tick_ms;
static int current_page;

static const char *const events[]={
    [LOG_BOOT_INFO]="boot=%u crashes=%u reset=%u",
    [LOG_PAGE_CHANGE]="page=%d from=%d",
    [LOG_WIRELESS]="wireless page=%d phase=%d rc=%d",
    [LOG_PANEL_FAILURE]="display_failed full=%d page=%d",
    [LOG_FONT_FAILURE]="font_failed page=%d",
    [LOG_SLEEP_START]="preparing_sleep page=%d",
    [LOG_RESUMED]="resume user=%d",
    [LOG_SLEEP_REPORT]="sleep elapsed_s=%d deep_returns=%d timer_wakes=%d",
    [LOG_SLEEP_VOLTAGE]="sleep before_mv=%d wake_mv=%d",
    [LOG_STOPPING]="shutdown page=%d",
    [LOG_HEARTBEAT]="awake battery=%d charging=%d page=%d",
    [LOG_CARD_READY]="card_ready page=%d"
};

bool device_log_enabled(void) { return log_state!=NULL; }

void device_log_event(device_event_t event,int a,int b,int c) {
    recorder_t *r=log_state;
    if (event==LOG_PAGE_CHANGE) current_page=a;
    if (!r || !r->attached || (unsigned)event>=sizeof events/sizeof events[0]) return;
    char body[128],line[224];
    if (event==LOG_FONT_FAILURE || event==LOG_SLEEP_START || event==LOG_STOPPING ||
        event==LOG_CARD_READY) a=current_page;
    if (event==LOG_PANEL_FAILURE) b=current_page;
    int n=event==LOG_BOOT_INFO?
        snprintf(body,sizeof body,events[event],(unsigned)a,(unsigned)b,(unsigned)c):
        snprintf(body,sizeof body,events[event],a,b,c);
    if (n<=0 || (size_t)n>=sizeof body) return;
    size_t size=syslog_format_line(line,sizeof line,(int64_t)tick_ms*1000,
                                   system_time_get_utc(),body,(size_t)n);
    if (!size) return;
    if (event==LOG_HEARTBEAT || event==LOG_PAGE_CHANGE || event==LOG_WIRELESS)
        syslog_ring_push(&r->normal,line,size);
    else syslog_crit_push(&r->important,line,size);
}

void device_log_resume(uint32_t now,bool user) {
    // The last awake tick can be hours old. Queue only, as with other events.
    tick_ms=now;
    device_log_event(LOG_RESUMED,user,0,0);
}

static unsigned line_count(const char *data,size_t count) {
    unsigned lines=0;
    for (size_t i=0;i<count;i++) if (data[i]=='\n') lines++;
    return lines;
}

// Never carry a retry or a pending batch to the next removable volume.
static void reset_session(recorder_t *r) {
    r->lost+=line_count(r->batch,r->pending)+r->important.count;
    while (r->normal.len) {
        size_t bytes=syslog_ring_pop(&r->normal,r->batch,sizeof r->batch);
        r->lost+=line_count(r->batch,bytes);
    }
    syslog_crit_reset(&r->important);
    r->file=(syslog_file_t){.header_needed=true};
    r->attached=false;
    r->failed=false;
    r->pending=0;
}

static void bind_card(recorder_t *r) {
    if (r->attached && !storage_session_preserved(STORAGE_SD,r->session)) reset_session(r);
    if (r->attached || !storage_card_io_available()) return;
    r->session=storage_card_session();
    if (!storage_session_valid(STORAGE_SD,r->session)) return;
    r->attached=true;
    r->file.header_needed=true;
    uint32_t boots,crashes,reason;
    epd_crash_get_boot_stats(&boots,&crashes,&reason);
    device_log_event(LOG_BOOT_INFO,(int)boots,(int)crashes,(int)reason);
    device_log_event(LOG_CARD_READY,0,0,0);
}

static bool usable(uint32_t session) {
    return storage_card_io_available() && storage_session_valid(STORAGE_SD,session);
}

// Main-loop ownership prevents concurrent mutation. Only a single batch is
// written per awake tick. A failed close cannot safely be retried.
static bool write_batch(recorder_t *r) {
    if (log_send_busy() || !r->attached || !usable(r->session) || !storage_try_lock()) return false;
    bool ok=false;
    if (usable(r->session)) {
        if (!r->pending) {
            while (r->important.count && sizeof r->batch-r->pending>=SYSLOG_CRIT_LINE_MAX)
                r->pending+=syslog_crit_pop(&r->important,r->batch+r->pending,sizeof r->batch-r->pending);
            r->pending+=syslog_ring_pop(&r->normal,r->batch+r->pending,sizeof r->batch-r->pending);
        }
        r->file.retry_safe=true;
        ok=storage_mkdirs(SYSLOG_DIR) && usable(r->session) &&
           syslog_file_append(&r->file,NULL,SYSLOG_PATH,SYSLOG_BACKUP_PATH,
                              SYSLOG_FILE_LIMIT,r->session,"product=mogo-x7p fw=" EPD_FW_VERSION,
                              r->batch,r->pending);
        r->last_write=tick_ms;
        r->failed=!ok;
        if (!ok) r->errors++;
        if (ok || !r->file.retry_safe) {
            unsigned count=line_count(r->batch,r->pending);
            if (ok) r->lines+=count;
            else r->lost+=count;
            r->pending=0;
        }
    }
    storage_unlock();
    return ok;
}

static bool queued(const recorder_t *r) {
    return r->pending || r->normal.len || r->important.count;
}

void device_log_flush(void) {
    recorder_t *r=log_state;
    if (!r) return;
    // Bound foreground work on lock and power transitions.
    for (unsigned i=0;i<3 && queued(r);i++) if (!write_batch(r)) break;
}

static recorder_t *create(void) {
    recorder_t *r=mogo_calloc(1,sizeof *r);
    if (r) {
        syslog_ring_init(&r->normal,r->bytes,sizeof r->bytes);
        syslog_crit_init(&r->important,r->slots,SYSLOG_CRIT_SLOTS);
    }
    return r;
}

void device_log_init(void) {
    uint8_t enabled=0;
    if (!log_state && storage_record_load(PREF_FILE,PREF_MAGIC,1,&enabled,1) && enabled==1)
        log_state=create();
}

bool device_log_enable(bool enable) {
    if (enable==device_log_enabled()) return true;
    recorder_t *next=enable?create():NULL;
    if (enable && !next) return false;
    uint8_t flag=enable;
    if (!storage_mkdirs(PREF_DIR) || !storage_record_save(PREF_FILE,PREF_MAGIC,1,&flag,1)) {
        if (next) mogo_free(next);
        return false;
    }
    if (log_state) {
        device_log_flush();
        mogo_free(log_state);
    }
    log_state=next;
    if (next) bind_card(next);
    return true;
}

void device_log_tick(uint32_t now,int percent,bool charging) {
    recorder_t *r=log_state;
    tick_ms=now;
    if (!r) return;
    bind_card(r);
    if (!r->attached) return;
    if (now-r->last_sample>=60000u) {
        device_log_event(LOG_HEARTBEAT,percent,charging,current_page);
        r->last_sample=now;
    }
    if (!queued(r) || (r->failed && now-r->last_write<30000u)) return;
    if (r->important.count || r->normal.len>=8192u || now-r->last_write>=5000u) write_batch(r);
}

device_log_status_t device_log_status(void) {
    recorder_t *r=log_state;
    device_log_status_t s={.enabled=r!=NULL,.session=storage_card_session()};
    if (r) {
        s.lines=r->lines;
        s.errors=r->errors;
        s.dropped=r->lost+r->normal.dropped_lines+r->important.dropped;
    }
    if (usable(s.session) && storage_try_lock()) {
        if (usable(s.session)) {
            uint32_t active,previous;
            syslog_file_stat(SYSLOG_PATH,SYSLOG_BACKUP_PATH,&active,&previous);
            s.ready=true;
            s.bytes=active+previous;
        }
        storage_unlock();
    }
    return s;
}

bool device_log_clear(uint32_t session) {
    if (log_send_busy() || !usable(session) || !storage_try_lock()) return false;
    bool ok=usable(session) && syslog_file_clear(NULL,SYSLOG_PATH,SYSLOG_BACKUP_PATH);
    storage_unlock();
    if (ok && log_state) {
        recorder_t *r=log_state;
        reset_session(r);
        r->session=session;
        r->attached=true;
        r->lost=r->lines=r->errors=r->normal.dropped_lines=r->important.dropped=0;
    }
    return ok;
}
