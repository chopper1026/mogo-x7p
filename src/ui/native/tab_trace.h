// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#ifdef MOGO_TAB_TRACE
#include <stdint.h>
enum tab_marker {
    TT_FETCH, TT_LOCK, TT_READY, TT_DATA, TT_FETCHED,
    TT_PAINT, TT_BODY, TT_CONTENT, TT_PAINTED,
    TT_SUBMIT, TT_PACK, TT_SEND, TT_COPY, TT_COPIED, TT_BUILD,
    TT_HIST, TT_LUT, TT_GROUP, TT_ASSIGN, TT_MAP, TT_PHASES, TT_BUILT,
    TT_POWER, TT_RAIL, TT_SCAN,
#ifdef MOGO_TURN_TRACE
    TT_OPEN, TT_FONTS, TT_LAYOUT, TT_PAGE, TT_IMAGES, TT_CLOSE, TT_PAPER, TT_RESCAN,
#endif
    TT_COUNT
};
enum tab_sub {
    TS_PAUSE, TS_CLEAR, TS_STATUS, TS_THEME, TS_NAV, TS_PRIME, TS_COUNT
};
enum tab_stall_cause {
    STALL_NONE, STALL_WAIT, STALL_SERVICES, STALL_WARM_RECENT, STALL_WARM_FONT,
    STALL_DASH_IDLE, STALL_SHELF_WARM, STALL_WALLPAPER, STALL_HOME_BG,
    STALL_PAGES_BG, STALL_DISPLAY, STALL_COUNT
};
void tab_begin(int from,int to,uint32_t down,uint32_t up,int replay);
void tab_settings_switch(unsigned from,unsigned to,int swipe);
void tab_mark(enum tab_marker marker);
uint32_t tab_clock(void);
void tab_sub_add(enum tab_sub sub,uint32_t start);
void tab_stall_record(enum tab_stall_cause cause,uint32_t start);
void tab_font(unsigned ms,int reading);
void tab_full_reason(unsigned reason);
void tab_meta(unsigned free_kb,unsigned col,unsigned rip,unsigned extfont,unsigned zoom);
void tab_frame_rect(int w,int h,int full);
void tab_stats(int mode,uint32_t frames,uint32_t skipped,uint32_t scan,
               uint32_t eof,uint32_t power,uint32_t commit);
void tab_finish(int tab,int success);
#define tab_sub_start() tab_clock()
#define tab_sub_stop(kind,t0) tab_sub_add(TS_##kind,(t0))
#define tab_stall_start() tab_clock()
#define tab_stall_stop(kind,t0) tab_stall_record(STALL_##kind,(t0))
#else
#define tab_begin(...) ((void)0)
#define tab_settings_switch(...) ((void)0)
#define tab_mark(...) ((void)0)
#define tab_clock() (0u)
#define tab_sub_start() (0u)
#define tab_sub_stop(kind,t0) ((void)(t0))
#define tab_stall_start() (0u)
#define tab_stall_stop(kind,t0) ((void)(t0))
#define tab_font(...) ((void)0)
#define tab_full_reason(...) ((void)0)
#define tab_meta(...) ((void)0)
#define tab_frame_rect(...) ((void)0)
#define tab_stats(...) ((void)0)
#define tab_finish(...) ((void)0)
#endif

#ifdef MOGO_TURN_TRACE
#include "../../mogo/edge_trace.h"
typedef struct {
    edge_probe_t idle, scan;
    unsigned before, after, current;
} edge_frame_t;
void turn_memory(const edge_frame_t *frame);
enum turn_source { TURN_OTHER, TURN_TAP, TURN_SWIPE, TURN_KEY };
void turn_input(unsigned source,uint32_t down,uint32_t up);
void turn_begin(int next,int replay,unsigned format);
void turn_target(int moved,int cross);
void turn_submit(int ripple,int dark,unsigned cells);
void turn_mark(enum tab_marker marker);
void turn_preview(unsigned state);
void turn_worker(unsigned steps,unsigned join,unsigned warmio,unsigned warm);
void turn_neighbor(unsigned hit);
void turn_font(unsigned ms,int reading);
#else
#define turn_input(...) ((void)0)
#define turn_begin(...) ((void)0)
#define turn_target(...) ((void)0)
#define turn_submit(...) ((void)0)
#define turn_mark(...) ((void)0)
#define turn_preview(...) ((void)0)
#define turn_worker(...) ((void)0)
#define turn_neighbor(...) ((void)0)
#define turn_font(...) ((void)0)
#endif

#include "../../mogo/book_trace.h"
#ifdef MOGO_BOOK_TRACE
void book_begin(int opening,unsigned route,unsigned format);
void book_loaded(int ok,unsigned format,int resumed,int engine);
void book_retry(void);
unsigned book_close_id(void);
void book_journal_done(unsigned id,unsigned elapsed,unsigned wait,int ok);
void book_font_index(unsigned percent);
void book_font_read(void);
void book_saved(int dirty,int failed,int pending);
void book_end(int success,int unsaved);
#else
#define book_begin(...) ((void)0)
#define book_loaded(...) ((void)0)
#define book_retry() ((void)0)
#define book_font_index(...) ((void)0)
#define book_font_read() ((void)0)
#define book_saved(...) ((void)0)
#define book_end(...) ((void)0)
#endif
