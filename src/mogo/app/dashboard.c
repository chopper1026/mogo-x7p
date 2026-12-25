// SPDX-License-Identifier: GPL-3.0-only
/* Static E4P Bento card geometry, Reading/Mini-Library renderers and native X7P GRAY4 presentation. */
#include "dashboard.h"
#include "chart_paint.h"
#include "cover/thumbnail.h"
#include "../../../assets/mogo/home.inc"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define T(zh,en) (english?(en):(zh))

static bool inside(mogo_rect_t r,int x,int y) {
    return x>=r.x && y>=r.y && x<r.x+r.w && y<r.y+r.h;
}
unsigned dashboard_icon_pixel(unsigned i,unsigned x,unsigned y) {
    int pair=mogo_home_icons[(i*32*32+y*32+x)/2];
    return x&1?pair&15:pair>>4;
}
static void icon_tinted(mogo_canvas_t *c,int cx,int cy,int px,unsigned idx,int ink_gray) {
    for (int y=0;y<px;y++) for (int x=0;x<px;x++) {
        unsigned src=dashboard_icon_pixel(idx,(unsigned)(x*32/px),(unsigned)(y*32/px));
        if (src==15) continue;
        int xx=cx-px/2+x,yy=cy-px/2+y;
        unsigned bg=mogo_gray(c,xx,yy);
        mogo_pixel(c,xx,yy,(int)((bg*src+(unsigned)ink_gray*(15-src)+7)/15));
    }
}

/* ---- Text Measurement, Fitting & Punctuation-Aware Wrapping ---- */

static int measure_px(int px,const char *s) {
    int used=0;
    size_t n=strlen(s);
    while (n) {
        uint32_t cp;
        size_t k=book_txt_utf8_one((const uint8_t *)s,n,&cp);
        if (!k) break;
        used+=dashboard_glyph(NULL,0,0,cp,px,0,15);
        s+=k; n-=k;
    }
    return used;
}
static void draw_text(painter_t p,int x,int cy,int px,const char *s,
                      enum chart_align align,int ink,int paper) {
    if (!s || !*s) return;
    if (align!=ALIGN_LEFT) {
        int w=measure_px(px,s);
        x-=align==ALIGN_CENTER?w/2:w;
    }
    size_t n=strlen(s);
    while (n) {
        uint32_t cp;
        size_t k=book_txt_utf8_one((const uint8_t *)s,n,&cp);
        if (!k) break;
        x+=dashboard_glyph(p.c,x,cy-px*2/3,cp,px,ink,paper);
        s+=k; n-=k;
    }
}
static void draw_fitted(painter_t p,int x,int cy,int width,int px,const char *s,
                        enum chart_align align,int ink,int paper,bool dots) {
    if (!s || !*s) return;
    char buf[196];
    snprintf(buf,sizeof buf,"%s",s);
    int ell_w=dots?measure_px(px,"..."):0;
    bool clipped=false;
    while (*buf && measure_px(px,buf)+(clipped?ell_w:0)>width) {
        size_t n=strlen(buf)-1;
        while (n && ((unsigned char)buf[n]&0xc0u)==0x80u) --n;
        buf[n]=0;
        clipped=true;
    }
    if (clipped && dots && strlen(buf)+4<sizeof buf) strcat(buf,"...");
    draw_text(p,x,cy,px,buf,align,ink,paper);
}
static bool closing_punct(const uint8_t *p,unsigned n) {
    return strchr(",.!?)]}",*p)!=NULL ||
        (n==3 && p[0]==0xe3 && p[1]==0x80 &&
         (p[2]==0x81 || p[2]==0x82 || p[2]==0x89 || p[2]==0x91 || p[2]==0x8b || p[2]==0x8d || p[2]==0x8f)) ||
        (n==3 && p[0]==0xef && p[1]==0xbc &&
         (p[2]==0x8c || p[2]==0x89 || p[2]==0x81 || p[2]==0x9f || p[2]==0x9a || p[2]==0x9b));
}
static int wrap_widths(const char *s,int px,const int *widths,unsigned max_rows,
                       char lines[][128],bool *truncated) {
    for (unsigned i=0;i<max_rows;i++) lines[i][0]=0;
    if (truncated) *truncated=false;
    if (!s || !*s || !max_rows || !widths) return 0;
    unsigned row=0;
    for (const uint8_t *p=(const uint8_t *)s;*p && row<max_rows;) {
        if (*p=='\r' || *p=='\n') { ++p; continue; }
        unsigned n=*p<128?1:*p<0xe0?2:*p<0xf0?3:4;
        size_t used=strlen(lines[row]);
        if (strnlen((const char *)p,n)<n || used+n>=124) break;
        memcpy(lines[row]+used,p,n);
        lines[row][used+n]=0;
        if (measure_px(px,lines[row])>widths[row]) {
            lines[row][used]=0;
            if (!used) { p+=n; continue; }
            if (row+1<max_rows && closing_punct(p,n)) {
                size_t last=used-1;
                while (last && ((uint8_t)lines[row][last]&0xc0u)==0x80u) --last;
                if (last>0) {
                    memcpy(lines[row+1],lines[row]+last,used-last);
                    lines[row+1][used-last]=0;
                    lines[row][last]=0;
                }
            }
            if (++row==max_rows) {
                if (truncated) *truncated=true;
                int ell_w=widths[max_rows-1]-measure_px(px,"…");
                if (ell_w<24) ell_w=widths[max_rows-1];
                while (lines[max_rows-1][0] && measure_px(px,lines[max_rows-1])>ell_w) {
                    size_t len=strlen(lines[max_rows-1])-1;
                    while (len && ((uint8_t)lines[max_rows-1][len]&0xc0u)==0x80u) --len;
                    lines[max_rows-1][len]=0;
                }
                if (strlen(lines[max_rows-1])+4<128) strcat(lines[max_rows-1],"…");
                break;
            }
            continue;
        }
        p+=n;
    }
    int count=0;
    for (unsigned i=0;i<max_rows;i++) if (lines[i][0]) count=(int)i+1;
    return count;
}

/* ---- Unified Bento Card Chrome (Begin + End, E4P Pixel-Center Math) ---- */

static mogo_rect_t card_begin(painter_t p,mogo_rect_t slot,unsigned style) {
    mogo_rect_t face=ui_home_card_face_rect_for(slot,style);
    box(p,slot.x,slot.y,slot.w,slot.h,15);
    int sh=ui_home_card_shadow_for(style);
    int r=ui_home_card_radius_for(style);
    if (sh>0 && slot.w>sh && slot.h>sh) {
        /* 6-step feathered paper shadow strictly outside face, lifted for X7P A03
         * optical gamma so the drop shadow matches E4P's light tactile lift. */
        static const uint8_t shade[6]={9,10,11,12,13,14};
        int max_d=sh<=6?sh:6;
        for (int py=slot.y;py<slot.y+slot.h;py++) {
            int ry=py-face.y;
            int start_px=ry>=face.h-r?slot.x:face.x+face.w-r;
            if (start_px<slot.x) start_px=slot.x;
            for (int px=start_px;px<slot.x+slot.w;px++) {
                int rx=px-face.x;
                if (ui_home_card_in_round_rect(rx,ry,face.w,face.h,r)) continue;
                for (int d=1;d<=max_d;d++) {
                    if (ui_home_card_in_round_rect(rx-d,ry-d,face.w,face.h,r)) {
                        mogo_pixel(p.c,px,py,shade[d-1]);
                        break;
                    }
                }
            }
        }
    }
    return face;
}
static void card_end(painter_t p,mogo_rect_t slot,unsigned style) {
    if (style==APP_HOME_CARD_STYLE_NONE) return;
    mogo_rect_t face=ui_home_card_face_rect_for(slot,style);
    if (face.w<=4 || face.h<=4) return;
    int r=ui_home_card_radius_for(style);
    if (r*2>face.w) r=face.w/2;
    if (r*2>face.h) r=face.h/2;
    bool paper=style==APP_HOME_CARD_STYLE_PAPER;
    int ink=paper?2:9;
    int t=paper?2:1;
    if (face.w>r*2) {
        box(p,face.x+r,face.y,face.w-r*2,t,ink);
        box(p,face.x+r,face.y+face.h-t,face.w-r*2,t,ink);
    }
    if (face.h>r*2) {
        box(p,face.x,face.y+r,t,face.h-r*2,ink);
        box(p,face.x+face.w-t,face.y+r,t,face.h-r*2,ink);
    }
    if (r<=0) return;
    int outer2=r*r+r;
    int ir=r>t?r-t:0;
    int inner2=ir*ir+ir;
    int tl_x=face.x+r,tl_y=face.y+r;
    int tr_x=face.x+face.w-1-r,tr_y=face.y+r;
    int bl_x=face.x+r,bl_y=face.y+face.h-1-r;
    int br_x=face.x+face.w-1-r,br_y=face.y+face.h-1-r;
    for (int dy=0;dy<=r;dy++) {
        for (int dx=0;dx<=r;dx++) {
            int d2=dx*dx+dy*dy;
            if (d2>outer2 || d2<=inner2) continue;
            mogo_pixel(p.c,tl_x-dx,tl_y-dy,ink);
            mogo_pixel(p.c,tr_x+dx,tr_y-dy,ink);
            mogo_pixel(p.c,bl_x-dx,bl_y+dy,ink);
            mogo_pixel(p.c,br_x+dx,br_y+dy,ink);
        }
    }
}

/* ---- Cover Rendering & Recent Reading Widget (E4P Aligned) ---- */

static int sample(const dash_title_t *t,int x,int y,int width,int height) {
    int at=(y*COVER_H/height)*COVER_W+x*COVER_W/width;
    if (!t->art.pixels) return 14;
    return (t->art.pixels[at/2]>>((at&1)?0:4))&15;
}
static void draw_rect_border(painter_t p,mogo_rect_t r,int ink) {
    if (r.w<2 || r.h<2) return;
    box(p,r.x,r.y,r.w,1,ink);
    box(p,r.x,r.y+r.h-1,r.w,1,ink);
    box(p,r.x,r.y,1,r.h,ink);
    box(p,r.x+r.w-1,r.y,1,r.h,ink);
}
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("O2")))
#endif
static void blit_cover_pixels(painter_t p,const dash_title_t *t,mogo_rect_t r) {
    if (!t->art.pixels) { box(p,r.x,r.y,r.w,r.h,14); return; }
    mogo_rect_t d=p.c->dirty;
    if (!p.c->rotation && p.c->bits && r.h<=274 && r.x>=0 && r.y>=0 &&
        r.x+r.w<=MOGO_WIDTH && r.y+r.h<=MOGO_HEIGHT && r.x>=d.x && r.y>=d.y &&
        r.x+r.w<=d.x+d.w && r.y+r.h<=d.y+d.h) {
        uint16_t rows[274];
        for (int y=0;y<r.h;y++) rows[y]=(y*COVER_H/r.h)*(COVER_W/2);
        for (int x=0;x<r.w;x++) {
            unsigned sx=x*COVER_W/r.w,shift=(sx&1)?0:4;
            const uint8_t *src=t->art.pixels+sx/2;
            uint8_t *dest=p.c->bits+(r.x+x)*(MOGO_HEIGHT/2);
            for (int y=0;y<r.h;y++) {
                unsigned g=(src[rows[y]]>>shift)&15;
                int row=r.y+y,bit=(row&1)*4;
                dest[row/2]=(dest[row/2]&~(15<<bit))|(g<<bit);
            }
        }
    } else for (int y=0;y<r.h;y++) for (int x=0;x<r.w;x++) {
        mogo_pixel(p.c,r.x+x,r.y+y,sample(t,x,y,r.w,r.h));
    }
}
static void cover_mode(painter_t p,const dash_title_t *t,mogo_rect_t bounds,bool press,unsigned style) {
    mogo_rect_t r=bounds;
    if (t->art.pixels) {
        if ((uint64_t)COVER_W*(uint64_t)r.h>(uint64_t)COVER_H*(uint64_t)r.w)
            r.h=(int)((uint64_t)r.w*COVER_H/COVER_W);
        else r.w=(int)((uint64_t)r.h*COVER_W/COVER_H);
        if (r.w<1) r.w=1;
        if (r.h<1) r.h=1;
        r.x=bounds.x+(bounds.w-r.w)/2;
        r.y=bounds.y+bounds.h-r.h;
    }
    if (style==APP_HOME_READING_STYLE_LAYERED) {
        /* 6px white halo cutout so cover overlaps the lower quote band cleanly. */
        rounded(p,r.x-6,r.y-6,r.w+12,r.h+12,8,15);
    }
    blit_cover_pixels(p,t,r);
    if (style==APP_HOME_READING_STYLE_GALLERY) {
        box(p,r.x+r.w+6,r.y+8,6,r.h-2,13);
        box(p,r.x+8,r.y+r.h+6,r.w+4,6,13);
        if (r.w>14 && r.h>8) box(p,r.x+10,r.y+2,1,r.h-4,8);
        draw_rect_border(p,r,0);
        draw_rect_border(p,ui_inset_rect(r,1),3);
    } else if (style==APP_HOME_READING_STYLE_LAYERED) {
        draw_rect_border(p,r,0);
        draw_rect_border(p,ui_inset_rect(r,1),3);
    } else {
        /* Editorial: offset page lines + 3px inward dark frame. */
        box(p,r.x+r.w+6,r.y+10,2,r.h-2,0);
        box(p,r.x+8,r.y+r.h+6,r.w,2,0);
        for (int i=0;i<3;i++) draw_rect_border(p,ui_inset_rect(r,i),3);
    }
    if (press) {
        mogo_rect_t fr=ui_inset_rect(r,-3);
        draw_rect_border(p,fr,0);
        draw_rect_border(p,ui_inset_rect(fr,1),0);
    }
}
static void track_bar(painter_t p,int x,int y,int w,int h,int rad,unsigned pct) {
    rounded(p,x,y,w,h,rad,13);
    if (pct) {
        int fw=(int)((unsigned)w*pct/100u);
        if (fw<h) fw=h;
        if (fw>w) fw=w;
        rounded(p,x,y,fw,h,rad,0);
    }
}
static void reading_cta(painter_t p,mogo_rect_t cta,int px,const char *text_s) {
    rounded(p,cta.x,cta.y,cta.w,cta.h,cta.h/2,0);
    int cy=cta.y+cta.h/2;
    int tw=measure_px(px,text_s);
    int icon_px=px-2;
    int total=tw+6+icon_px;
    int sx=cta.x+(cta.w-total)/2;
    draw_text(p,sx,cy,px,text_s,ALIGN_LEFT,15,0);
    ui_draw_icon(p.c,sx+tw+6+icon_px/2,cy,icon_px,UI_ICON_CHEVRON_RIGHT,255);
}

static void resume(painter_t p,mogo_rect_t r,const dash_view_t *v,unsigned style) {
    bool english=v->english;
    int x=r.x,y=r.y,w=r.w,h=r.h;
    const dash_title_t *t=v->reading?v->reading:v->books?v->books->titles:NULL;
    const book_shelf_entry_t *b=t?&t->book:NULL;
    ui_home_card_size_t sz=ui_home_card_size_for_rect(r);
    if (!b || !*b->path) {
        if (!v->available) {
            draw_fitted(p,x+w/2,y+h/2,w-32,22,T("请插入 TF 卡","Insert TF card"),ALIGN_CENTER,0,15,false);
        } else if (sz==UI_HOME_SIZE_1X1) {
            draw_fitted(p,x+w/2,y+h/2,w-32,21,T("暂无在读书籍","No open book"),ALIGN_CENTER,0,15,false);
        } else if (sz==UI_HOME_SIZE_1X2) {
            draw_text(p,x+w/2,y+h/2-16,22,T("打开一本书后","Open a book"),ALIGN_CENTER,0,15);
            draw_text(p,x+w/2,y+h/2+16,22,T("会在这里继续阅读","to continue here"),ALIGN_CENTER,0,15);
        } else {
            draw_fitted(p,x+w/2,y+h/2,w-32,24,T("打开一本书后，会在这里继续阅读","Open a book to continue here"),
                        ALIGN_CENTER,0,15,false);
        }
        return;
    }
    unsigned pct=b->has_progress?(b->pct>100?100:b->pct):0;
    char pct_s[24];
    snprintf(pct_s,sizeof pct_s,"%u%%",pct);
    const char *cta=T("继续阅读","Resume");
    const char *title=b->name,*author=b->author;

    if (sz==UI_HOME_SIZE_1X1) {
        cover_mode(p,t,(mogo_rect_t){x+18,y+38,92,132},v->pressed,APP_HOME_READING_STYLE_EDITORIAL);
        int rx=x+124,rw=w-142;
        draw_text(p,rx,y+34,18,T("最近阅读","Reading"),ALIGN_LEFT,0,15);
        char tlines[2][128];
        const int tw[2]={rw,rw};
        int trows=wrap_widths(title,22,tw,2,tlines,NULL);
        for (int i=0;i<trows;i++) draw_text(p,rx,y+68+i*28,22,tlines[i],ALIGN_LEFT,0,15);
        snprintf(pct_s,sizeof pct_s,T("已读 %u%%","Read %u%%"),pct);
        draw_text(p,rx,y+144,21,pct_s,ALIGN_LEFT,0,15);
        track_bar(p,rx,y+168,rw,7,3,pct);
        return;
    }

    if (sz==UI_HOME_SIZE_2X1) {
        cover_mode(p,t,(mogo_rect_t){x+22,y+26,114,160},v->pressed,APP_HOME_READING_STYLE_GALLERY);
        int rx=x+158,rw=w-182;
        rounded(p,rx,y+28,8,8,4,0);
        draw_text(p,rx+16,y+32,19,T("正在阅读","Reading"),ALIGN_LEFT,0,15);
        char tlines[2][128];
        const int tw[2]={rw,rw};
        int tpx=30,trows=wrap_widths(title,tpx,tw,2,tlines,NULL);
        if (trows==2) { tpx=26; trows=wrap_widths(title,tpx,tw,2,tlines,NULL); }
        for (int i=0;i<trows;i++) draw_text(p,rx,trows==1?y+74:y+64+i*32,tpx,tlines[i],ALIGN_LEFT,0,15);
        if (*author) draw_fitted(p,rx,y+(trows==2?128:114),rw,21,author,ALIGN_LEFT,0,15,false);
        int tr_w=rw-176;
        track_bar(p,rx,y+168,tr_w,8,4,pct);
        draw_text(p,rx+tr_w+14,y+172,22,pct_s,ALIGN_LEFT,0,15);
        reading_cta(p,(mogo_rect_t){x+w-148,y+152,126,40},19,cta);
        return;
    }

    if (sz==UI_HOME_SIZE_1X2) {
        cover_mode(p,t,(mogo_rect_t){x+(w-152)/2,y+24,152,208},v->pressed,APP_HOME_READING_STYLE_GALLERY);
        int pad=20,rw=w-pad*2;
        char tlines[2][128];
        const int tw[2]={rw,rw};
        int trows=wrap_widths(title,26,tw,2,tlines,NULL);
        for (int i=0;i<trows;i++) draw_text(p,x+w/2,y+266+i*32,26,tlines[i],ALIGN_CENTER,0,15);
        if (*author) draw_fitted(p,x+w/2,y+(trows==2?330:306),rw,20,author,ALIGN_CENTER,0,15,false);
        track_bar(p,x+pad,y+360,rw-62,8,4,pct);
        draw_text(p,x+w-pad,y+364,21,pct_s,ALIGN_RIGHT,0,15);
        reading_cta(p,(mogo_rect_t){x+pad,y+h-62,rw,44},21,cta);
        return;
    }

    /* 2x2 Bento card with 3 switchable styles (Editorial / Gallery / Layered) */
    const int pad=24;
    const char *excerpt=v->excerpt?v->excerpt:"";
    if (style==APP_HOME_READING_STYLE_GALLERY) {
        cover_mode(p,t,(mogo_rect_t){x+24,y+24,198,274},v->pressed,APP_HOME_READING_STYLE_GALLERY);
        int rx=x+248,rw=w-272;
        rounded(p,rx,y+36,10,10,5,0);
        draw_text(p,rx+20,y+41,20,T("正在阅读","Reading"),ALIGN_LEFT,0,15);
        char tlines[2][128];
        const int tw[2]={rw,rw};
        int tpx=38,trows=wrap_widths(title,tpx,tw,2,tlines,NULL);
        if (trows==2) { tpx=32; trows=wrap_widths(title,tpx,tw,2,tlines,NULL); }
        for (int i=0;i<trows;i++) draw_text(p,rx,trows==1?y+98:y+82+i*36,tpx,tlines[i],ALIGN_LEFT,0,15);
        if (*author) draw_fitted(p,rx,y+(trows==2?156:146),rw,22,author,ALIGN_LEFT,0,15,false);
        draw_text(p,rx,y+196,19,T("阅读进度","Progress"),ALIGN_LEFT,0,15);
        draw_text(p,x+w-pad,y+196,26,pct_s,ALIGN_RIGHT,0,15);
        track_bar(p,rx,y+218,rw,8,4,pct);
        reading_cta(p,(mogo_rect_t){rx,y+248,rw,52},22,cta);
        if (*excerpt) {
            char qlines[3][128];
            const int qw[3]={w-pad*2-20,w-pad*2-20,w-pad*2-20};
            bool trunc=false;
            int qpx=30,qrows=wrap_widths(excerpt,30,qw,2,qlines,&trunc);
            if (trunc) { qpx=26; qrows=wrap_widths(excerpt,26,qw,3,qlines,&trunc); }
            if (qrows>0) {
                int step=qpx+5,span=(qrows-1)*step;
                int start_y=y+374-span/2;
                if (start_y<y+332) start_y=y+332;
                int bar_top=start_y-qpx/2,bar_h=span+qpx;
                if (bar_top+bar_h>y+h-16) bar_h=y+h-16-bar_top;
                box(p,x+pad,bar_top,4,bar_h,0);
                for (int i=0;i<qrows;i++) draw_text(p,x+pad+18,start_y+i*step,qpx,qlines[i],ALIGN_LEFT,0,15);
            }
        }
    } else if (style==APP_HOME_READING_STYLE_LAYERED) {
        /* Light gray band calibrated to nibble 14 (0xEE) for X7P A03 optical gamma. */
        const int band_bg=14;
        rounded(p,x+16,y+234,w-32,h-250,16,band_bg);
        int lx=x+pad,lw=w-238;
        draw_text(p,lx,y+32,20,T("正在阅读","Reading"),ALIGN_LEFT,0,15);
        char tlines[2][128];
        const int tw[2]={lw,lw};
        int tpx=40,trows=wrap_widths(title,tpx,tw,2,tlines,NULL);
        if (trows==2) { tpx=32; trows=wrap_widths(title,tpx,tw,2,tlines,NULL); }
        for (int i=0;i<trows;i++) draw_text(p,lx,trows==1?y+86:y+72+i*36,tpx,tlines[i],ALIGN_LEFT,0,15);
        if (*author) draw_fitted(p,lx,y+(trows==2?148:140),lw,24,author,ALIGN_LEFT,0,15,false);
        track_bar(p,lx,y+188,210,8,4,pct);
        draw_text(p,lx+224,y+192,24,pct_s,ALIGN_LEFT,0,15);
        cover_mode(p,t,(mogo_rect_t){x+w-196,y+20,170,234},v->pressed,APP_HOME_READING_STYLE_LAYERED);
        if (*excerpt) {
            char qlines[3][128];
            const int qw[3]={w-260,w-72,w-72};
            bool trunc=false;
            int qpx=30,qrows=wrap_widths(excerpt,30,qw,2,qlines,&trunc);
            if (trunc) { qpx=25; qrows=wrap_widths(excerpt,25,qw,3,qlines,&trunc); }
            int step=qpx+5;
            int start_y=qrows==1?y+292:qrows==2?y+272:y+256;
            for (int i=0;i<qrows;i++) draw_text(p,x+36,start_y+i*step,qpx,qlines[i],ALIGN_LEFT,0,band_bg);
        }
        char meta[160];
        snprintf(meta,sizeof meta,"《%s》",title);
        draw_fitted(p,x+36,y+h-42,w-230,20,meta,ALIGN_LEFT,0,band_bg,false);
        reading_cta(p,(mogo_rect_t){x+w-172,y+h-64,140,44},20,cta);
    } else {
        /* Editorial 书刊样式 */
        draw_text(p,x+pad,y+32,25,T("最近阅读","Reading now"),ALIGN_LEFT,0,15);
        box(p,x+pad,y+56,82,4,0);
        box(p,x+pad+82,y+58,w-pad*2-82,2,0);
        cover_mode(p,t,(mogo_rect_t){x+24,y+78,172,232},v->pressed,APP_HOME_READING_STYLE_EDITORIAL);
        int rx=x+224,rw=w-248;
        char tlines[2][128];
        const int tw[2]={rw,rw};
        int tpx=36,trows=wrap_widths(title,tpx,tw,2,tlines,NULL);
        if (trows==2) { tpx=32; trows=wrap_widths(title,tpx,tw,2,tlines,NULL); }
        for (int i=0;i<trows;i++) draw_text(p,rx,y+114+i*38,tpx,tlines[i],ALIGN_LEFT,0,15);
        if (*author) draw_fitted(p,rx,y+(trows==2?196:164),rw,23,author,ALIGN_LEFT,0,15,false);
        draw_text(p,rx,y+228,19,T("已读","Read"),ALIGN_LEFT,0,15);
        draw_text(p,rx,y+270,56,pct_s,ALIGN_LEFT,0,15);
        box(p,rx,y+304,200,4,13);
        if (pct) box(p,rx,y+304,(int)(200u*pct/100u),4,0);
        draw_text(p,x+w-pad-24,y+300,24,cta,ALIGN_RIGHT,0,15);
        ui_draw_icon(p.c,x+w-pad-4,y+300,22,UI_ICON_CHEVRON_RIGHT,0);
        if (*excerpt) {
            box(p,x+pad,y+336,w-pad*2,1,13);
            char qlines[2][128];
            const int qw[2]={w-pad*2,w-pad*2};
            bool trunc=false;
            int qpx=30,qrows=wrap_widths(excerpt,30,qw,2,qlines,&trunc);
            if (trunc) { qpx=26; qrows=wrap_widths(excerpt,26,qw,2,qlines,&trunc); }
            for (int i=0;i<qrows;i++) {
                int qy=qrows==1?y+388:y+370+i*(qpx+6);
                draw_text(p,x+pad,qy,qpx,qlines[i],ALIGN_LEFT,0,15);
            }
        }
    }
}

/* ---- Mini Library Widget (E4P ui_mini_library.c Aligned) ---- */

typedef struct { int x,y,c,s,depth; } fan_t;
static fan_t fan_position(mogo_rect_t r,int i,int n,int active) {
    int d=(i+n-active)%n;
    if (d>n/2) d-=n;
    int sine=d*89;
    return (fan_t){r.x+r.w/2+d*94,r.y+176+abs(d)*6,1024-sine*sine/2048,sine,abs(d)};
}
static bool fan_point(fan_t f,int x,int y,int *u,int *v) {
    int dx=x-f.x,dy=y-f.y;
    *u=(dx*f.c+dy*f.s)/1024+87;
    *v=(-dx*f.s+dy*f.c)/1024+109;
    return (unsigned)*u<174 && (unsigned)*v<218;
}
static int mini_strip_vis(int n) { return n>4?4:n; }
static mogo_rect_t strip(mogo_rect_t r,int i,int vis) {
    int cw=98,ch=132,gap=28;
    int total=vis*cw+(vis-1)*gap;
    return (mogo_rect_t){r.x+(r.w-total)/2+i*(cw+gap),r.y+62,cw,ch};
}
static void mini_upright_cover(painter_t p,const dash_title_t *t,mogo_rect_t r,bool chosen) {
    if (r.w<12 || r.h<12) return;
    box(p,r.x+3,r.y+3,r.w,r.h,12);
    box(p,r.x,r.y,r.w,r.h,15);
    draw_rect_border(p,r,0);
    draw_rect_border(p,ui_inset_rect(r,1),0);
    if (t->art.pixels) {
        int mw=r.w-6,mh=r.h-6,iw=mw,ih=mh;
        if ((unsigned)COVER_W*(unsigned)ih>(unsigned)COVER_H*(unsigned)iw) ih=COVER_H*iw/COVER_W;
        else iw=COVER_W*ih/COVER_H;
        if (iw<1) iw=1;
        if (ih<1) ih=1;
        blit_cover_pixels(p,t,(mogo_rect_t){r.x+(r.w-iw)/2,r.y+(r.h-ih)/2,iw,ih});
    } else {
        box(p,r.x+6,r.y+2,1,r.h-4,6);
        box(p,r.x+14,r.y+20,r.w-24,2,8);
        box(p,r.x+14,r.y+r.h-20,r.w-24,1,8);
        if (*t->book.name)
            draw_fitted(p,r.x+r.w/2,r.y+r.h/2,r.w-18,r.w>=110?20:17,t->book.name,ALIGN_CENTER,0,15,true);
    }
    if (chosen) box(p,r.x+r.w-18,r.y+2,10,14,0);
}
static void draw_fan_card(painter_t p,fan_t f,const dash_title_t *t,bool chosen,int index) {
    int iw=166,ih=210;
    if (t->art.pixels) {
        if ((unsigned)COVER_W*(unsigned)ih>(unsigned)COVER_H*(unsigned)iw) ih=COVER_H*iw/COVER_W;
        else iw=COVER_W*ih/COVER_H;
    }
    int ox=(174-iw)/2,oy=(218-ih)/2;
    for (int py=f.y-126;py<=f.y+130;py++) {
        for (int px=f.x-110;px<=f.x+114;px++) {
            int dx=px-f.x,dy=py-f.y;
            int u=(dx*f.c+dy*f.s)/1024+87;
            int vv=(-dx*f.s+dy*f.c)/1024+109;
            if (u<0 || u>=178 || vv<0 || vv>=222) continue;
            int g=15;
            if (u>=174 || vv>=218) g=(u==177 || vv==221)?0:15;
            else if (u<2 || vv<2 || u>=172 || vv>=216 || u==7) g=0;
            else if (t->art.pixels && u>=ox && u<ox+iw && vv>=oy && vv<oy+ih) {
                g=sample(t,u-ox,vv-oy,iw,ih);
            } else if (!t->art.pixels) {
                if ((vv==44 || vv==46 || vv==170) && u>20 && u<158) g=0;
                if (vv>72 && vv<145 && ((u+vv+index*17)%61<2)) g=0;
            }
            if (chosen && u>=147 && u<159 && vv<25 && (vv<19 || abs(u-153)>vv-19)) g=0;
            mogo_pixel(p.c,px,py,g);
        }
    }
}

static void mini(painter_t p,mogo_rect_t r,const dash_view_t *v,bool recent) {
    bool english=v->english;
    ui_home_card_size_t sz=ui_home_card_size_for_rect(r);
    int n=v->books?(int)v->books->count:0,sel=n?(int)v->books->selected:0;
    int x=r.x,y=r.y,w=r.w,h=r.h;
    const dash_title_t *items=n?v->books->titles+1:NULL;
    const book_shelf_entry_t *b=n?&items[sel].book:NULL;

    if (sz==UI_HOME_SIZE_1X1) {
        draw_text(p,x+20,y+30,23,recent?T("最近书匣","Recent"):T("随机荐书","Discover"),ALIGN_LEFT,0,15);
        if (n>0) {
            if (recent) ui_draw_icon(p.c,x+w-32,y+32,22,UI_ICON_CHEVRON_RIGHT,0);
            else icon_tinted(p.c,x+w-32,y+32,22,4,0);
            mini_upright_cover(p,items+sel,(mogo_rect_t){x+20,y+60,92,130},false);
            int tx=x+126,tw=w-144;
            draw_fitted(p,tx,y+86,tw,22,b->name,ALIGN_LEFT,0,15,true);
            if (*b->author) draw_fitted(p,tx,y+120,tw,19,b->author,ALIGN_LEFT,0,15,true);
            char meta[48];
            if (b->has_progress) snprintf(meta,sizeof meta,T("已读 %u%%","Read %u%%"),b->pct);
            else snprintf(meta,sizeof meta,"%s",T("点击开读","Open book"));
            draw_fitted(p,tx,y+166,tw,19,meta,ALIGN_LEFT,0,15,true);
        } else {
            ui_draw_icon(p.c,x+w/2,y+104,34,UI_ICON_BOOK_OPEN,0);
            draw_fitted(p,x+w/2,y+152,w-36,20,!v->available?T("请插入 TF 卡","Insert TF card"):
                        v->books?T("暂无书籍","No books"):T("整理中…","Loading…"),ALIGN_CENTER,0,15,true);
        }
        return;
    }

    if (sz==UI_HOME_SIZE_2X1) {
        draw_text(p,x+22,y+30,26,T("迷你书库","Mini library"),ALIGN_LEFT,0,15);
        draw_text(p,x+w-246,y+30,21,T("随机","Mix"),ALIGN_CENTER,0,15);
        draw_text(p,x+w-156,y+30,21,T("最近","Recent"),ALIGN_CENTER,0,15);
        box(p,recent?x+w-178:x+w-268,y+46,44,2,0);
        if (!recent) {
            icon_tinted(p.c,x+w-98,y+30,20,4,0);
            draw_text(p,x+w-22,y+30,20,T("换一批","Shuffle"),ALIGN_RIGHT,0,15);
        }
        int vis=mini_strip_vis(n);
        if (vis>0) {
            for (int i=0;i<vis;i++) mini_upright_cover(p,items+i,strip(r,i,vis),i==sel);
        } else {
            ui_draw_icon(p.c,x+w/2,y+114,38,UI_ICON_BOOK_OPEN,0);
            draw_fitted(p,x+w/2,y+164,w-48,22,!v->available?T("请插入 TF 卡","Insert TF card"):
                        !v->books?T("正在整理书匣","Loading books"):
                        recent?T("还没有阅读记录","No recent books"):T("将图书放入书架，即可在这里挑选","Add books to browse here"),
                        ALIGN_CENTER,0,15,true);
        }
        return;
    }

    if (sz==UI_HOME_SIZE_1X2) {
        draw_text(p,x+20,y+32,26,T("迷你书库","Mini library"),ALIGN_LEFT,0,15);
        if (!recent) icon_tinted(p.c,x+w-34,y+34,24,4,0);
        if (n>0) {
            mini_upright_cover(p,items+sel,(mogo_rect_t){x+(w-154)/2,y+78,154,206},true);
            draw_fitted(p,x+w/2,y+318,w-36,25,b->name,ALIGN_CENTER,0,15,true);
            char meta[128];
            if (b->has_progress)
                snprintf(meta,sizeof meta,T("%s%s已读 %u%%","%s%s%u%% read"),b->author,*b->author?" · ":"",b->pct);
            else snprintf(meta,sizeof meta,T("%s%s还未翻开","%s%sUnread"),b->author,*b->author?" · ":"");
            draw_fitted(p,x+w/2,y+354,w-36,20,meta,ALIGN_CENTER,0,15,true);
            mogo_rect_t prev={x+18,y+h-58,72,42},next={x+w-90,y+h-58,72,42};
            ui_draw_round_rect_raw(p.c,prev,12,n>1?0x40:0xc0);
            ui_draw_round_rect_raw(p.c,next,12,n>1?0x40:0xc0);
            ui_draw_icon(p.c,prev.x+prev.w/2,prev.y+prev.h/2,20,UI_ICON_CHEVRON_LEFT,n>1?0:0xb0);
            ui_draw_icon(p.c,next.x+next.w/2,next.y+next.h/2,20,UI_ICON_CHEVRON_RIGHT,n>1?0:0xb0);
            char idx_s[20];
            snprintf(idx_s,sizeof idx_s,"%02d / %02d",sel+1,n);
            draw_text(p,x+w/2,prev.y+prev.h/2,20,idx_s,ALIGN_CENTER,0,15);
        } else {
            ui_draw_icon(p.c,x+w/2,y+186,46,UI_ICON_BOOK_OPEN,0);
            draw_fitted(p,x+w/2,y+248,w-36,23,!v->available?T("请插入 TF 卡","Insert TF card"):
                        v->books?T("暂无书籍","No books"):T("正在整理书匣","Loading books"),ALIGN_CENTER,0,15,true);
        }
        return;
    }

    /* 2x2 Bento card with 5-book fan deck */
    const int pad=24;
    draw_text(p,x+pad,y+34,30,T("迷你书库","Mini library"),ALIGN_LEFT,0,15);
    draw_text(p,x+w-210,y+34,23,T("随机","Mix"),ALIGN_CENTER,0,15);
    draw_text(p,x+w-88,y+34,23,T("最近阅读","Recent"),ALIGN_CENTER,0,15);
    box(p,recent?x+w-134:x+w-234,y+54,recent?92:48,2,0);
    char meta[164]="";
    if (n>0) {
        for (int depth=2;depth>=0;depth--) for (int i=0;i<n;i++) {
            fan_t f=fan_position(r,i,n,sel);
            if (f.depth==depth) draw_fan_card(p,f,items+i,i==sel,i);
        }
        if (!items[sel].art.pixels)
            draw_fitted(p,x+w/2,y+166,140,22,b->name,ALIGN_CENTER,0,15,true);
        for (int i=0;i<n;i++) {
            int cx=x+w/2+(2*i-n+1)*34;
            char num[8];
            snprintf(num,sizeof num,"%02d",i+1);
            draw_text(p,cx,y+322,22,num,ALIGN_CENTER,0,15);
            if (i==sel) box(p,cx-12,y+340,24,3,0);
        }
        draw_fitted(p,x+pad,y+370,w-pad*2,31,b->name,ALIGN_LEFT,0,15,true);
        if (b->has_progress)
            snprintf(meta,sizeof meta,T("%s%s已读 %u%%","%s%s%u%% read"),b->author,*b->author?" · ":"",b->pct);
        else snprintf(meta,sizeof meta,T("%s%s还未翻开","%s%sUnread"),b->author,*b->author?" · ":"");
    } else {
        ui_draw_icon(p.c,x+w/2,y+162,50,UI_ICON_BOOK_OPEN,0);
        draw_text(p,x+w/2,y+228,28,!v->available?T("请插入 TF 卡","Insert TF card"):
                  !v->books?T("正在整理书匣","Loading books"):
                  recent?T("还没有阅读记录","No recent books"):T("书匣等你放入第一本书","Add your first book"),
                  ALIGN_CENTER,0,15);
        draw_text(p,x+w/2,y+272,22,recent?T("先去书架打开一本书","Open a book from Library"):
                  T("将图书放入书架，即可在这里挑选","Place books in Library to browse"),ALIGN_CENTER,0,15);
    }
    const char *detail=!v->books?T("正在整理书架...","Scanning library..."):meta;
    if (*detail) draw_fitted(p,x+pad,y+414,recent?w-pad*2:w-pad*2-124,22,detail,ALIGN_LEFT,0,15,true);
    if (!recent) {
        icon_tinted(p.c,x+w-114,y+414,22,4,0);
        draw_text(p,x+w-pad,y+414,22,T("换一批","Shuffle"),ALIGN_RIGHT,0,15);
    }
}

static dash_action_t mini_hit(mogo_rect_t r,const dash_books_t *b,bool recent,int x,int y,unsigned *idx) {
    ui_home_card_size_t sz=ui_home_card_size_for_rect(r);
    int n=b?(int)b->count:0,sel=n?(int)b->selected:0;
    int dx=x-r.x,dy=y-r.y;
    if (sz==UI_HOME_SIZE_2X1 && dy>=6 && dy<54) {
        if (dx>=r.w-284 && dx<r.w-208) { *idx=0; return DASH_MODE; }
        if (dx>=r.w-196 && dx<r.w-118) { *idx=1; return DASH_MODE; }
        if (!recent && dx>=r.w-116 && dx<r.w-8) return DASH_SHUFFLE;
    }
    if (sz==UI_HOME_SIZE_2X2 && dy>=8 && dy<62) {
        if (dx>=r.w-256 && dx<r.w-164) { *idx=0; return DASH_MODE; }
        if (dx>=r.w-156 && dx<r.w-18) { *idx=1; return DASH_MODE; }
    }
    if (!n) return DASH_OPEN_SHELF;
    *idx=(unsigned)sel;
    if (sz==UI_HOME_SIZE_1X1) {
        if (dx>=r.w-54 && dx<r.w-10 && dy>=10 && dy<54) {
            if (!recent) return DASH_SHUFFLE;
            if (n>1) { *idx=(unsigned)((sel+1)%n); return DASH_SELECT; }
            return DASH_NONE;
        }
        return DASH_BOOK;
    }
    if (sz==UI_HOME_SIZE_1X2) {
        if (!recent && dx>=r.w-56 && dx<r.w-12 && dy>=12 && dy<56) return DASH_SHUFFLE;
        if (n>1 && dy>=r.h-64 && (dx<=90 || dx>=r.w-90)) {
            *idx=(unsigned)((sel+n+(dx<=90?-1:1))%n);
            return DASH_SELECT;
        }
        return DASH_BOOK;
    }
    if (sz==UI_HOME_SIZE_2X1) {
        int vis=mini_strip_vis(n);
        for (int i=0;i<vis;i++) if (inside(strip(r,i,vis),x,y)) { *idx=(unsigned)i; return DASH_BOOK; }
        return DASH_NONE;
    }
    /* 2x2 */
    if (!recent && dx>=r.w-134 && dx<r.w-12 && dy>=392 && dy<438) return DASH_SHUFFLE;
    for (int i=0;i<n;i++) if (dy>=300 && dy<350 && abs(dx-r.w/2-(2*i-n+1)*34)<32) {
        *idx=(unsigned)i;
        return DASH_SELECT;
    }
    for (int depth=0;depth<=2;depth++) for (int i=n-1;i>=0;i--) {
        int u,vv;
        fan_t f=fan_position(r,i,n,sel);
        if (f.depth==depth && fan_point(f,x,y,&u,&vv)) {
            *idx=(unsigned)i;
            return i==sel?DASH_BOOK:DASH_SELECT;
        }
    }
    return DASH_NONE;
}

/* ---- Home Header, Master Draw & Hit Dispatch ---- */

static int header(painter_t p,const dashboard_t *d,const dash_view_t *v) {
    home_status_draw(p.c,v->status);
    if (d->panel!=DASH_NORMAL) return 0;
    if (!home_avatar_custom(p.c,588,88,60)) for (int y=0;y<60;y++) for (int x=0;x<60;x++) {
        int pair=mogo_home_avatar[(y*60+x)/2];
        mogo_pixel(p.c,588+x,88+y,pair>>((x&1)*4));
    }
    if (d->prefs.hide_streak) return 0;
    reading_streak_view_t streak=reading_journal_streak_view(v->model,v->today);
    return home_streak_draw(p.c,&streak,v->english);
}
int dashboard_draw(painter_t p,const dashboard_t *d,const dash_view_t *v) {
    bool english=v->english;
    int spine_x=header(p,d,v);
    if (d->panel!=DASH_STATS) {
        for (unsigned i=0;i<d->grid.count;i++) {
            const app_home_grid_item_t *it=d->grid.items+i;
            mogo_rect_t slot=ui_home_grid_rect(it->col,it->row,it->w,it->h);
            mogo_rect_t r=card_begin(p,slot,d->prefs.border);
            switch (it->widget) {
            case APP_HOME_WIDGET_READING: resume(p,r,v,d->prefs.reading); break;
            case APP_HOME_WIDGET_JOURNAL:
                ui_reading_journal_widget(p.c,english,r,v->model,v->today,d->prefs.chart,v->notice);
                break;
            case APP_HOME_WIDGET_MINI_LIBRARY: mini(p,r,v,d->prefs.recent); break;
            case APP_HOME_WIDGET_WEATHER:
                weather_card(p.c,r,v->weather,v->utc,english,ui_home_card_radius_for(d->prefs.border));
                break;
            default: break;
            }
            /* Paint card border last so Weather scenery never erases it. */
            card_end(p,slot,d->prefs.border);
        }
        if (d->panel!=DASH_NORMAL) dashboard_overlay(p,d,english);
        else if (!d->grid.count) {
            draw_text(p,342,554,24,T("首页暂未放置组件","No widgets on Home yet"),ALIGN_CENTER,0,15);
            mogo_rect_t cta={212,608,260,58};
            rounded(p,cta.x,cta.y,cta.w,cta.h,cta.h/2,15);
            ui_draw_round_rect_raw(p.c,cta,cta.h/2,0x30);
            ui_draw_round_rect_raw(p.c,ui_inset_rect(cta,1),cta.h/2-1,0x30);
            draw_text(p,cta.x+cta.w/2,cta.y+cta.h/2,22,T("添加首页组件","Add home widgets"),ALIGN_CENTER,0,15);
        }
    }
    if (d->failed) {
        box(p,200,4,480,64,15);
        label(p,430,36,446,T("未保存，请重试","Save failed. Retry."),0);
    }
    return spine_x;
}
static dash_action_t stats_hit(mogo_rect_t r,int x,int y,unsigned *idx) {
    int style=ui_reading_journal_widget_style_hit(r,x,y);
    if (style>=0) { *idx=(unsigned)style; return DASH_CHART; }
    return DASH_JOURNAL;
}
dash_action_t dashboard_hit(const dashboard_t *d,const dash_books_t *books,int x,int y,unsigned *index) {
    *index=0;
    if (d->panel!=DASH_NORMAL) return DASH_NONE;
    if (y>=70 && y<168) {
        if (x>=570) return DASH_PREFERENCES;
        if (x<558 && !d->prefs.hide_streak) return DASH_JOURNAL;
    }
    if (!d->grid.count && inside((mogo_rect_t){212,608,260,58},x,y)) return DASH_CUSTOMIZE;
    for (unsigned i=0;i<d->grid.count;i++) {
        const app_home_grid_item_t *it=d->grid.items+i;
        mogo_rect_t r=ui_home_grid_rect(it->col,it->row,it->w,it->h);
        if (!inside(r,x,y)) continue;
        if (it->widget==APP_HOME_WIDGET_READING)
            return inside((mogo_rect_t){r.x+4,r.y+4,r.w-8,r.h-8},x,y)?DASH_READ:DASH_NONE;
        r=ui_home_card_face_rect_for(r,d->prefs.border);
        if (it->widget==APP_HOME_WIDGET_MINI_LIBRARY) return mini_hit(r,books,d->prefs.recent,x,y,index);
        if (it->widget==APP_HOME_WIDGET_JOURNAL) return stats_hit(r,x,y,index);
        if (it->widget==APP_HOME_WIDGET_WEATHER) { *index=weather_hit(r,x,y); return DASH_WEATHER; }
    }
    return DASH_NONE;
}
