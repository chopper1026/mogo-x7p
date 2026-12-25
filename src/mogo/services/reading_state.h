// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "book/document.h"
#include "storage.h"

enum { READING_HISTORY=128, READING_LEGACY_MARKS=16, READING_RECENT=4 };
typedef struct {
    char path[STORAGE_PATH_MAX];
    mogo_position_t pos;
} reading_recent_t;

/* Read-only snapshot of the alpha.4–7 layout. Never write this file. */
typedef struct {
    char path[STORAGE_PATH_MAX];
    mogo_position_t pos;
    uint32_t depth;
    mogo_position_t history[READING_HISTORY];
    uint32_t marked;
    mogo_position_t marks[READING_LEGACY_MARKS];
} reading_legacy_book_t;
typedef struct {
    reading_legacy_book_t books[READING_RECENT];
    uint32_t size,dark;
} reading_legacy_t;

typedef struct {
    char path[STORAGE_PATH_MAX];
    uint32_t bytes,sample;
} reading_owner_t;
typedef struct {
    reading_owner_t owner;
    mogo_position_t pos;
    uint64_t read_ms;
    uint32_t turns,depth,legacy_marks,reserved;
    mogo_position_t history[READING_HISTORY];
} reading_progress_t;

#define READING_PROGRESS_PCT_FLAG 0x80000000u
static inline bool reading_progress_has_pct(const reading_progress_t *p) {
    return p && (p->reserved & 0xFFFFFF00u)==READING_PROGRESS_PCT_FLAG && (p->reserved & 0xFFu)<=100u;
}
static inline uint8_t reading_progress_pct(const reading_progress_t *p) {
    return reading_progress_has_pct(p)?(uint8_t)(p->reserved & 0xFFu):0;
}
static inline void reading_progress_set_pct(reading_progress_t *p,unsigned pct) {
    if (p) p->reserved=READING_PROGRESS_PCT_FLAG | (pct>100u?100u:pct);
}
typedef void (*reading_progress_scan_cb)(const reading_progress_t *progress,void *ctx);
void reading_progress_scan(const char *internal,reading_progress_scan_cb cb,void *ctx);

typedef struct {
    uint32_t magic,version,count,crc;
    reading_owner_t owner;
    mogo_position_t items[];
} reading_marks_t;
typedef struct reading_state {
    struct reading_state *retry_next;
    reading_progress_t progress;
    reading_marks_t *marks;
    uint8_t *selected;
    unsigned selected_count;
    char progress_file[128],marks_file[128];
    uint32_t session,last_tick,activity,elapsed_dirty,attempt;
    uint32_t pending_turns,frame,marks_attempt;
    int64_t modified;
    bool has_progress,progress_error,marks_error,marks_pending;
    bool modified_book,ticking,dirty,turn_pending;
} reading_state_t;

/* Caller holds the factory storage lock around all file operations. Only
 * reading_state_release and the pure page queries are independent of I/O. */
bool reading_identify(const char *path,reading_owner_t *out,int64_t *modified);
bool reading_valid_path(const char *path,const char *root);
bool reading_legacy_load(const char *root,reading_legacy_t *legacy);
reading_state_t *reading_state_open(const char *path,const char *internal,const char *card,uint32_t session);
void reading_state_release(reading_state_t *state);
bool reading_same_source(const reading_state_t *state);
bool reading_verify_source(const reading_state_t *state);
void reading_bind(reading_state_t *state,const mogo_page_source_t *source);
bool reading_flush(reading_state_t *state,uint32_t now);
void reading_tick(reading_state_t *state,uint32_t now,bool body,bool activity);
unsigned reading_mark_count(const reading_state_t *state);
bool reading_marked(const reading_state_t *state,mogo_position_t pos,uint32_t end);
bool reading_toggle(reading_state_t *state,mogo_position_t pos,uint32_t end);
bool reading_edit(reading_state_t *state);
void reading_cancel_edit(reading_state_t *state);
bool reading_selected(const reading_state_t *state,unsigned index);
void reading_select(reading_state_t *state,unsigned first,unsigned count);
bool reading_delete(reading_state_t *state);
bool reading_clear_progress(const char *path,const char *internal,const char *card,uint32_t session);
bool reading_relocate_path(const char *old_path,const char *new_path,const char *internal,const char *card,uint32_t session);

/* Keep the calendar separate from the monotonic session timer. */
typedef struct {
    uint64_t total_ms,total_turns;
    struct { int32_t day; uint32_t ms,turns; } slots[32];
} reading_days_t;
void reading_days_add(reading_days_t *d,int32_t day,uint32_t ms,unsigned turns);
bool reading_days_recent(const reading_days_t *d,int32_t today,uint32_t seconds[30]);
