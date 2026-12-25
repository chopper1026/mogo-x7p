// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reader_paint.h"
#include "dashboard.h"
#include "ui/mogo_nav.h"


enum chart_icon { UI_ICON_CHEVRON_LEFT, UI_ICON_CHEVRON_RIGHT, UI_ICON_CHART_COLUMN,
                    UI_ICON_BOOK_OPEN, UI_ICON_HOUSE, UI_ICON_ZAP, UI_ICON_CLOCK };
static inline void ui_draw_icon(mogo_canvas_t *fb,int cx,int cy,int px,enum chart_icon icon,uint8_t gray) {
    int index=icon==UI_ICON_CLOCK?9:icon==UI_ICON_ZAP?8:
              icon==UI_ICON_CHART_COLUMN?7:icon==UI_ICON_BOOK_OPEN?6:5;
    for (int y=0;y<px;y++) for (int x=0;x<px;x++) {
        unsigned ink;
        if (icon==UI_ICON_HOUSE) {
            int pos=(y*44/px)*44+x*44/px;
            ink=(mogo_tabs[pos/2]>>(pos&1?0:4))&15;
        } else {
            int u=x*32/px;
            ink=dashboard_icon_pixel(index,icon==UI_ICON_CHEVRON_LEFT?31-u:u,y*32/px);
        }
        if (ink==15) continue;
        int xx=cx-px/2+x,yy=cy-px/2+y;
        unsigned bg=mogo_gray(fb,xx,yy);
        mogo_pixel(fb,xx,yy,(bg*ink+((gray+8)/17)*(15-ink)+7)/15);
    }
}
static inline void ui_fill_rect_fast(mogo_rect_t r,uint8_t gray,mogo_canvas_t *fb) {
    mogo_fill(fb,r,(gray+8)/17);
}
static inline void chart_pixel(int x,int y,uint8_t gray,mogo_canvas_t *fb) {
    mogo_pixel(fb,x,y,(gray+8)/17);
}
static inline mogo_rect_t ui_inset_rect(mogo_rect_t r,int pad) {
    return (mogo_rect_t){r.x+pad,r.y+pad,r.w-pad*2,r.h-pad*2};
}
static inline void ui_fill_round_rect_raw(mogo_canvas_t *fb,mogo_rect_t r,int rad,uint8_t gray) {
    if (r.w<1 || r.h<1) return;
    if (2*rad>r.w) rad=r.w/2;
    if (2*rad>r.h) rad=r.h/2;
    rounded((painter_t){.c=fb},r.x,r.y,r.w,r.h,rad,(gray+8)/17);
}
static inline void ui_draw_round_rect_raw(mogo_canvas_t *fb,mogo_rect_t r,int rad,uint8_t gray) {
    if (r.w<1 || r.h<1) return;
    if (2*rad>r.w) rad=r.w/2;
    if (2*rad>r.h) rad=r.h/2;
    for (int y=0;y<r.h;y++) {
        int left=0,inner=1;
        while (left<rad && !ui_home_card_in_round_rect(left,y,r.w,r.h,rad)) left++;
        if (!y || y==r.h-1) ui_fill_rect_fast((mogo_rect_t){r.x+left,r.y+y,r.w-2*left,1},gray,fb);
        else {
            while (inner<rad && !ui_home_card_in_round_rect(inner-1,y-1,r.w-2,r.h-2,rad-1)) inner++;
            if (inner<=left) inner=left+1;
            ui_fill_rect_fast((mogo_rect_t){r.x+left,r.y+y,inner-left,1},gray,fb);
            ui_fill_rect_fast((mogo_rect_t){r.x+r.w-inner,r.y+y,inner-left,1},gray,fb);
        }
    }
}
static inline int chart_text(mogo_canvas_t *fb,int x,int y,int px,const char *s,bool inverted) {
    int start=x;
    for (size_t left=strlen(s);left;) {
        uint32_t cp;
        size_t n=book_txt_utf8_one((const uint8_t *)s,left,&cp);
        if (!n || n>left) break;
        x+=dashboard_glyph(fb,x,y-px*2/3,cp,px,inverted?15:0,inverted?0:15);
        s+=n; left-=n;
    }
    return x-start;
}
static inline int ui_text_fixed_width_px(int px,const char *s) {
    return chart_text(NULL,0,0,px,s,false);
}
static inline void ui_text_fixed_vc(mogo_canvas_t *fb,int x,int y,int px,const char *s,enum chart_align align,bool inverted) {
    if (align!=ALIGN_LEFT) x-=ui_text_fixed_width_px(px,s)/(align==ALIGN_RIGHT?1:2);
    chart_text(fb,x,y,px,s,inverted);
}
