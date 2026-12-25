// SPDX-License-Identifier: GPL-3.0-only
/* Only the active UI loop calls tick. Never wake a parked display, change
 * power policy, access TF or acknowledge a rotation during a partial update. */
#include "mogo_native.h"
#include "lock_view.h"
#include "app/lock_calendar.h"
#include "services/book_wallpaper.h"
#include <string.h>

enum { BADGE_W=128,BADGE_H=52 };
static struct {
    uint8_t background[BADGE_W*BADGE_H/2];
    lock_face_t drawn,painted;
    bool valid,english;
    unsigned mode;
    int x,y;
    uint32_t at;
} view;

static void background(mogo_canvas_t *c,bool save) {
    for (int x=0;x<BADGE_W;x++) for (int y=0;y<BADGE_H;y+=2) {
        int a=view.x+x,b=view.y+y;
        uint8_t *pair=view.background+(x*BADGE_H+y)/2;
        if (save) *pair=mogo_gray(c,a,b)|(mogo_gray(c,a,b+1)<<4);
        else {
            mogo_pixel(c,a,b,*pair&15);
            mogo_pixel(c,a,b+1,*pair>>4);
        }
    }
}

void native_lock_paint(mogo_canvas_t *c,unsigned mode,bool english) {
    view.mode=mode; view.english=english; view.valid=false;
    bool calendar=calendar_wall(mode);
    view.x=calendar?278:524; view.y=calendar?12:32;
    view.drawn=native_lock_sample(clock_wall(mode) || calendar);
    if (clock_wall(mode)) {
        mogo_fill(c,(mogo_rect_t){0,0,WIDTH,HEIGHT},15);
        lock_clock_draw(c,view.drawn,mode==WALL_CLOCK_WIDE,english);
    } else {
        if (calendar) lock_calendar_draw(c,view.drawn,mode==WALL_MONTH,english);
        background(c,true);
        lock_charge_draw(c,view.x,view.y,view.drawn.charge,english);
    }
}
void native_lock_confirm(bool success) {
    view.valid=success;
    if (success) { view.painted=view.drawn; view.at=native_ms(); }
}
void native_lock_leave(void) { memset(&view,0,sizeof view); }
static bool same_day(lock_face_t a,lock_face_t b) {
    return a.valid==b.valid && (!a.valid || (a.year==b.year && a.month==b.month &&
        a.day==b.day && a.weekday==b.weekday));
}
bool native_lock_tick(mogo_canvas_t *c,bool english) {
    if (!view.valid || c->dirty.w || view.mode!=home_wallpaper_settings().standby) return false;
    bool clock=clock_wall(view.mode);
    bool calendar=calendar_wall(view.mode);
    lock_face_t next=native_lock_sample(clock || calendar);
    bool date_changed=!same_day(view.painted,next);
    /* The caller already owns the full refresh path and retry policy. */
    if (calendar && (date_changed || view.english!=english)) return false;
    lock_charge_t a=view.painted.charge,b=next.charge;
    bool due=a.full!=b.full || a.charging!=b.charging || view.english!=english;
    if (clock && (date_changed || (next.valid && (view.painted.hour!=next.hour ||
        view.painted.minute!=next.minute)))) due=true;
    if ((clock || lock_badge(b)) && a.percent!=b.percent && native_elapsed(view.at)>=60000) due=true;
    if (!due) return true;
    view.english=english;
    view.drawn=next;
    if (clock) lock_clock_draw(c,next,view.mode==WALL_CLOCK_WIDE,english);
    else {
        background(c,false);
        lock_charge_draw(c,view.x,view.y,b,english);
    }
    bool ok=!c->dirty.w || native_present_partial(c);
    native_lock_confirm(ok);
    return ok;
}
