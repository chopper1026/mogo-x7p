// SPDX-License-Identifier: Apache-2.0
/* E4P ui_lock_clock and ui_lock_charge layout, using X7pro GRAY4 drawing.
 * Digit masks are Chakra Petch Bold under SIL OFL 1.1, assets/mogo/clock-font. */
#include "lock_clock.h"
#include "dashboard.h"
#include "mogo_memory.h"
#include "../../../assets/mogo/clock_digits.h"
#include "../../../assets/mogo/charge.inc"
#include <stdio.h>

lock_charge_t lock_charge_sample(bool valid,int percent,bool usb,bool charging) {
    if (!valid || percent<0 || percent>100) return (lock_charge_t){.percent=-1};
    return (lock_charge_t){percent,usb && charging,usb && !charging && percent==100};
}
static void mask_draw(mogo_canvas_t *c,unsigned index,int x,int top) {
    const clock_digit_t *g=clock_digits+index;
    unsigned pixel=0;
    for (unsigned i=0;i<g->length;i++) {
        unsigned run=clock_digit_runs[g->offset+i];
        for (unsigned n=1+(run>>4);n;n--,pixel++)
            mogo_pixel(c,x+(int)(pixel%g->width),top+(int)(pixel/g->width),run&15);
    }
}
static int line(mogo_canvas_t *c,int x,int cy,const char *s,int px,int gap,int ink) {
    int width=0;
    for (size_t n=strlen(s);n;) {
        uint32_t cp;
        size_t k=book_txt_utf8_one((const unsigned char *)s,n,&cp);
        if (!k || k>n) break;
        if (width) width+=gap;
        width+=dashboard_glyph(c,x+width,cy-px*2/3,cp,px,ink,15-ink);
        s+=k; n-=k;
    }
    return width;
}
static void centered(mogo_canvas_t *c,int cx,int cy,int max,const char *s,int px,int gap,int ink) {
    int w;
    do {
        w=line(NULL,0,0,s,px,gap,ink);
        if (w<=max) break;
    } while (--px>10);
    line(c,cx-w/2,cy,s,px,gap,ink);
}
void lock_charge_draw(mogo_canvas_t *c,int x,int y,lock_charge_t q,bool english) {
    if (!lock_badge(q)) return;
    painter_t p={.c=c};
    rounded(p,x,y,128,52,25,15);
    rounded(p,x+2,y+2,124,48,23,0);
    if (!q.full) rounded(p,x+4,y+4,120,44,21,15);
    const unsigned char *icon=mogo_charge_icons+(q.full?512:0);
    for (int i=0;i<1024;i++) {
        unsigned v=icon[i/2]>>(i%2?0:4)&15;
        mogo_pixel(c,x+12+i%32,y+10+i/32,q.full?15-v:v);
    }
    char count[16];
    snprintf(count,sizeof count,"%d%%",q.percent);
    const char *s=q.full?(english?"Full":"已满"):q.percent>=100?(english?"Charging":"充电中"):count;
    centered(c,x+79,y+26,72,s,q.percent==100?30:38,0,q.full?15:0);
}
static void gauge(mogo_canvas_t *c,int center,int cy,lock_charge_t q,bool english) {
    if (lock_badge(q)) { lock_charge_draw(c,center-64,cy-26,q,english); return; }
    painter_t p={.c=c};
    rounded(p,center-20,cy-11,40,22,6,0);
    rounded(p,center-18,cy-9,36,18,4,15);
    rounded(p,center+21,cy-4,3,8,1,0);
    if (q.percent>=0 && q.percent<=100) {
        int w=(31*q.percent+50)/100;
        if (w) rounded(p,center-16,cy-7,w,14,w<8?w/2:4,0);
    } else box(p,center-6,cy-1,12,2,0);
}
void lock_clock_draw(mogo_canvas_t *c,lock_face_t face,bool wide,bool english) {
    if (!c || !c->bits || c->rotation) return;
    static const char *const days[2][7]={
        {"星期日","星期一","星期二","星期三","星期四","星期五","星期六"},
        {"Sunday","Monday","Tuesday","Wednesday","Thursday","Friday","Saturday"}
    };
    bool valid=face.valid && (unsigned)face.hour<24 && (unsigned)face.minute<60 &&
        face.month>=1 && face.month<=12 && face.day>=1 && face.day<=31 && (unsigned)face.weekday<7;
    char date[48];
    if (valid) snprintf(date,sizeof date,english?"%02d / %02d":"%02d 月 %02d 日",face.month,face.day);
    else strcpy(date,english?"Set the time first":"请先校准时间");
    const char *weekday=valid?days[english][face.weekday]:"";
    const int digits[]={face.hour/10,face.hour%10,face.minute/10,face.minute%10};
    painter_t p={.c=c};
    if (wide) {
        box(p,128,128,400,960,15);
        c->rotation=1;
        const int centers[]={253,457,759,963};
        for (int i=0;i<4;i++) {
            if (!valid) { box(p,centers[i]-63,282,126,28,0); continue; }
            unsigned index=CLOCK_LANDSCAPE_BASE+digits[i];
            const clock_digit_t *g=clock_digits+index;
            mask_draw(c,index,centers[i]-g->width/2,296-g->height/2);
        }
        const clock_digit_t *colon=clock_digits+CLOCK_COLON;
        mask_draw(c,CLOCK_COLON,608-colon->width/2,296-colon->height/2);
        int dw=line(NULL,0,0,date,32,2,0);
        int ww=valid?40+line(NULL,0,0,weekday,32,3,0):0;
        int power=lock_badge(face.charge)?128:44;
        int x=(1216-dw-ww-40-power)/2;
        line(c,x,493,date,32,2,0);
        if (valid) line(c,x+dw+40,493,weekday,32,3,0);
        gauge(c,x+dw+ww+40+power/2,493,face.charge,english);
        c->rotation=0;
        return;
    }
    box(p,160,288,384,672,15);
    for (int i=0;i<4;i++) {
        if (!valid) { box(p,222+(i%2)*151,392+(i/2)*208,88,20,0); continue; }
        const clock_digit_t *g=clock_digits+digits[i];
        int left=(684-2*CLOCK_DIGIT_CELL-CLOCK_DIGIT_TRACKING)/2;
        int x=left+i%2*(CLOCK_DIGIT_CELL+CLOCK_DIGIT_TRACKING)+(CLOCK_DIGIT_CELL-g->width)/2;
        mask_draw(c,digits[i],x,480+i/2*208+g->top);
    }
    centered(c,342,788,360,date,valid?30:26,valid?3:2,0);
    if (valid) centered(c,342,846,360,weekday,26,4,0);
    gauge(c,342,914,face.charge,english);
}
bool lock_face_preview(mogo_canvas_t *c,mogo_rect_t area,lock_face_t face,bool variant,bool english,lock_draw_fn draw) {
    if (!draw || !c || !c->bits || area.x<0 || area.y<0 || area.w<=0 || area.h<=0 ||
        area.x>MOGO_WIDTH-area.w || area.y>MOGO_HEIGHT-area.h) return false;
    uint8_t *bits=mogo_alloc(MOGO_PIXELS/2);
    if (!bits) return false;
    mogo_canvas_t temp;
    mogo_canvas_init(&temp,bits,MOGO_PIXELS/2);
    draw(&temp,face,variant,english);
    for (int x=0;x<area.w;x++) for (int y=0;y<area.h;y++)
        mogo_pixel(c,area.x+x,area.y+y,mogo_gray(&temp,x*MOGO_WIDTH/area.w,y*MOGO_HEIGHT/area.h));
    mogo_free(bits);
    return true;
}
