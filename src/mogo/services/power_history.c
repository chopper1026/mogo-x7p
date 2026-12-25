// SPDX-License-Identifier: GPL-3.0-only
// E4P interval accounting with X7P-only LittleFS records. UI thread owns all state.
#include "power_history.h"
#include "storage_file.h"
#include "mogo_memory.h"
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

enum { WEEK=7*86400, CAPACITY=WEEK/300+512, MAGIC=0x31503758 };
typedef struct {
    uint32_t crc,magic,sequence,count;
    power_point_t points[CAPACITY];
} history_t;
_Static_assert(sizeof(power_point_t)==8 && offsetof(history_t,points)==16,"X7P energy record");
#define BASE STORAGE_FLASH_ROOT "/mogo"
static const char *const paths[]={BASE "/energy0.bin",BASE "/energy1.bin"};
static history_t *history;
static int active=-1,displayed=-1;
static bool loaded,dirty,discontinuity=true;
static uint32_t last_flush,last_valid_ms,last_utc;
static power_point_t live;

static bool valid(uint32_t utc) { return utc>=1704067200u && utc<4102444800u; }

static size_t payload_size(const history_t *data) {
    return offsetof(history_t, points) + data->count * sizeof(power_point_t);
}

// I/O 错误不能当成空记录覆盖。/ Never treat an I/O error as an empty history.
static int read_slot(int slot, history_t *data) {
    if (!storage_file_recover(paths[slot])) return -1;
    FILE *file=fopen(paths[slot],"rb");
    if (!file) return errno==ENOENT || errno==-ENOENT ? 0 : -1;
    bool ok=fread(data,offsetof(history_t,points),1,file)==1 &&
        data->magic==MAGIC && data->count && data->count<=CAPACITY &&
        fread(data->points,sizeof(power_point_t),data->count,file)==data->count &&
        fgetc(file)==EOF && data->crc==storage_crc32((const uint8_t *)data+4,payload_size(data)-4);
    bool error = ferror(file);
    if (fclose(file) || error) return -1;
    for (unsigned i = 0; ok && i < data->count; ++i) {
        const power_point_t *p = &data->points[i];
        ok = p->level <= 100 && p->gap <= 1 && p->charging <= 1 && !p->reserved &&
             valid(p->utc) && (!i || data->points[i-1].utc < p->utc);
    }
    return ok ? 1 : 0;
}

static void drop_front(history_t *data, unsigned count) {
    data->count -= count;
    memmove(data->points, data->points+count, data->count*sizeof(power_point_t));
}

static bool load_slots(void) {
    if (!storage_available(STORAGE_FLASH) || !storage_mkdirs(BASE)) return false;
    history_t *tmp = mogo_alloc(sizeof(*tmp));
    if (!tmp) return false;
    int best = -1;
    uint32_t sequence = 0;
    bool ok = true;
    for (int i = 0; i < 2; ++i) {
        int status = read_slot(i, tmp);
        if (status < 0) { ok = false; break; }
        if (status && (best < 0 || (int32_t)(tmp->sequence - sequence) > 0)) {
            best = i;
            sequence = tmp->sequence;
        }
    }
    if (ok && best >= 0) {
        ok = read_slot(best, tmp) == 1;
        if (ok) {
            // 卷稍后才可用时，保留本次开机的观测。/ Merge current-session samples after a late mount.
            while (tmp->count && history->count && tmp->points[tmp->count-1].utc >= history->points[0].utc)
                --tmp->count;
            if (tmp->count + history->count > CAPACITY)
                drop_front(tmp, tmp->count + history->count - CAPACITY);
            memcpy(tmp->points+tmp->count, history->points, history->count*sizeof(power_point_t));
            tmp->count += history->count;
            memcpy(history, tmp, payload_size(tmp));
            active = best;
        }
    }
    mogo_free(tmp);
    return ok;
}

static void save_history(void) {
    if (!history || !dirty) return;
    if (!loaded) loaded = load_slots();
    if (!loaded || !storage_available(STORAGE_FLASH)) return;
    int slot=active==0?1:0;
    history->magic=MAGIC;
    ++history->sequence;
    size_t size=payload_size(history);
    history->crc=storage_crc32((const uint8_t *)history+4,size-4);
    if (storage_file_replace(paths[slot],history,size)) {
        active=slot;
        dirty=false;
    } else --history->sequence;
}

// A short final interval is still measured. Save it to RAM before a gap;
// the sleep transition must not initiate flash I/O.
static void keep_tail(void) {
    if (history && history->count) {
        const power_point_t *last = &history->points[history->count-1];
        if (live.utc > last->utc && live.level != last->level) {
            if (history->count == CAPACITY) drop_front(history, 1);
            history->points[history->count++] = live;
            dirty = true;
        }
    }
}

static void observe(uint32_t utc,uint32_t ms,int level,bool charging) {
    if (!valid(utc) || level < 0 || level > 100) {
        keep_tail();
        live=(power_point_t){0};
        discontinuity=true;
        return;
    }
    power_point_t previous = live;
    // 校时跳变、重启和长时间缺测均断开。/ Break on clock jumps, restarts and long gaps.
    int64_t elapsed = (ms-last_valid_ms)/1000;
    int64_t skew = (int64_t)utc-last_utc-elapsed;
    if (elapsed > 600 || skew < -5 || skew > 5 || utc < last_utc) discontinuity = true;
    last_valid_ms = ms;
    last_utc = utc;
    while (history->count && history->points[history->count-1].utc > utc) --history->count;
    unsigned expired = 0;
    while (expired < history->count && history->points[expired].utc < utc-WEEK) ++expired;
    if (expired) { drop_front(history, expired); dirty = true; }
    power_point_t *last = history->count ? &history->points[history->count-1] : NULL;
    // 充放电切换前补上上一状态的末点，短周期内的变化也能分别计入。
    // Keep the last level of the outgoing phase so short charge/discharge cycles stay separate.
    if (last && previous.utc > last->utc && previous.utc < utc && (discontinuity || previous.charging != charging) &&
        previous.level != last->level) {
        if (history->count == CAPACITY) drop_front(history, 1);
        last = &history->points[history->count++];
        *last = previous;
    }
    live = (power_point_t){utc, level, charging, discontinuity || !last || utc-last->utc > 600, 0};
    if (last && last->utc == utc) {
        live.gap |= last->gap;
        *last = live;
    } else {
        if (last && !live.gap && last->charging == charging && utc-last->utc < 300) return;
        if (history->count == CAPACITY) drop_front(history, 1);
        history->points[history->count++] = live;
    }
    dirty = true;
    discontinuity = false;
}

void power_history_break(void) {
    keep_tail();
    live=(power_point_t){0};
    displayed=-1;
    discontinuity=true;
}

void power_history_sample(uint32_t ms,uint32_t utc,int level,bool charging) {
    displayed=(unsigned)level<=100 ? level : -1;
    if (!history) {
        if (displayed<0 || !valid(utc)) return;
        history=mogo_calloc(1,sizeof *history);
        if (!history) return;
        storage_lock();
        loaded=load_slots();
        storage_unlock();
        last_flush=ms;
    }
    observe(utc,ms,displayed,charging);
    if (ms-last_flush>=3600000u) power_history_flush(ms);
}

void power_history_flush(uint32_t ms) {
    keep_tail();
    if (dirty) {
        storage_lock();
        save_history();
        storage_unlock();
    }
    last_flush=ms;
}

static void accumulate(power_period_t *bin, const power_point_t *a, const power_point_t *b) {
    int change = b->level - a->level;
    if (b->gap) {
        bin->gap = true;
        bin->gap_delta += change;
    } else {
        bin->measured = true;
        if (change < 0) bin->used += -change;
        else bin->gained += change;
    }
    if (bin->first < 0) bin->first = a->level;
    bin->last = b->level;
}

void power_history_view(power_view_t *view,bool week,uint32_t now,int zone_minutes) {
    *view=(power_view_t){.count=week?7:24,.level=displayed,.zone_minutes=zone_minutes};
    if (!valid(now)) return;
    int64_t zone=(int64_t)zone_minutes*60;
    int64_t midnight=((int64_t)now+zone)/86400*86400-zone;
    uint32_t end=now;
    for (int i=view->count-1;i>=0;--i) {
        uint32_t start=week?(uint32_t)(midnight-(6-i)*86400):end-3600;
        view->period[i]=(power_period_t){.start=start,.end=end,.first=-1,.last=-1};
        end=start;
    }
    if (!history) return;
    view->points = history->points;
    view->length = history->count;
    view->live = live;
    // 变化归到后一个采样所在时段，跨断点的差值单列。/ Assign changes to the later observation, keeping gaps separate.
    int index = 0;
    const power_point_t *prev = NULL;
    for (int i = 0; i <= view->length; ++i) {
        const power_point_t *p = i == view->length ? &view->live : &view->points[i];
        if (p->utc > now || (prev && p->utc <= prev->utc)) break;
        if (p->utc < view->period[0].start) { prev = p; continue; }
        while (index+1 < view->count && p->utc > view->period[index].end) ++index;
        power_period_t *bin = &view->period[index];
        if (prev && (prev->utc >= view->period[0].start || p->gap)) accumulate(bin, prev, p);
        else bin->first = bin->last = p->level;
        prev = p;
    }
    for (int i = 0; i < view->count; ++i) {
        view->used += view->period[i].used;
        view->measured |= view->period[i].measured;
        view->has_gap |= view->period[i].gap;
    }
}
