// SPDX-License-Identifier: GPL-3.0-only
#include "display/gray_columns.h"
#include "app/reader_paint.h"
#include <assert.h>
#include <stdio.h>

static uint8_t bits[MOGO_PIXELS/2],window[MOGO_PIXELS/2],ref[MOGO_PIXELS],fast[MOGO_PIXELS];
static uint8_t a[EPD_GRAY_COVERAGE_BYTES],b[EPD_GRAY_COVERAGE_BYTES];
static epd_gray_dirty_t da,db,ca,cb;
static unsigned rng=39;
static unsigned next(void) { rng=rng*1664525u+1013904223u; return rng>>8; }

static void check_merge(void) {
    for (unsigned test=0;test<12;test++) {
        for (unsigned i=0;i<sizeof bits;i++) bits[i]=test==0?255:next();
        for (unsigned i=0;i<MOGO_PIXELS;i++) {
            unsigned x=MOGO_WIDTH-1-i/MOGO_HEIGHT,y=i%MOGO_HEIGHT;
            unsigned v=(bits[(x*MOGO_HEIGHT+y)/2]>>((y&1)*4))&15;
            ref[i]=test==0?255:test==1?next():test==2?v*17:
                   test==3?(v<<4)|(next()&15):i%1021?0xa0|v:next();
        }
        memset(&da,0,sizeof da);
        memset(&ca,0,sizeof ca);
        memset(a,0,sizeof a);
        epd_gray_mark(&da,1024);
        db=da; cb=ca;
        memcpy(fast,ref,sizeof ref);
        memcpy(b,a,sizeof a);
        mogo_canvas_t c={bits,0,{0,0,MOGO_WIDTH,MOGO_HEIGHT},false};
        if (test>=6) {
            const mogo_rect_t areas[]={{36,164,612,922},{0,1,2,1},{682,1215,2,1},
                {0,63,684,66},{12,1,212,1215},{40,124,102,116}};
            c.dirty=areas[test-6];
        }
        mogo_rect_t rect;
        assert(mogo_pack_gray4(&c,window,sizeof window,&rect));
        int delta=0;
        for (int x=rect.x;x<rect.x+rect.w;x++) {
            unsigned base=(MOGO_WIDTH-1-x)*MOGO_HEIGHT;
            epd_gray_cover_span(a,&ca,base+rect.y,rect.h);
            for (int y=rect.y;y<rect.y+rect.h;y++) {
                unsigned gray=(window[((y-rect.y)*rect.w+x-rect.x)/2]>>((x&1)*4))&15;
                delta+=epd_gray_store(ref,&da,base+y,gray);
            }
        }
        epd_gray_area_t area={rect.x,rect.y,rect.x+rect.w-1,rect.y+rect.h-1};
        assert(gray_columns_merge(bits,fast,&db,b,&cb,area)==delta);
        assert(!memcmp(ref,fast,sizeof ref) && !memcmp(a,b,sizeof a));
        assert(!memcmp(&da,&db,sizeof da) && !memcmp(&ca,&cb,sizeof ca));
    }
}

static void check_fill(void) {
    memset(bits,0x32,sizeof bits);
    memcpy(window,bits,sizeof bits);
    for (unsigned i=0;i<1500;i++) {
        unsigned rot=i%5==0?next()%4:0;
        mogo_canvas_t c={bits,rot,{0,0,MOGO_WIDTH,MOGO_HEIGHT},false},d=c;
        if (i%3==0) c.dirty=d.dirty=(mogo_rect_t){0};
        d.bits=window;
        int x=(int)(next()%790)-60,y=(int)(next()%1340)-80;
        int w=1+next()%171,h=1+next()%127,r=i%2?next()%90:0;
        int ink=next()%16;
        rounded((painter_t){.c=&c},x,y,w,h,r,ink);
        for (int u=0;u<w;u++) for (int v=0;v<h;v++)
            if (ui_home_card_in_round_rect(u,v,w,h,r)) mogo_pixel(&d,x+u,y+v,ink);
        assert(!memcmp(bits,window,sizeof bits) && !memcmp(&c.dirty,&d.dirty,sizeof c.dirty));
        c.dirty=d.dirty=(mogo_rect_t){0};
        mogo_invert(&c,(mogo_rect_t){x,y,w,h});
        for (int u=x;u<x+w;u++) for (int v=y;v<y+h;v++)
            mogo_pixel(&d,u,v,15-mogo_gray(&d,u,v));
        assert(!memcmp(bits,window,sizeof bits) && !memcmp(&c.dirty,&d.dirty,sizeof c.dirty));
    }
}
int main(void) {
    check_merge();
    check_fill();
    puts("PASS packed column merge vs SDK GRAY4, dirty/coverage/delta, 1500 clipped, rotated and rounded fills + inversions");
}
