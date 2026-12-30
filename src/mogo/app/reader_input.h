// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reader_controls.h"
#include "reader_paint.h"

/* RC_DOUBLE stays reserved as slot 1 for stored input.bin compatibility. */
enum { RC_SINGLE, RC_DOUBLE, RC_HOLD, RC_HOLD_MS=500 };
enum { RC_ICON_LEFT=0, RC_ICON_RIGHT=1, RC_ICON_FIRST=2, RC_ICON_LAST=3,
       RC_ICON_UP=4, RC_ICON_DOWN=5, RC_ICON_CHECK=6, RC_ICON_BACK=7, RC_ICON_ROTATE=8 };
typedef struct { unsigned key; uint32_t at,duration; } rc_press_t;
/* Resolve a completed key press to RC_SINGLE or RC_HOLD. */
int rc_click_event(rc_press_t press,bool reader,bool has_hold);
static inline bool rc_input_panel(rc_panel_t p) {
    return p==RC_SETTINGS || (p>=RC_PAGE_SETTINGS && p<=RC_AUTO);
}
rc_input_t rc_input_default(bool reverse);
bool rc_input_valid(const rc_input_t *);
unsigned rc_interval(unsigned i);
enum { RC_UNATTENDED_MS=30u*60u*1000u };
uint32_t rc_turn_delay(const rc_timer_t *timer,unsigned seconds,uint32_t now);
bool rc_due(rc_timer_t *timer,unsigned seconds,uint32_t now,bool eligible);
rc_action_t rc_binding_choice(unsigned option);
rc_action_t rc_input_hit(rc_panel_t,int x,int y);
void rc_icon(painter_t,int index,int cx,int cy,int bg);
void page_back_icon(mogo_canvas_t *);
void page_back_icon_at(mogo_canvas_t *,int x,int y);
void rc_back_icon(painter_t,int top);
void rc_sheet(painter_t,int top,const char *title,bool back);
void rc_lock_icon(painter_t,int cx,int cy,int ink,int bg);
void rc_rotate_icon(painter_t,int cx,int cy,int ink,int bg);
void rc_copy_icon(painter_t,int cx,int cy,int ink,int bg);
void rc_check_badge(painter_t,int cx,int cy);
void rc_switch(painter_t,int x,int cy,bool on,bool locked);
void rc_pill_slider(painter_t,mogo_rect_t r,const char *left,const char *right,
                    const char *value,int index,int count,int left_px,int right_px);
void rc_weight_text(char *out,size_t size,int steps,bool english);
void rc_input_draw(painter_t,const rc_state_t *,const rc_view_t *);
