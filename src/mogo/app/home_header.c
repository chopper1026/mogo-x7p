// SPDX-FileCopyrightText: 2026 chopper1026
// SPDX-License-Identifier: GPL-3.0-only
/* E4P ui_nav and ui_reading_streak, adapted to the column-major X7P canvas. */
#include "home_header.h"
#include "chart_paint.h"
#include "display/streak_layout.h"
#include "../../../assets/mogo/status.inc"
#include <stdio.h>
#include <stdlib.h>

static const char *signature;
static const uint8_t *avatar;
static bool full_refresh,hour24=true;
void home_hour_format(bool enabled) { hour24=enabled; }
void home_identity(const char *value,const uint8_t *image,bool full) {
    signature=value;
    avatar=image;
    full_refresh=full;
}
bool home_full_refresh(void) { return full_refresh; }
bool home_avatar_custom(mogo_canvas_t *c,int x,int y,int size) {
    if (!avatar) return false;
    home_avatar_draw(c,x,y,size,avatar);
    return true;
}
void home_avatar_draw(mogo_canvas_t *c,int x,int y,int size,const uint8_t *pixels) {
    for (int v=0;v<size;v++) for (int u=0;u<size;u++) {
        int dx=2*u+1-size,dy=2*v+1-size;
        if (dx*dx+dy*dy>size*size) continue;
        int i=(v*82/size)*82+u*82/size;
        mogo_pixel(c,x+u,y+v,(pixels[i/2]>>(4*(i%2)))&15);
    }
}

static void center_text(mogo_canvas_t *c,int x,int cy,int px,const char *s,enum chart_align align,bool dark) {
    int top=px*2,bottom=0;
    const uint8_t *next=(const uint8_t *)s;
    for (size_t n=strlen(s);n;) {
        uint32_t cp;
        size_t k=book_txt_utf8_one(next,n,&cp);
        if (!k || k>n) break;
        dashboard_bounds(cp,px,&top,&bottom);
        next+=k; n-=k;
    }
    if (bottom) cy+=px*2/3-(top+bottom)/2;
    ui_text_fixed_vc(c,x,cy,px,s,align,dark);
}
static void mark(mogo_canvas_t *c,int cx,int cy,int size,const uint8_t *mask,int ink) {
    for (int i=0;i<size*size;i++) {
        int a=(mask[i/2]>>(i%2?0:4))&15;
        if (a==15) continue;
        int x=cx-size/2+i%size,y=cy-size/2+i/size;
        mogo_pixel(c,x,y,(mogo_gray(c,x,y)*a+ink*(15-a)+7)/15);
    }
}
void status_radio_icon(mogo_canvas_t *c,int x,int y,bool bluetooth) {
    mark(c,x,y,28,mogo_status_icons+(bluetooth?392:0),0);
}
void status_bar_draw(mogo_canvas_t *c,home_status_t status,bool dark) {
    int ink=dark?15:0;
    lock_face_t f=status.face;
    char clock[24]="--:--",percent[16]="--%";
    if (f.valid && hour24) snprintf(clock,sizeof clock,"%02d:%02d",f.hour,f.minute);
    else if (f.valid) snprintf(clock,sizeof clock,"%d:%02d %s",f.hour%12?f.hour%12:12,f.minute,f.hour<12?"AM":"PM");
    int level=f.charge.percent;
    if (level>=0 && level<=100) snprintf(percent,sizeof percent,"%d%%",level);
    center_text(c,36,40,28,clock,ALIGN_LEFT,dark);
    center_text(c,595,40,28,percent,ALIGN_RIGHT,dark);
    int cx=595-ui_text_fixed_width_px(28,percent)-24;
    if (status.wifi) {
        mark(c,cx,40,28,mogo_status_icons,ink);
        cx-=36;
    }
    if (status.bluetooth) {
        mark(c,cx,40,28,mogo_status_icons+392,ink);
        cx-=36;
    }
    if (signature && *signature) {
        char fitted[64];
        snprintf(fitted,sizeof fitted,"%s",signature);
        size_t n=strlen(fitted);
        int left=36+ui_text_fixed_width_px(28,clock)+12;
        int half=cx-342<342-left?cx-342:342-left;
        if (half>140) half=140; /* E4P limits centered signatures to 280 px. */
        while (n && ui_text_fixed_width_px(26,fitted)>2*half) {
            do { --n; } while (n && ((unsigned char)fitted[n]&0xc0)==0x80);
            fitted[n]=0;
        }
        if (n) center_text(c,342,40,26,fitted,ALIGN_CENTER,dark);
    }
    status_battery_draw(c,606,40,f.charge,ink,15-ink);
}

void status_battery_draw(mogo_canvas_t *c,int x,int cy,lock_charge_t charge,int ink,int paper) {
    painter_t p={.c=c};
    ui_draw_round_rect_raw(c,(mogo_rect_t){x,cy-11,40,22},6,ink*17);
    rounded(p,x+4,cy-4,5,8,2,ink);
    if (charge.percent>0 && charge.percent<=100) {
        int w=(31*charge.percent+50)/100;
        if (w) rounded(p,x+4,cy-7,w,14,w<8?w/2:4,ink);
    }
    if (charge.charging) {
        mark(c,x+21,cy,30,mogo_status_icons+784,paper);
        mark(c,x+21,cy,24,mogo_status_icons+1234,ink);
    }
}

static void stroke(int x,int y,int tx,int ty,int gray,mogo_canvas_t *f) {
    int dx=abs(tx-x),dy=-abs(ty-y),err=dx+dy;
    for (;;) {
        mogo_pixel(f,x,y,gray>>4);
        if (x==tx && y==ty) break;
        int twice=2*err;
        if (twice>=dy) { err+=dy; x+=x<tx?1:-1; }
        if (twice<=dx) { err+=dx; y+=y<ty?1:-1; }
    }
}
static void horizontal(int x,int y,int w,int gray,mogo_canvas_t *f) {
    mogo_fill(f,(mogo_rect_t){x,y,w,1},gray>>4);
}
static void vertical(int x,int y,int h,int gray,mogo_canvas_t *f) {
    mogo_fill(f,(mogo_rect_t){x,y,1,h},gray>>4);
}
static void line2(mogo_canvas_t *f,int ax,int ay,int bx,int by,uint8_t ink){
    stroke(ax,ay,bx,by,ink,f);stroke(ax+1,ay,bx+1,by,ink,f);
}
static void dashed_spine(mogo_canvas_t *f,mogo_rect_t r){
    const int dash=4,gap=3,weight=2;
    for(int x=r.x+2;x<r.x+r.w-2;x+=dash+gap){
        int n=r.x+r.w-2-x;if(n>dash)n=dash;
        mogo_fill(f,(mogo_rect_t){x,r.y,n,weight},9);
        mogo_fill(f,(mogo_rect_t){x,r.y+r.h-weight,n,weight},9);
    }
    for(int y=r.y+3;y<r.y+r.h;y+=dash+gap){
        int n=r.y+r.h-y;if(n>dash)n=dash;
        mogo_fill(f,(mogo_rect_t){r.x,y,weight,n},9);
        mogo_fill(f,(mogo_rect_t){r.x+r.w-weight,y,weight,n},9);
    }
    mogo_pixel(f,r.x+1,r.y+1,9);
    mogo_pixel(f,r.x+r.w-2,r.y+1,9);
}
static void lozenge(mogo_canvas_t *f,int cx,int cy,uint8_t ink){
    stroke(cx,cy-3,cx+3,cy,ink,f);
    stroke(cx+3,cy,cx,cy+3,ink,f);
    stroke(cx,cy+3,cx-3,cy,ink,f);
    stroke(cx-3,cy,cx,cy-3,ink,f);
}
static void spine(mogo_canvas_t *f,int x,int bottom,int w,int h,int index,unsigned milliseconds){
    mogo_rect_t r={x,bottom-h,w,h};
    if(milliseconds<READING_STREAK_GOAL_MS){dashed_spine(f,r);return;}
    bool today=index==6;
    uint8_t ink=today?0:144,edge=today?64:112,accent=today?255:240;
    rounded((painter_t){.c=f},x,r.y,w,h,3,ink>>4);
    mogo_fill(f,(mogo_rect_t){x,bottom-3,w,3},ink>>4);
    // 书背相接，装帧细节仅画在书脊内。/ Joined spine edges contain the binding details.
    vertical(x,r.y+3,h-3,edge,f);
    vertical(x+w-1,r.y+3,h-3,edge,f);
    horizontal(x+3,r.y+2,w-6,today?112:192,f);
    int cx=x+w/2,cy=r.y+h/2;
    horizontal(x+2,bottom-7,w-4,accent,f);
    horizontal(x+2,bottom-10,w-4,accent,f);
    if(today){
        // 白书签与勾标识今日达标。/ A white ribbon and check mark today as complete.
        mogo_fill(f,(mogo_rect_t){x+w-7,r.y+1,3,12},15);
        stroke(x+w-7,r.y+12,x+w-6,r.y+10,0,f);
        line2(f,cx-5,cy,cx-2,cy+3,255);
        line2(f,cx-2,cy+3,cx+4,cy-4,255);
    }else{
        horizontal(x+2,r.y+8,w-4,accent,f);
        horizontal(x+2,r.y+11,w-4,accent,f);
        if(index%3==0){
            lozenge(f,cx,cy,accent);
            mogo_pixel(f,cx,cy,accent>>4);
        }else if(index%3==1){
            vertical(cx-3,cy-6,13,accent,f);
            vertical(cx+3,cy-6,13,accent,f);
            horizontal(cx-1,cy-8,3,accent,f);
            horizontal(cx-1,cy+8,3,accent,f);
            mogo_pixel(f,cx,cy,accent>>4);
        }else{
            horizontal(cx-3,cy-6,7,accent,f);
            lozenge(f,cx,cy+1,accent);
            horizontal(cx-3,cy+8,7,accent,f);
        }
    }
}

static void fitted(mogo_canvas_t *c,int x,int cy,int px,const char *s) {
    while (px>14 && ui_text_fixed_width_px(px,s)>576-x) --px;
    center_text(c,x,cy,px,s,ALIGN_LEFT,false);
}
int home_streak_draw(mogo_canvas_t *c,const reading_streak_view_t *v,bool english) {
    char text[48];
    snprintf(text,sizeof text,"%u",v->days);
    int px=v->days>=100?62:v->days>=10?74:88;
    while (px>20 && ui_text_fixed_width_px(px,text)>144) --px;
    int end=36+ui_text_fixed_width_px(px,text);
    const char *unit=english?(v->days==1?"day":"days"):"天";
    int gap=ui_text_fixed_width_px(21,unit)+12;
    int first=end+(gap>44?gap:44),label_x=first+153;
    center_text(c,36,117,px,text,ALIGN_LEFT,false);
    center_text(c,end+6,135,21,unit,ALIGN_LEFT,false);
    fitted(c,label_x,104,25,english?"Streak":"连续阅读");
    if (!v->valid) fitted(c,label_x,136,20,english?"Set the clock":"请先校准时间");
    else if (v->milliseconds[6]>=READING_STREAK_GOAL_MS) {
        line2(c,label_x+1,137,label_x+5,141,0);
        line2(c,label_x+5,141,label_x+12,131,0);
        fitted(c,label_x+22,136,20,english?"Goal reached":"今日已达标");
    } else {
        snprintf(text,sizeof text,english?"Today %u / 30 min":"今日 %u / 30 分钟",
                 (unsigned)(v->milliseconds[6]/60000));
        fitted(c,label_x,136,20,text);
    }
    int x=first;
    for (int i=0;i<READING_STREAK_DAYS;i++) {
        mogo_rect_t r=streak_spine(x,i);
        spine(c,x,144,r.w,r.h,i,v->valid?v->milliseconds[i]:0);
        snprintf(text,sizeof text,"%u",v->dates[i]);
        const char *date=i==6?(english?"T":"今"):v->valid?text:"-";
        center_text(c,x+r.w/2,158,15,date,ALIGN_CENTER,false);
        x+=r.w;
    }
    horizontal(first-4,144,x-first+8,0,c);
    return first;
}
