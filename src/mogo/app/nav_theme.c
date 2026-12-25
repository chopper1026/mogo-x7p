// SPDX-FileCopyrightText: 2026 mindreset
// SPDX-License-Identifier: Apache-2.0
/* E4P nav_tiles row decoder and style IDs adapted for X7P portrait GRAY4. */
#include "nav_theme.h"
#include "ui/mogo_nav.h"
#include "../../../assets/mogo/nav.inc"

enum { TILE_W=171, TILE_H=104, ROWS=8, TABLE=(4*ROWS+1)*2 };
_Static_assert(TILE_W*4==MOGO_WIDTH && TILE_H==MOGO_HEIGHT-UI_NAV_TOP,"E4P menu bounds");
_Static_assert(sizeof mogo_nav_tiles==31310,"E4P navigation tiles");
typedef struct { uint8_t theme,background; } style_t;
static const style_t styles[NAV_STYLES]={
    {0,0},{1,0},{2,1},{0,1},{1,1},{2,0},
    {0,2},{1,2},{2,2},{0,3},{1,3},{2,3},{0,4},{1,4},{2,4}
};
static style_t decode(unsigned style) { return styles[style<NAV_STYLES?style:0]; }
static unsigned encode(unsigned theme,unsigned bg) {
    for (unsigned i=0;i<NAV_STYLES;i++) if (styles[i].theme==theme && styles[i].background==bg) return i;
    return NAV_NONE;
}
unsigned nav_with_background(unsigned style,unsigned bg) { return encode(decode(style).theme,bg); }
unsigned nav_theme_of(unsigned style) { return decode(style).theme; }
unsigned nav_background_of(unsigned style) { return decode(style).background; }
unsigned nav_with_theme(unsigned style,unsigned theme) {
    unsigned encoded=encode(theme<3?theme:0,decode(style).background);
    return encoded<NAV_STYLES?encoded:0;
}
const char *nav_bg_name(unsigned bg,bool english) {
    static const char *const zh[]={"无背景","远山落日","猫的书房","星际漫游","旷野列车"};
    static const char *const en[]={"None","Sunset","Cat study","Space","Prairie train"};
    unsigned i=bg<5?bg:0;
    return english?en[i]:zh[i];
}
int nav_tab(int x,int y,int end_x,int end_y) {
    if ((unsigned)x>=MOGO_WIDTH || (unsigned)end_x>=MOGO_WIDTH || (unsigned)y>=MOGO_HEIGHT ||
        (unsigned)end_y>=MOGO_HEIGHT || y<UI_NAV_TOUCH_TOP || end_y<UI_NAV_TOUCH_TOP ||
        x/TILE_W!=end_x/TILE_W) return -1;
    return x/TILE_W;
}
static void tiles(mogo_canvas_t *c,mogo_rect_t r,unsigned row,int active) {
    const uint8_t *data=mogo_nav_tiles+TABLE;
    for (int tab=0;tab<4;tab++) {
        unsigned tile=4*(row+(active==tab))+tab;
        if (tile>=ROWS*4) return;
        const uint8_t *e=mogo_nav_tiles+2*tile;
        unsigned at=e[0]+256*e[1],end=e[2]+256*e[3];
        if (end>sizeof mogo_nav_tiles-TABLE) return;
        for (int y=0;y<TILE_H;y++) {
            int dy=y*r.h/TILE_H;
            bool visible=dy!=(y+1)*r.h/TILE_H;
            for (int x=0;x<TILE_W;) {
                if (at>=end) return;
                unsigned b=data[at++];
                int n=b&15;
                if (!n && at<end) n=data[at++];
                if (!n || x+n>TILE_W) return;
                if (visible && (b>>4)!=15) {
                    int start=tab*TILE_W+x;
                    int left=start*r.w/MOGO_WIDTH,right=(start+n)*r.w/MOGO_WIDTH;
                    for (int dx=left;dx<right;dx++) mogo_pixel(c,r.x+dx,r.y+dy,b>>4);
                }
                x+=n;
            }
        }
    }
}
static void paint(mogo_canvas_t *c,mogo_rect_t r,style_t s,int active,const uint8_t *art) {
    mogo_fill(c,r,15);
    if (art) {
        for (int y=0;y<r.h;y++) for (int x=0;x<r.w;x++) {
            unsigned pos=y*TILE_H/r.h*MOGO_WIDTH+x*MOGO_WIDTH/r.w;
            unsigned b=art[pos/2];
            mogo_pixel(c,r.x+x,r.y+y,(b>>(pos&1?0:4))&15);
        }
    } else if (s.background) tiles(c,r,3+s.background,-1);
    if (s.theme!=1) mogo_fill(c,(mogo_rect_t){r.x,r.y,r.w,UI_NAV_DIVIDER_H},9);
    if (s.theme) { tiles(c,r,s.theme==1?0:2,active); return; }
    const int side=(44*r.w+342)/684,mw=(56*r.w+342)/684,marker=UI_NAV_MARKER_BOTTOM-UI_NAV_MARKER_TOP;
    int y=r.y+((UI_NAV_MARKER_TOP-UI_NAV_TOP)*r.h+52)/104;
    if (r.w==MOGO_WIDTH) mogo_fill(c,(mogo_rect_t){r.x,y,r.w,marker},15);
    for (int i=0;i<4;i++) {
        int cx=r.x+(2*i+1)*r.w/8;
        if (i==active) mogo_fill(c,(mogo_rect_t){cx-mw/2,y,mw,marker},0);
        for (int dy=0;dy<side;dy++) for (int dx=0;dx<side;dx++) {
            unsigned pos=(i*44+dy*44/side)*44+dx*44/side;
            int factor=(mogo_tabs[pos/2]>>(pos&1?0:4))&15;
            if (factor==15) continue;
            int px=cx-side/2+dx,py=r.y+(r.h-side)/2+dy;
            int bg=mogo_gray(c,px,py);
            mogo_pixel(c,px,py,((bg*16*factor+7)/15)>>4);
        }
    }
}
void nav_paint(mogo_canvas_t *c,unsigned style,unsigned active) {
    nav_art(c,style,active,NULL);
}
void nav_art(mogo_canvas_t *c,unsigned style,unsigned active,const uint8_t *art) {
    if (active>=4) return;
    paint(c,(mogo_rect_t){0,UI_NAV_TOP,MOGO_WIDTH,TILE_H},decode(style),active,art);
}
void nav_builtin_preview(mogo_canvas_t *c,unsigned bg,int x,int y,int w) {
    if (bg && bg<=4) tiles(c,(mogo_rect_t){x,y,w,(w*TILE_H+342)/684},3+bg,-1);
}
void nav_live_preview(mogo_canvas_t *c,unsigned style,const uint8_t *art,int x,int y,int w,int active) {
    paint(c,(mogo_rect_t){x,y,w,(w*TILE_H+342)/684},decode(style),active,art);
}
