// SPDX-License-Identifier: GPL-3.0-only
/* E4P ui_kit sizing adapted for native GRAY4, including variable TTF ink bounds. */
#include "ui_text.h"
#include <string.h>

int ui_px(int base) {
    int px=base+2;
    return px<46?(px*(int)ui_zoom()+50)/100:px;
}

typedef struct {
    int advance,left,right,top,bottom;
    const char *end;
    bool dots;
} run_t;

static int width(run_t r) { return r.right-r.left; }
static int height(run_t r) { return r.bottom-r.top; }

static run_t append(run_t r,uint32_t cp,int px,bool reader,bool bold) {
    ui_ink_t box={0};
    int dx;
    if (bold) {
        ui_glyph_metrics_t m={0};
        dx=ui_text_glyph_styled(NULL,0,0,cp,px,0,15,reader,0,UI_GLYPH_BOLD,&m);
        box=m.ink;
    } else dx=ui_text_glyph(NULL,0,0,cp,px,0,15,reader,&box);
    if (box.bottom>box.top) {
        if (box.left+r.advance<r.left) r.left=box.left+r.advance;
        if (box.right+r.advance>r.right) r.right=box.right+r.advance;
        if (box.top<r.top) r.top=box.top;
        if (box.bottom>r.bottom) r.bottom=box.bottom;
    }
    r.advance+=dx;
    if (r.advance>r.right) r.right=r.advance;
    return r;
}

static run_t measure(const char *s,size_t len,int px,int w,bool reader,bool bold) {
    run_t r={.end=s,.top=px*3,.bottom=-px*3};
    while (len) {
        uint32_t cp;
        size_t n=book_txt_utf8_one((const uint8_t *)s,len,&cp);
        if (!n || n>len || cp<32) break;
        run_t next=append(r,cp,px,reader,bold);
        if (width(next)>w) break;
        s+=n; len-=n;
        r=next;
        r.end=s;
    }
    return r;
}

/* Probe the requested size first. Cap work on long names at the first
 * overflow, and keep the best run for drawing without another full pass. */
static int fit(const char *s,size_t len,int px,int min,int w,int h,bool reader,bool bold,run_t *out) {
    int best=0,hi=px;
    while (min<=hi) {
        run_t r=measure(s,len,px,w,reader,bold);
        if (r.end==s+len && height(r)+2<=h) {
            *out=r;
            best=px;
            if (px==hi) break;
            min=px+1;
        } else hi=px-1;
        px=(min+hi)/2;
    }
    return best;
}
int ui_fit_px(int px,int w,int h,const char *s) {
    run_t r;
    return fit(s,strlen(s),px,1,w,h,false,false,&r);
}

static int paint(mogo_canvas_t *c,int x,int cy,const char *s,run_t r,int px,
                 enum chart_align align,int ink,int paper,bool reader,bool bold) {
    if (align==ALIGN_RIGHT) x-=width(r);
    if (align==ALIGN_CENTER) x-=width(r)/2;
    x-=r.left;
    int y=cy-(r.top+r.bottom)/2;
    while (s<r.end) {
        uint32_t cp;
        size_t n=book_txt_utf8_one((const uint8_t *)s,r.end-s,&cp);
        if (!n) break;
        x+=bold?ui_text_glyph_styled(c,x,y,cp,px,ink,paper,reader,0,UI_GLYPH_BOLD,NULL):
                ui_text_glyph(c,x,y,cp,px,ink,paper,reader,NULL);
        s+=n;
    }
    if (r.dots) {
        if (bold) ui_text_glyph_styled(c,x,y,0x2026,px,ink,paper,reader,0,UI_GLYPH_BOLD,NULL);
        else ui_text_glyph(c,x,y,0x2026,px,ink,paper,reader,NULL);
    }
    return width(r);
}

int ui_fixed_run(mogo_canvas_t *c,int x,int cy,int px,const char *s,int ink,int paper,bool reader) {
    return ui_fixed_run_n(c,x,cy,px,s,strlen(s),ink,paper,reader);
}
int ui_fixed_run_n(mogo_canvas_t *c,int x,int cy,int px,const char *s,size_t bytes,int ink,int paper,bool reader) {
    run_t r=measure(s,bytes,px,INT32_MAX,reader,false);
    return c?paint(c,x,cy,s,r,px,ALIGN_LEFT,ink,paper,reader,false):width(r);
}

/* Keep the final line at the same size as the preceding lines of a
 * paragraph. Reduce only if ink is too tall or the ellipsis cannot fit. */
static int elide(mogo_canvas_t *c,int x,int cy,int w,int h,int px,const char *s,size_t len,
                 enum chart_align align,int ink,int paper,bool reader,bool bold) {
    for (;px>0;px--) {
        run_t r=measure(s,len,px,w,reader,bold);
        if (r.end!=s+len) {
            run_t dots=measure("…",sizeof("…")-1,px,w,reader,bold);
            if (*dots.end) continue;
            r=measure(s,len,px,w-width(dots),reader,bold);
            r=append(r,0x2026,px,reader,bold);
            r.dots=true;
        }
        if (width(r)<=w && height(r)+2<=h)
            return paint(c,x,cy,s,r,px,align,ink,paper,reader,bold);
    }
    return 0;
}

int ui_line_px(mogo_canvas_t *c,int x,int cy,int w,int h,int px,const char *s,
               enum chart_align align,int ink,int paper,unsigned flags) {
    if (!s || !*s || w<1 || h<3 || px<1) return 0;
    bool reader=flags&UI_READER,bold=(flags&UI_BOLD)!=0;
    size_t len=strcspn(s,"\r\n");
    if (!len) return 0;
    int floor=(flags&UI_VALUE)?px*3/4:12;
    if (floor>px) floor=px;
    if (floor<1) floor=1;
    run_t r;
    int chosen=fit(s,len,px,floor,w,h,reader,bold,&r);
    if (chosen) return paint(c,x,cy,s,r,chosen,align,ink,paper,reader,bold);
    return elide(c,x,cy,w,h,floor,s,len,align,ink,paper,reader,bold);
}

void ui_wrap(mogo_canvas_t *c,mogo_rect_t box,int base,const char *s,int lines,enum chart_align align,int ink) {
    if (!s || !*s || lines<1) return;
    int step=box.h/lines,x=box.x+(align==ALIGN_CENTER?box.w/2:align==ALIGN_RIGHT?box.w:0);
    int px=ui_px(base);
    if (px>step-2) px=step-2;
    for (int i=0;i<lines && *s && px>0;i++) {
        int cy=box.y+i*step+step/2;
        if (i==lines-1) {
            elide(c,x,cy,box.w,step-2,px,s,strcspn(s,"\r\n"),align,ink,15,false,false);
            break;
        }
        run_t r;
        do {
            r=measure(s,strlen(s),px,box.w,false,false);
            if (height(r)+4<=step) break;
        } while (--px>0);
        if (px<=0) break;
        paint(c,x,cy,s,r,px,align,ink,15,false,false);
        if (r.end==s && (unsigned char)*s>=32) break;
        s=r.end;
        while (*s=='\t') s++;
        if (*s=='\r') s++;
        if (*s=='\n') s++;
    }
}
