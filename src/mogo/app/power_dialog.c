/* SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 * Adapted from E4P main/ui/ui_power_dialog.c for the native X7pro
 * GRAY4 canvas, system font scaling and English interface. */
#include "power_dialog.h"
#include "chart_paint.h"
#include "../../../assets/mogo/power.inc"
#include <stdlib.h>

#define TR(zh,en) (english ? (en) : (zh))
enum { CENTER=MOGO_WIDTH/2, SLOP=24 };

mogo_rect_t power_button_rect(power_action_t action) {
    switch (action) {
    case POWER_SHUTDOWN: return (mogo_rect_t){56,432,MOGO_WIDTH-112,140};
    case POWER_RESTART: return (mogo_rect_t){56,600,MOGO_WIDTH-112,132};
    case POWER_CANCEL: return (mogo_rect_t){CENTER-230,876,460,104};
    default: return (mogo_rect_t){0};
    }
}

static bool hit(power_action_t action,int x,int y) {
    mogo_rect_t r=power_button_rect(action);
    return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}

void power_dialog_press(power_dialog_t *dialog,int x,int y) {
    *dialog=(power_dialog_t){.x=x,.y=y};
    for (power_action_t a=POWER_CANCEL;a<=POWER_RESTART;a++) {
        if (hit(a,x,y)) {
            dialog->target=a;
            break;
        }
    }
}

power_action_t power_dialog_move(power_dialog_t *dialog,int x,int y,bool release) {
    power_action_t target=dialog->target;
    if (!hit(target,x,y) || abs(x-dialog->x)>SLOP || abs(y-dialog->y)>SLOP)
        target=POWER_NONE;
    dialog->target=release?POWER_NONE:target;
    return release?target:POWER_NONE;
}

static void icon(mogo_canvas_t *c,int cx,int cy,const unsigned char *mask,int size,bool inverse) {
    for (int i=0;i<size*size;i++) {
        int gray=(mask[i/2]>>(i%2?0:4))&15;
        mogo_pixel(c,cx-size/2+i%size,cy-size/2+i/size,inverse?15-gray:gray);
    }
}

static void disc(mogo_canvas_t *c,int cx,int cy,int radius,int ink,bool outline) {
    int d=radius*2;
    rounded((painter_t){.c=c},cx-radius,cy-radius,d,d,radius,ink);
    if (outline) rounded((painter_t){.c=c},cx-radius+2,cy-radius+2,d-4,d-4,radius-2,15);
}

static void cancel_label(mogo_canvas_t *c,mogo_rect_t r,int ink,bool english) {
    const char *label=TR("取消","Cancel");
    int px=ui_fit_px(ui_px(34),r.w-122,r.h-28,label);
    int width=ui_fixed_run(NULL,0,0,px,label,ink,15-ink,false);
    int x=r.x+(r.w-width-38)/2,cy=r.y+r.h/2;
    for (int i=-9;i<=9;i++) {
        mogo_fill(c,(mogo_rect_t){x+10+i,cy+i-1,3,3},ink);
        mogo_fill(c,(mogo_rect_t){x+10+i,cy-i-1,3,3},ink);
    }
    ui_fixed_run(c,x+38,cy,px,label,ink,15-ink,false);
}

void power_button_draw(mogo_canvas_t *c,power_action_t action,power_button_view_t state,bool english) {
    mogo_rect_t r=power_button_rect(action);
    if (!r.w) return;
    bool active=state!=POWER_IDLE_VIEW,busy=state==POWER_BUSY_VIEW;
    bool primary=action==POWER_SHUTDOWN;
    int ink=active?15:0,cy=r.y+r.h/2;
    int radius=action==POWER_CANCEL?r.h/2:22;
    mogo_fill(c,r,15);
    ui_fill_round_rect_raw(c,r,radius,0);
    if (!active) {
        int border=primary?3:2;
        ui_fill_round_rect_raw(c,ui_inset_rect(r,border),radius-border,255);
    } else if (busy) {
        for (int i=6;i<=7;i++) ui_draw_round_rect_raw(c,ui_inset_rect(r,i),radius-i,255);
    }
    if (action==POWER_CANCEL) {
        cancel_label(c,r,ink,english);
        return;
    }
    disc(c,r.x+72,cy,primary?34:32,ink,!primary && !active);
    icon(c,r.x+72,cy,primary?dialog_power_36:dialog_rotate_cw_34,primary?36:34,primary && !active);
    int tx=r.x+128,tw=r.w-202;
    if (busy) {
        icon(c,r.x+r.w-44,cy,dialog_check_32,32,true);
        ui_line(c,tx,cy,tw,r.h-60,36,primary?TR("正在关机…","Powering off…"):TR("正在重启…","Restarting…"),
                ALIGN_LEFT,15,0);
    } else {
        icon(c,r.x+r.w-44,cy,dialog_chevron_right_30,30,active);
        int title=primary?54:50,sub=primary?38:36;
        int y=r.y+(r.h-title-sub-6)/2;
        ui_line(c,tx,y+title/2,tw,title,primary?38:36,primary?TR("关机","Power off"):TR("重启","Restart"),
                ALIGN_LEFT,ink,15-ink);
        ui_line(c,tx,y+title+6+sub/2,tw,sub,22,
                primary?TR("保存并立即关机","Save and power off now"):TR("保存并重新启动","Save and restart"),
                ALIGN_LEFT,ink,15-ink);
    }
}

void power_dialog_draw(mogo_canvas_t *c,bool english) {
    mogo_fill(c,(mogo_rect_t){0,0,MOGO_WIDTH,MOGO_HEIGHT},15);
    disc(c,CENTER,212,46,0,true);
    icon(c,CENTER,212,dialog_power_48,48,false);
    ui_line(c,CENTER,316,MOGO_WIDTH-128,76,42,TR("电源选项","Power options"),ALIGN_CENTER,0,15);
    mogo_fill(c,(mogo_rect_t){CENTER-24,372,48,2},9);
    mogo_fill(c,(mogo_rect_t){192,804,MOGO_WIDTH-384,2},9);
    for (power_action_t a=POWER_CANCEL;a<=POWER_RESTART;a++)
        power_button_draw(c,a,POWER_IDLE_VIEW,english);
}
