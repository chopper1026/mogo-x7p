// SPDX-License-Identifier: GPL-3.0-only
/* The edge overlay exists on the glass only. Keep GRAY4 intact for the
 * destination draw, including pixels outside a partial page update. */
#include "mogo_native.h"
#include <rtdevice.h>
#include "epd_display_chunks.h"
#include <stdlib.h>

enum { HALF_H=68, EDGE_H=2*HALF_H+1, EDGE_W=42, RIM=3, STEP_MS=24 };
static const uint8_t depths[]={16,24,31,37,40,EDGE_W};
static struct {
    mogo_rect_t area;
    uint32_t started;
    unsigned next,rotation;
    bool right;
} cue;

static int reach_at(int row,int depth) {
    int d=abs(row-HALF_H),t=HALF_H-d;
    int weight=t*t,scale=weight+d*d;
    return (depth*weight+scale/2)/scale;
}

/* Inject only the curved silhouette. Sending the whole bounding box would
 * threshold the gray background around the arrow to black or white. */
static void draw_step(int depth) {
    int wing=(depth+4)/5,tip=(depth+wing-1)/2;
    bool vertical=cue.rotation&1;
    bool reverse=cue.right^(cue.rotation==2 || cue.rotation==3);
    bool flip=cue.rotation==1 || cue.rotation==2;
    uint8_t line[EDGE_W];
    for (int row=0;row<EDGE_H;row++) {
        int reach=reach_at(row,depth),dy=abs(row-HALF_H);
        if (!reach) continue;
        int ink_from=reach_at(row<HALF_H?row-1:row+1,depth)-RIM;
        for (int col=0;col<reach;col++) {
            int offset=col+dy-tip;
            bool arrow=(dy<=wing && offset>=-2 && offset<=1) ||
                       (dy==wing+1 && (offset==0 || offset==1));
            line[reverse?reach-1-col:col]=col>=ink_from || arrow?0:255;
        }
        int along=flip?EDGE_H-1-row:row,across=reverse?EDGE_W-reach:0;
        int x=cue.area.x+(vertical?along:across),y=cue.area.y+(vertical?across:along);
        epd_display_pipe_l8_portrait(line,vertical?1:reach,x,y,
                                    x+(vertical?0:reach-1),y+(vertical?reach-1:0));
    }
    epd_display_pipe_commit();
}

void edge_feedback_show(mogo_canvas_t *c,bool right,int origin_y) {
    if (!c || !c->bits || c->dirty.w || c->rotation>3 || cue.area.w) return;
    bool vertical=c->rotation&1;
    int h=vertical?WIDTH:HEIGHT;
    int top=origin_y-HALF_H;
    if (top<0) top=0;
    if (top>h-EDGE_H) top=h-EDGE_H;
    if (c->rotation==1 || c->rotation==2) top=h-EDGE_H-top;
    bool far_side=right^(c->rotation==2 || c->rotation==3);
    mogo_rect_t r=vertical?(mogo_rect_t){top,far_side?HEIGHT-EDGE_W:0,EDGE_H,EDGE_W}:
                           (mogo_rect_t){far_side?WIDTH-EDGE_W:0,top,EDGE_W,EDGE_H};
    /* Leave any live slider alone. Zero drive arguments select the panel's
     * temperature-adjusted A2 profile and preserve its cold-start guard. */
    if (epd_display_pipe_active() || !native_slider_buffer(r) ||
        !epd_display_pipe_begin(0,0,0)) return;
    cue.area=r;
    cue.right=right;
    cue.rotation=c->rotation;
    cue.started=native_ms();
    cue.next=1;
    draw_step(depths[0]);
}

bool edge_feedback_pending(void) { return cue.area.w!=0; }

void edge_feedback_stop(void) {
    if (cue.next) native_slider_stop();
    cue.next=0;
}

uint32_t edge_feedback_delay(uint32_t limit) {
    if (!cue.next) return limit;
    uint32_t elapsed=native_elapsed(cue.started),due=cue.next*STEP_MS;
    if (elapsed>=due) return 0;
    return due-elapsed<limit?due-elapsed:limit;
}

/* One update per loop. If the UI was delayed, skip stale poses. */
bool edge_feedback_step(void) {
    if (!cue.next) return false;
    if (!epd_display_pipe_active()) { cue.next=0; return false; }
    unsigned step=native_elapsed(cue.started)/STEP_MS;
    if (step<cue.next) return true;
    if (!epd_display_pipe_sync(16)) {
        edge_feedback_stop();
        return false;
    }
    unsigned last=sizeof depths/sizeof depths[0]-1;
    if (step>last) step=last;
    draw_step(depths[step]);
    cue.next=step+1;
    if (step<last) return true;
    edge_feedback_stop();
    return false;
}

/* Consume on the first normal submission, even if the page itself has no
 * damage. A failed presentation already requests a full-screen retry. */
void edge_feedback_merge(mogo_canvas_t *c) {
    if (!cue.area.w) return;
    edge_feedback_stop();
    mogo_rect_t a=cue.area,d=c->dirty;
    cue.area=(mogo_rect_t){0};
    if (d.w) {
        int right=a.x+a.w,bottom=a.y+a.h;
        if (d.x+d.w>right) right=d.x+d.w;
        if (d.y+d.h>bottom) bottom=d.y+d.h;
        if (d.x<a.x) a.x=d.x;
        if (d.y<a.y) a.y=d.y;
        a.w=right-a.x;
        a.h=bottom-a.y;
    }
    c->dirty=a;
}
