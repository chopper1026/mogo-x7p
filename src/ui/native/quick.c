// SPDX-License-Identifier: GPL-3.0-only
#include "quick.h"
#include "app/settings_view.h"
#include "app/chart_paint.h"
#include "mogo_memory.h"
#include "../../../assets/mogo/quick.inc"
#include <stdio.h>
#include <stdlib.h>

static const mogo_rect_t toast={128,24,424,64};
bool quick_allowed(native_page_t page) {
    switch (page) {
    case N_HOME_VIEW: case N_SETTINGS: case N_SHELF_STYLE: case N_LIGHT:
    case N_WIFI: case N_WALLPAPER: return true;
    default: return false;
    }
}
bool quick_pull(point_t start,point_t end) {
    int dy=end.y-start.y;
    return (unsigned)start.y<32 && dy>=72 && dy>=2*abs(end.x-start.x);
}
bool quick_layout_valid(const quick_layout_t *l) {
    if (l->count>Q_NONE) return false;
    unsigned bits=0;
    for (int i=0;i<Q_NONE;i++) {
        if (l->order[i]>=Q_NONE) return false;
        bits|=1u<<l->order[i];
    }
    return bits==(1u<<Q_NONE)-1;
}
bool quick_edit(quick_layout_t *l,int i,int x) {
    if ((unsigned)i>=Q_NONE) return false;
    int to;
    if (x<PREF_QUICK_UP) {
        if (i<l->count) to=--l->count;
        else to=l->count++;
    } else {
        to=i+(x<PREF_QUICK_DOWN?-1:1);
        if ((unsigned)to>=Q_NONE || (i<l->count)!=(to<l->count)) return false;
    }
    uint8_t item=l->order[i];
    if (to>i) memmove(l->order+i,l->order+i+1,to-i);
    if (to<i) memmove(l->order+to+1,l->order+to,i-to);
    l->order[to]=item;
    return true;
}
static int buttons(const quick_status_t *m,uint8_t *list) {
    int n=0;
    for (int i=0;i<m->layout.count;i++) {
        int item=m->layout.order[i];
        if (item==Q_LIGHT && !m->frontlight) continue;
        if (list) list[n]=item;
        n++;
    }
    return n;
}
static point_t center(int i,int n) {
    int cols=i>=4?n-4:n<4?n:4;
    return (point_t){(2*(i%4)+1)*WIDTH/(2*cols),156+140*(i/4)};
}
static bool sliders(const quick_status_t *m) {
    return m->frontlight && (m->light || m->expanded);
}
int quick_height(const quick_status_t *m) {
    return 264+(buttons(m,NULL)>4?140:0)+(sliders(m)?(m->mode_available?216:116):0);
}
enum { TRACK_X=48, TRACK_W=588, TRACK_H=64 };
static int position(int x) {
    return x<=TRACK_X?0:x>=TRACK_X+TRACK_W?100:(x-TRACK_X)*100/TRACK_W;
}
int quick_level(quick_action_t item,int x) {
    if (item==Q_TEMPERATURE)
        return x<TRACK_X+TRACK_W/3?0:x<TRACK_X+2*TRACK_W/3?50:100;
    int v=position(x);
    return v?v:1;
}
quick_action_t quick_hit(const quick_status_t *m,point_t p) {
    uint8_t list[Q_NONE];
    int n=buttons(m,list);
    for (int i=0;i<n;i++) {
        point_t c=center(i,n);
        int x=p.x-c.x,y=p.y-c.y;
        if (x*x+y*y<=66*66) return list[i];
    }
    if (sliders(m) && p.x>=40 && p.x<644) {
        int y=p.y-(n>4?140:0);
        if (y>=228 && y<=333) return Q_BRIGHTNESS;
        if (y>=334 && y<=440 && m->mode_available) return Q_TEMPERATURE;
    }
    return Q_NONE;
}
static void symbol(painter_t p,int cx,int cy,int index,int bg) {
    const uint8_t *icon=mogo_quick_icons+index*44*44/2;
    for (int k=0;k<44*44;k++) {
        int v=icon[k/2]>>(k%2?0:4)&15;
        mogo_pixel(p.c,cx-22+k%44,cy-22+k/44,(v*bg+7)/15);
    }
}
static int inset(int y,int radius) {
    int x=0;
    while (x<radius && !ui_home_card_in_round_rect(x,y,2*radius,2*radius,radius)) x++;
    return x;
}
/* Both the GRAY4 overlay and the factory binary pipe use the same L8 scanline.
 * The pipe reads a tight portrait strip without touching the underlying page. */
static void capsule_row(uint8_t *line,int y,int index,int level) {
    int edge=inset(y,32);
    memset(line,255,TRACK_W);
    memset(line+edge,0,TRACK_W-2*edge);
    if (y<2 || y>=62) return;
    int inner=inset(y-2,30);
    int w=TRACK_W*level/100;
    int fill=w-4-inner-(w>=64?inner:0);
    if (fill>0) memset(line+2+inner,255,fill);
    memset(line+18+inner,255,60-2*inner);
    if (y<10 || y>=54) return;
    const uint8_t *icon=mogo_quick_icons+(index*44+y-10)*22;
    for (int x=0;x<22;x++) {
        line[26+2*x]=(icon[x]>>4)*17;
        line[27+2*x]=(icon[x]&15)*17;
    }
}
static void capsule(painter_t p,int cy,int index,int level) {
    uint8_t line[TRACK_W];
    for (int y=0;y<TRACK_H;y++) {
        capsule_row(line,y,index,level);
        for (int x=0;x<TRACK_W;x++) mogo_pixel(p.c,TRACK_X+x,cy-32+y,line[x]>>4);
    }
}
static unsigned isqrt32(unsigned v) {
    unsigned r=0,bit=1u<<30;
    while (bit>v) bit>>=2;
    while (bit) {
        if (v>=r+bit) { v-=r+bit; r=(r>>1)+bit; }
        else r>>=1;
        bit>>=2;
    }
    return r;
}
/* Distance in 1/16 px units from point (px,py) to segment (ax,ay)-(bx,by). */
static int seg_dist16(int px,int py,int ax,int ay,int bx,int by) {
    int dx=bx-ax,dy=by-ay,len2=dx*dx+dy*dy;
    int t=len2?((px-ax)*dx+(py-ay)*dy)*256/len2:0;
    if (t<0) t=0;
    if (t>256) t=256;
    int rx=px-(ax+dx*t/256),ry=py-(ay+dy*t/256);
    return (int)isqrt32((unsigned)(rx*rx+ry*ry));
}
static int coverage16(int dist,int hw) {
    if (dist<=hw-8) return 15;
    if (dist>=hw+8) return 0;
    return (hw+8-dist)*15/16;
}
static void tone_icon(mogo_canvas_t *c,int cx,int cy,int mode,int fg,int bg) {
    /* 1/16 px fixed-point geometry for 22 px crisp GRAY4 tone icons:
     * 0 = snowflake (cool), 1 = half-filled circle (mixed), 2 = 8-ray sun (warm). */
    static const int16_t axes[3][2]={{0,160},{139,80},{-139,80}};
    static const int16_t barbs[12][4]={
        /* Each spoke gets two symmetric V-barbs at 60% radius in 1/16 px units. */
        {0,96,-42,134},{0,96,42,134},{0,-96,-42,-134},{0,-96,42,-134},
        {83,48,95,103},{83,48,136,31},{-83,-48,-95,-103},{-83,-48,-136,-31},
        {-83,48,-95,103},{-83,48,-136,31},{83,-48,95,-103},{83,-48,136,-31}
    };
    static const int16_t rays[8][2]={
        {16,0},{11,11},{0,16},{-11,11},{-16,0},{-11,-11},{0,-16},{11,-11}
    };
    for (int y=-12;y<=12;y++) for (int x=-12;x<=12;x++) {
        int px=x*16,py=y*16,alpha=0;
        if (mode==0) {
            int best=1000;
            for (int k=0;k<3;k++) {
                int ax=axes[k][0],ay=axes[k][1];
                int d=seg_dist16(px,py,-ax,-ay,ax,ay);
                if (d<best) best=d;
            }
            for (int k=0;k<12;k++) {
                int d=seg_dist16(px,py,barbs[k][0],barbs[k][1],barbs[k][2],barbs[k][3]);
                if (d<best) best=d;
            }
            alpha=coverage16(best,15);
        } else if (mode==1) {
            int r=(int)isqrt32((unsigned)(px*px+py*py));
            int ring=abs(r-148);
            alpha=coverage16(ring,16);
            if (px>=-8) {
                int fill=coverage16(r,148);
                int edge=px>=8?15:(px+8)*15/16;
                int half=fill*edge/15;
                if (half>alpha) alpha=half;
            }
        } else {
            int r=(int)isqrt32((unsigned)(px*px+py*py));
            alpha=coverage16(abs(r-72),15);
            int best=1000;
            for (int k=0;k<8;k++) {
                int ux=rays[k][0],uy=rays[k][1];
                int d=seg_dist16(px,py,ux*118/16,uy*118/16,ux*166/16,uy*166/16);
                if (d<best) best=d;
            }
            int ray=coverage16(best,15);
            if (ray>alpha) alpha=ray;
        }
        if (alpha>0) mogo_pixel(c,cx+x,cy+y,(bg*(15-alpha)+fg*alpha+7)/15);
    }
}
static void temperature_bar(painter_t p,int cy,uint8_t level,bool english) {
    int top=cy-TRACK_H/2;
    int active=level<25?0:level<75?1:2;
    const char *labels[3]={
        english?"Cool":"冷光",
        english?"Mixed":"混合",
        english?"Warm":"暖光"
    };
    /* Native settings-style segmented gray track (GRAY4 12) with 1 px border (9). */
    rounded(p,TRACK_X,top,TRACK_W,TRACK_H,TRACK_H/2,9);
    rounded(p,TRACK_X+1,top+1,TRACK_W-2,TRACK_H-2,TRACK_H/2-1,12);
    enum { PAD=5, INNER_W=TRACK_W-2*PAD, INNER_H=TRACK_H-2*PAD, ICON_W=22, ICON_GAP=10 };
    int sx=TRACK_X+PAD+active*INNER_W/3;
    int sw=TRACK_X+PAD+(active+1)*INNER_W/3-sx;
    /* Floating selected white capsule with 2 px black outline. */
    rounded(p,sx,top+PAD,sw,INNER_H,INNER_H/2,0);
    rounded(p,sx+2,top+PAD+2,sw-4,INNER_H-4,INNER_H/2-2,15);
    int px=ui_px(22);
    if (px>28) px=28;
    for (int i=0;i<3;i++) px=ui_fit_px(px,INNER_W/3-ICON_W-ICON_GAP-24,INNER_H-14,labels[i]);
    for (int i=0;i<3;i++) {
        int seg_l=TRACK_X+PAD+i*INNER_W/3;
        int seg_w=TRACK_X+PAD+(i+1)*INNER_W/3-seg_l;
        bool sel=i==active;
        int fg=sel?0:2,bg=sel?15:12;
        int tw=ui_fixed_run(NULL,0,0,px,labels[i],fg,bg,false);
        int start=seg_l+(seg_w-(ICON_W+ICON_GAP+tw))/2;
        tone_icon(p.c,start+ICON_W/2,cy,i,fg,bg);
        ui_fixed_run(p.c,start+ICON_W+ICON_GAP,cy,px,labels[i],fg,bg,false);
    }
}
static int slider_center(const quick_status_t *m,quick_action_t item) {
    return (item==Q_BRIGHTNESS?284:384)+(buttons(m,NULL)>4?140:0);
}
bool quick_preview_slider(const quick_status_t *m,quick_action_t item,int x) {
    if (!sliders(m) || m->shown_height!=quick_height(m) || item!=Q_BRIGHTNESS) return false;
    mogo_rect_t r={TRACK_X,slider_center(m,item)-32,TRACK_W,TRACK_H};
    uint8_t *pixels=native_slider_buffer(r);
    if (!pixels) return false;
    int level=quick_level(item,x);
    for (int y=0;y<r.h;y++)
        capsule_row(pixels+y*r.w,y,7,level);
    return native_slider_send(r);
}
static void rotation_icon(mogo_canvas_t *fb, int cx, int cy, bool unlocked) {
    cx -= 2;
    for (int y = -23; y <= 23; ++y) for (int x = -23; x <= 23; ++x) {
        const int radius2 = x * x + y * y;
        if (radius2 >= 19 * 19 && radius2 <= 23 * 23 &&
            !(x > 0 && y >= 0 && y < x * 2))
            mogo_pixel(fb,cx+x,cy+y,0);
    }
    for (int y = 0; y <= 12; ++y) {
        const int half = (12 - y) * 8 / 12;
        ui_fill_rect_fast((mogo_rect_t){cx + 22 - half, cy - 5 + y, 2 * half + 1, 1}, 0, fb);
    }
    ui_fill_round_rect_raw(fb, (mogo_rect_t){cx - 8, cy - 1, 17, 14}, 2, 0);
    for (int y = -7; y <= 0; ++y) for (int x = -7; x <= 7; ++x) {
        const int radius2 = x * x + y * y;
        if (radius2 >= 4 * 4 && radius2 <= 7 * 7)
            mogo_pixel(fb,cx+x,cy-7+y,0);
    }
    ui_fill_rect_fast((mogo_rect_t){cx - 7, cy - 7, 4, 7}, 0, fb);
    if (!unlocked) ui_fill_rect_fast((mogo_rect_t){cx + 4, cy - 7, 4, 7}, 0, fb);
}

void quick_draw(mogo_canvas_t *c,const quick_status_t *m) {
    painter_t p={c,glyph};
    int h=quick_height(m);
    rounded(p,0,0,WIDTH,h,56,0);
    box(p,0,0,WIDTH,56,0);
    rounded(p,2,2,WIDTH-4,h-4,54,15);
    box(p,2,2,WIDTH-4,54,15);
    home_status_draw(c,m->status);
    uint8_t list[Q_NONE];
    int n=buttons(m,list);
    for (int i=0;i<n;i++) {
        point_t q=center(i,n);
        int item=list[i];
        bool badge=(item==Q_WIFI && m->wifi) || (item==Q_BLUETOOTH && m->status.bluetooth);
        int bg=badge || (item==Q_LIGHT && m->light)?9:15;
        rounded(p,q.x-54,q.y-54,108,108,54,0);
        rounded(p,q.x-52,q.y-52,104,104,52,bg);
        if (item==Q_ROTATION) rotation_icon(c,q.x,q.y,false);
        else symbol(p,q.x,q.y,item,bg);
        if (badge) {
            rounded(p,q.x+25,q.y-35,11,11,5,0);
            rounded(p,q.x+26,q.y-34,9,9,4,15);
        }
    }
    if (sliders(m)) {
        int cy=slider_center(m,Q_BRIGHTNESS);
        capsule(p,cy,7,m->brightness);
        if (m->mode_available) temperature_bar(p,cy+100,m->temperature,m->english);
    }
    if (m->notice) label(p,WIDTH/2,80,WIDTH-40,m->notice,0);
    rounded(p,WIDTH/2-26,h-24,52,6,3,0);
}
static bool overlay(mogo_canvas_t *c,quick_status_t *menu,const char *message,quick_action_t item) {
    if (!c || !c->bits || c->rotation || c->dirty.w || (!menu && !message)) return false;
    int height=menu?quick_height(menu):0;
    // Include the previous extent when collapsing, so the panel receives the clean base below it.
    int rows=menu && menu->shown_height>height?menu->shown_height:height;
    mogo_rect_t r=menu?(mogo_rect_t){0,0,WIDTH,rows}:toast;
    bool slider=item==Q_BRIGHTNESS || item==Q_TEMPERATURE;
    int cy=0;
    if (slider) {
        if (!menu || !sliders(menu) || height!=menu->shown_height ||
            (item==Q_TEMPERATURE && !menu->mode_available)) return false;
        cy=slider_center(menu,item);
        r=(mogo_rect_t){40,cy-40,604,80};
    }
    uint8_t *saved=mogo_alloc(r.w*r.h/2);
    if (!saved) return false;
    for (int x=0;x<r.w;x++)
        memcpy(saved+x*r.h/2,c->bits+((r.x+x)*HEIGHT+r.y)/2,r.h/2);
    painter_t p={c,glyph};
    if (slider) {
        box(p,r.x,r.y,r.w,r.h,15);
        if (item==Q_BRIGHTNESS) capsule(p,cy,7,menu->brightness);
        else temperature_bar(p,cy,menu->temperature,menu->english);
    } else if (menu) quick_draw(c,menu);
    else {
        rounded(p,r.x,r.y,r.w,r.h,20,0);
        rounded(p,r.x+2,r.y+2,r.w-4,r.h-4,18,15);
        label(p,r.x+r.w/2,r.y+r.h/2,r.w-24,message,0);
    }
    c->dirty=r;
    bool ok=native_present_partial(c);
    for (int x=0;x<r.w;x++)
        memcpy(c->bits+((r.x+x)*HEIGHT+r.y)/2,saved+x*r.h/2,r.h/2);
    if (ok && menu) menu->shown_height=height;
    mogo_free(saved);
    return ok;
}
bool quick_show(mogo_canvas_t *c,quick_status_t *menu,const char *message) {
    return overlay(c,menu,message,Q_NONE);
}
bool quick_update_slider(mogo_canvas_t *c,quick_status_t *menu,quick_action_t item) {
    return overlay(c,menu,NULL,item);
}
bool quick_hide(mogo_canvas_t *c,int shown_height) {
    if (!c->dirty.w) c->dirty=shown_height?(mogo_rect_t){0,0,WIDTH,shown_height}:toast;
    return native_present_partial(c);
}
