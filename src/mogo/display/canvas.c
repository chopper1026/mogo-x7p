#include "canvas.h"
#include <string.h>

bool mogo_canvas_init(mogo_canvas_t *c, uint8_t *p, size_t capacity) {
    if (!c || !p || capacity < MOGO_PIXELS/2) return false;
    *c=(mogo_canvas_t){.bits=p,.dirty={0,0,MOGO_WIDTH,MOGO_HEIGHT}};
    memset(p,255,MOGO_PIXELS/2);
    return true;
}

bool mogo_touch_map(unsigned rotation, int *x, int *y) {
    if (!x || !y || (unsigned)*x>=MOGO_WIDTH || (unsigned)*y>=MOGO_HEIGHT || rotation>3)
        return false;
    int a=*x, b=*y;
    switch (rotation) {
        case 1: *x=b; *y=MOGO_WIDTH-1-a; break;
        case 2: *x=MOGO_WIDTH-1-a; *y=MOGO_HEIGHT-1-b; break;
        case 3: *x=MOGO_HEIGHT-1-b; *y=a; break;
    }
    return true;
}

static void damage(mogo_canvas_t *c, int x,int y,int w,int h) {
    mogo_rect_t *d=&c->dirty;
    if (!d->w) { *d=(mogo_rect_t){x,y,w,h}; return; }
    int right=d->x+d->w, bottom=d->y+d->h;
    if (x<d->x) d->x=x;
    if (y<d->y) d->y=y;
    d->w=(x+w>right?x+w:right)-d->x;
    d->h=(y+h>bottom?y+h:bottom)-d->y;
}

uint8_t mogo_gray(const mogo_canvas_t *c,int x,int y) {
    if (!c || !c->bits || c->rotation>3) return 15;
    int a=x,b=y;
    if (c->rotation&1) { a=y; b=x; }
    if ((unsigned)a>=MOGO_WIDTH || (unsigned)b>=MOGO_HEIGHT) return 15;
    if (c->rotation==1 || c->rotation==2) a=MOGO_WIDTH-1-a;
    if (c->rotation>=2) b=MOGO_HEIGHT-1-b;
    /* Match the existing column-major 4-bit assets, even y in the low nibble. */
    return (c->bits[(a*MOGO_HEIGHT+b)>>1]>>((b&1)*4))&15;
}

void mogo_pixel(mogo_canvas_t *c, int x, int y, uint8_t gray) {
    if (!c || !c->bits || c->rotation>3) return;
    int a=x,b=y;
    if (c->rotation&1) { a=y; b=x; }
    if ((unsigned)a>=MOGO_WIDTH || (unsigned)b>=MOGO_HEIGHT) return;
    if (c->rotation==1 || c->rotation==2) a=MOGO_WIDTH-1-a;
    if (c->rotation>=2) b=MOGO_HEIGHT-1-b;
    /* Match the existing column-major 4-bit assets, even y in the low nibble. */
    uint8_t *p=c->bits+((a*MOGO_HEIGHT+b)>>1);
    unsigned shift=(b&1)*4;
    uint8_t v=(*p & ~(15u<<shift)) | ((gray&15u)<<shift);
    if (*p!=v || c->track_writes) { *p=v; damage(c,a,b,1,1); }
}

/* Invert packed column pairs in place, preserving the partner of an odd
 * boundary pixel. A selection can cover nearly the entire page. */
void mogo_invert(mogo_canvas_t *c,mogo_rect_t r) {
    if (!c || !c->bits || c->rotation>3 || r.w<=0 || r.h<=0) return;
    int w=c->rotation&1 ? MOGO_HEIGHT:MOGO_WIDTH;
    int h=c->rotation&1 ? MOGO_WIDTH:MOGO_HEIGHT;
    int64_t right=(int64_t)r.x+r.w,bottom=(int64_t)r.y+r.h;
    int x0=r.x<0?0:r.x,y0=r.y<0?0:r.y;
    int x1=right>w?w:(int)right,y1=bottom>h?h:(int)bottom;
    if (x0>=x1 || y0>=y1) return;
    if (c->rotation) {
        for (int x=x0;x<x1;x++) for (int y=y0;y<y1;y++)
            mogo_pixel(c,x,y,15-mogo_gray(c,x,y));
        return;
    }
    for (int x=x0;x<x1;x++) {
        uint8_t *p=c->bits+x*(MOGO_HEIGHT/2);
        if (y0&1) p[y0/2]^=0xf0;
        for (int i=(y0+1)/2;i<y1/2;i++) p[i]^=0xff;
        if (y1&1) p[y1/2]^=0x0f;
    }
    damage(c,x0,y0,x1-x0,y1-y0);
}

void mogo_fill(mogo_canvas_t *c, mogo_rect_t r, uint8_t gray) {
    if (!c || !c->bits || r.w<=0 || r.h<=0) return;
    int w=c->rotation&1 ? MOGO_HEIGHT:MOGO_WIDTH;
    int h=c->rotation&1 ? MOGO_WIDTH:MOGO_HEIGHT;
    if (r.x==0 && r.y==0 && r.w==w && r.h==h) {
        memset(c->bits,(gray&15u)*17,MOGO_PIXELS/2);
        damage(c,0,0,MOGO_WIDTH,MOGO_HEIGHT);
        return;
    }
    int64_t end_x=(int64_t)r.x+r.w,end_y=(int64_t)r.y+r.h;
    int x0=r.x<0?0:r.x,y0=r.y<0?0:r.y;
    int x1=end_x>w?w:(int)end_x,y1=end_y>h?h:(int)end_y;
    if (x0>=x1 || y0>=y1) return;
    /* The full-page painter already dirtied these pixels. Keep exact damage
     * detection for edits outside the acknowledged redraw rectangle. */
    mogo_rect_t d=c->dirty;
    if (!c->rotation && d.w && x0>=d.x && y0>=d.y && x1<=d.x+d.w && y1<=d.y+d.h) {
        unsigned v=gray&15u;
        for (int x=x0;x<x1;x++) {
            uint8_t *p=c->bits+x*(MOGO_HEIGHT/2);
            if (y0&1) p[y0/2]=(p[y0/2]&15u)|(v<<4);
            int first=(y0+1)/2;
            if (y1/2>first) memset(p+first,v*17u,y1/2-first);
            if (y1&1) p[y1/2]=(p[y1/2]&240u)|v;
        }
        return;
    }
    for (int x=x0;x<x1;x++)
        for (int y=y0;y<y1;y++) mogo_pixel(c,x,y,gray);
}

bool mogo_present(mogo_canvas_t *c, uint8_t *l8, size_t stride, size_t cap, mogo_rect_t *area) {
    if (!c || !c->bits || !l8 || !area || stride<MOGO_WIDTH || cap/stride<MOGO_HEIGHT ||
        !c->dirty.w) return false;
    *area=c->dirty;
    int left=MOGO_WIDTH,top=MOGO_HEIGHT,right=-1,bottom=-1;
    for (int y=area->y;y<area->y+area->h;y++) {
        uint8_t *line=l8+y*stride;
        for (int x=area->x;x<area->x+area->w;x++) {
            unsigned v=c->bits[(x*MOGO_HEIGHT+y)>>1];
            uint8_t gray=((v>>((y&1)*4))&15u)*17;
            if (line[x]==gray) continue;
            line[x]=gray;
            if (x<left) left=x;
            if (x>right) right=x;
            if (y<top) top=y;
            bottom=y;
        }
    }
    c->dirty=(mogo_rect_t){0};
    if (right<left) return false;
    *area=(mogo_rect_t){left,top,right-left+1,bottom-top+1};
    return true;
}

bool mogo_pack_gray4(const mogo_canvas_t *c,uint8_t *dst,size_t capacity,mogo_rect_t *area) {
    if (!c || !c->bits || !dst || !area) return false;
    mogo_rect_t r=c->dirty;
    if ((unsigned)r.x>=MOGO_WIDTH || (unsigned)r.y>=MOGO_HEIGHT ||
        r.w<=0 || r.w>MOGO_WIDTH-r.x || r.h<=0 || r.h>MOGO_HEIGHT-r.y) return false;
    /* Keep whole pairs even when just the right pixel changed. */
    r.w=(r.w+(r.x&1)+1)&~1;
    r.x&=~1;
    if (capacity<(size_t)r.w*r.h/2) return false;
    /* Keep a small band of source columns hot. Two source bytes supply
     * both rows of a 2x2 tile, including all 16 gray levels. */
    const int pitch=MOGO_HEIGHT/2, stride=r.w/2, end=r.y+r.h;
    for (int left=0;left<r.w;left+=64) {
        int width=r.w-left<64?r.w-left:64;
        for (int y=r.y;y<end;) {
            const uint8_t *p=c->bits+(r.x+left)*pitch+y/2;
            uint8_t *row=dst+(y-r.y)*stride+left/2;
            if (!(y&1) && y+1<end) {
                for (int x=0;x<width;x+=2) {
                    unsigned a=p[x*pitch],b=p[(x+1)*pitch];
                    row[x/2]=(a&15u)|(b<<4);
                    row[stride+x/2]=(a>>4)|(b&240u);
                }
                y+=2;
            } else {
                unsigned shift=(y&1)*4;
                for (int x=0;x<width;x+=2)
                    row[x/2]=((p[x*pitch]>>shift)&15u)|((p[(x+1)*pitch]>>shift)<<4);
                ++y;
            }
        }
    }
    *area=r;
    return true;
}

void mogo_changed_area(mogo_canvas_t *c,const uint8_t *previous) {
    if (!previous || !c || !c->bits) return;
    // The source is column-major. Bound the display update by comparing
    // byte pairs, including the untouched partner of each changed nibble.
    int x0=MOGO_WIDTH,x1=-1,y0=MOGO_HEIGHT,y1=-1;
    for (int x=0;x<MOGO_WIDTH;x++) {
        size_t base=x*(MOGO_HEIGHT/2);
        if (!memcmp(previous+base,c->bits+base,MOGO_HEIGHT/2)) continue;
        if (x<x0) x0=x;
        x1=x;
        for (int y=0;y<y0;y+=2) if (previous[base+y/2]!=c->bits[base+y/2]) { y0=y; break; }
        for (int y=MOGO_HEIGHT-1;y>y1;y-=2) if (previous[base+y/2]!=c->bits[base+y/2]) { y1=y; break; }
    }
    c->dirty=x1<0?(mogo_rect_t){0}:(mogo_rect_t){x0,y0,x1-x0+1,y1-y0+1};
}
