// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reader.h"
#include "ui_text.h"
#include "ui/ui_home_grid.h"
#include <string.h>

typedef struct { mogo_canvas_t *c; mogo_glyph_fn draw; } painter_t;
static inline void box(painter_t p,int x,int y,int w,int h,int ink)
{
    mogo_fill(p.c,(mogo_rect_t){x,y,w,h},ink);
}
static inline void rounded(painter_t p,int x,int y,int w,int h,int radius,int ink)
{
    if (w<=0 || h<=0) return;
    int r=radius>0?radius:0;
    if (r>w/2) r=w/2;
    if (r>h/2) r=h/2;
    /* The mask is symmetric. Merge identical runs instead of drawing a
     * horizontal scanline at a time into a column-major framebuffer. */
    box(p,x,y+r,w,h-2*r,ink);
    for (int row=0;row<r;) {
        int left=0;
        while (left<r && !ui_home_card_in_round_rect(left,row,w,h,r)) left++;
        int end=row+1;
        while (end<r && (!left || !ui_home_card_in_round_rect(left-1,end,w,h,r))) end++;
        box(p,x+left,y+row,w-2*left,end-row,ink);
        box(p,x+left,y+h-end,w-2*left,end-row,ink);
        row=end;
    }
}
static inline void frame(painter_t p,int top,int height)
{
    rounded(p,38,top+4,612,height,20,12);
    rounded(p,36,top,612,height,20,0);
    rounded(p,38,top+2,608,height-4,18,15);
}
static inline void label(painter_t p,int cx,int cy,int width,const char *s,int ink)
{
    ui_line(p.c,cx,cy,width,40,22,s,ALIGN_CENTER,ink,ink==15?0:15);
}
