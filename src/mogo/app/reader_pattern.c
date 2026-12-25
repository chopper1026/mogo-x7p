/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 * Adapted from the product's ui_reader_background_pattern_pixel.
 * Enumerate occupied columns and rows directly, including both edge samples.
 */
#include "reader_pattern.h"

void reader_pattern(mogo_canvas_t *c,unsigned paper,mogo_rect_t r) {
    if (!c || (paper!=PAPER_GRID && paper!=PAPER_DOTS)) return;
    int width=c->rotation&1?MOGO_HEIGHT:MOGO_WIDTH;
    int height=c->rotation&1?MOGO_WIDTH:MOGO_HEIGHT;
    if (r.x<0 || r.y<0 || r.w<=0 || r.h<=0 || r.w>width-r.x || r.h>height-r.y) return;
    bool dots=paper==PAPER_DOTS;
    int pitch=dots?32:24, size=dots?4:1;
    int sx=width-size,sy=height-(dots?size:2);
    int shorter=sx<sy?sx:sy, cells=(shorter+pitch/2)/pitch;
    int columns=(sx*cells+shorter/2)/shorter,rows=(sy*cells+shorter/2)/shorter;
    for (int i=0;i<=columns;i++) {
        int x=(i*sx+columns-1)/columns;
        if (x>=r.w) break;
        if (!dots) {
            for (int y=0;y<r.h && y<=sy;y+=3) mogo_pixel(c,r.x+x,r.y+y,0);
        } else for (int j=0;j<=rows;j++) {
            int y=(j*sy+rows-1)/rows;
            if (y>=r.h) break;
            for (int a=x;a<x+4 && a<r.w;a++)
                for (int b=y+((a+y)&1);b<y+4 && b<r.h;b+=2) mogo_pixel(c,r.x+a,r.y+b,0);
        }
    }
    if (!dots) for (int j=0;j<=rows;j++) {
        int y=(j*sy+rows-1)/rows;
        if (y>=r.h) break;
        for (int x=0;x<r.w;x+=3) mogo_pixel(c,r.x+x,r.y+y,0);
        if ((y==0 || y==sy) && sx<r.w) mogo_pixel(c,r.x+sx,r.y+y,0);
    }
}
