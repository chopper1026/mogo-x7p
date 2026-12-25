// SPDX-License-Identifier: GPL-3.0-only
/* Shelf furniture adapted from E4P ui_kit and ui_shelf_notepad. */
#include "shelf.h"
#include "book_cover_auto.h"
#include "cover/thumbnail.h"
#include "mogo_memory.h"
#include "../../../assets/mogo/shelf_notepad_roll.h"
#include <strings.h>

void shelf_pack_cover(shelf_cover_t *slot,const uint8_t *gray) {
    for (unsigned i=0;i<COVER_W*COVER_H;i+=2)
        slot->pixels[i/2]=((gray[i]+8)/17)*16+(gray[i+1]+8)/17;
}
void shelf_prepare(shelf_t *s) {
    bool cat_books=s->panel==SH_CAT_BOOKS;
    if (!cat_books && (s->bulk || s->prefs.style==SH_NOTEPAD || s->panel==SH_SEARCH || s->panel==SH_CAT_EDIT)) return;
    int rows=cat_books?5:shelf_rows(s),first=s->page*rows;
    uint8_t *work=NULL;
    for (int i=0;i<rows;i++) {
        int idx=cat_books?shelf_cat_visible_item(s,i):(first+i<s->visible?first+i:-1);
        if (idx<0) break;
        shelf_cover_t *slot=s->store.covers+i;
        book_shelf_entry_t *e=s->store.items+idx;
        if (slot->id==e->art_id && slot->pixels) continue;
        /* Reuse a thumbnail moved within this page by a sort or a filter. */
        for (int j=i+1;j<9;j++) if (s->store.covers[j].pixels && s->store.covers[j].id==e->art_id) {
            shelf_cover_t swap=*slot; *slot=s->store.covers[j]; s->store.covers[j]=swap; break;
        }
        if (slot->id==e->art_id && slot->pixels) continue;
        slot->id=0;
        if (!work) work=mogo_alloc(COVER_W*COVER_H);
        if (!work) break;
        if (!slot->pixels) slot->pixels=mogo_alloc(COVER_W*COVER_H/2);
        if (!slot->pixels || !book_auto_cover_render(e->path,e->name,e->author,COVER_W,COVER_H,work)) continue;
        shelf_pack_cover(slot,work);
        slot->id=e->art_id;
        slot->verified=slot->cached=slot->embedded=false;
        const char *ext=strrchr(e->path,'.');
        slot->ready=!ext || !strcasecmp(ext,".txt");
    }
    mogo_free(work);
}

static void notepad_roll(painter_t p,mogo_rect_t box_r) {
    static const uint8_t tone[]={0,0,1,1,2,2,3,4,5,6,7,8,9,10,12,15};
    if (box_r.w<=0 || box_r.h<=0) return;
    for (int y=0;y<box_r.h;y++) {
        int src_y=y*NOTEPAD_ROLL_H/box_r.h,at=0;
        for (unsigned j=notepad_roll_rows[src_y];j<notepad_roll_rows[src_y+1];j++) {
            unsigned span=notepad_roll_spans[j];
            int next=at+(int)(span>>4);
            uint8_t gray=tone[span&15u];
            int x0=at*box_r.w/NOTEPAD_ROLL_W,x1=next*box_r.w/NOTEPAD_ROLL_W;
            if (x1>x0 && gray!=15) box(p,box_r.x+x0,box_r.y+y,x1-x0,1,gray);
            at=next;
        }
    }
}

static void paper_outline(painter_t p,mogo_rect_t r,int layers) {
    for (int i=layers;i>=0;i--) {
        mogo_rect_t a={r.x+i*2,r.y+i,r.w,r.h};
        int left_cut=i?1:2;
        box(p,a.x,a.y,a.w,a.h,i?11:15);
        box(p,a.x,a.y,left_cut,a.h,6);
        box(p,a.x+a.w-1,a.y,1,a.h,6);
        box(p,a.x,a.y+a.h-1,a.w,1,6);
        if (!i) box(p,a.x,a.y+a.h-2,a.w,1,6);
    }
}

void shelf_paper(painter_t p,bool selecting,bool english) {
    int top=selecting?272:174+NOTEPAD_ROLL_H,first=selecting?312:306,end=first+680;
    paper_outline(p,(mogo_rect_t){36,top,612,end-top+4},selecting?0:2);
    if (!selecting) notepad_roll(p,(mogo_rect_t){24,174,NOTEPAD_ROLL_W,NOTEPAD_ROLL_H});
    for (int x=47;x+9<637;x+=12) {
        box(p,x,first-1,9,1,4);
        box(p,x,first-2,9,1,9);
    }
    for (int i=0;i<9;i++) for (int x=47;x+9<637;x+=12)
        box(p,x,first+(i+1)*68-1,9,1,7);
    int cy=(first+top)/2;
    int title_px=ui_px(21); if (title_px>29) title_px=29;
    int meta_px=ui_px(21); if (meta_px>30) meta_px=30;
    int title_x=selecting?94:52;
    ui_line_px(p.c,title_x,cy,390-title_x-18,first-top,title_px,english?"Title":"书名",ALIGN_LEFT,4,15,UI_VALUE);
    ui_line_px(p.c,390,cy,153,first-top,meta_px,english?"Author":"作者",ALIGN_LEFT,4,15,UI_VALUE);
    ui_line_px(p.c,628,cy,77,first-top,meta_px,english?"Progress":"进度",ALIGN_RIGHT,4,15,UI_FIT);
}

void shelf_notepad_thumbnail(painter_t p,mogo_rect_t bounds) {
    if (bounds.w<24 || bounds.h<24) return;
    int h=bounds.w*NOTEPAD_ROLL_H/NOTEPAD_ROLL_W;
    paper_outline(p,(mogo_rect_t){bounds.x+4,bounds.y+h,bounds.w-8,bounds.h-h-2},1);
    notepad_roll(p,(mogo_rect_t){bounds.x,bounds.y,bounds.w,h});
    int step=(bounds.h-h-8)/5;
    for (int i=0;i<5;i++) {
        int y=bounds.y+h+4+i*step;
        int w0=bounds.w*41/100-i*5;
        if (w0>0) box(p,bounds.x+15,y,w0,1,3);
        box(p,bounds.x+bounds.w*58/100,y,bounds.w*17/100,1,6);
        box(p,bounds.x+bounds.w*82/100,y,bounds.w*10/100,1,4);
    }
}

void shelf_acrylic_guard(painter_t p,mogo_rect_t r) {
    if (!p.c || r.w<16 || r.h<16) return;
    uint8_t *src=mogo_alloc((size_t)r.w*r.h);
    if (src) {
        for (int y=0;y<r.h;y++) for (int x=0;x<r.w;x++)
            src[(size_t)y*r.w+x]=mogo_gray(p.c,r.x+x,r.y+y);
        for (int y=0;y<r.h;y++) {
            int inset=y<9?9-y:y>=r.h-9?y-(r.h-8):0;
            for (int x=inset;x<r.w-inset;x++) {
                int sum=src[(size_t)y*r.w+x]*4;
                for (int oy=-6;oy<=6;oy+=6) {
                    int sy=y+oy;
                    if (sy<0) sy=0; else if (sy>=r.h) sy=r.h-1;
                    for (int ox=-6;ox<=6;ox+=6) {
                        int sx=x+ox;
                        if (sx<0) sx=0; else if (sx>=r.w) sx=r.w-1;
                        sum+=src[(size_t)sy*r.w+sx];
                    }
                }
                int blur=sum/13;
                int gray=(blur*62+380+50)/100;
                mogo_pixel(p.c,r.x+x,r.y+y,(uint8_t)gray);
            }
        }
        mogo_free(src);
    } else {
        for (int y=0;y<r.h;y++) for (int x=0;x<r.w;x++)
            if ((x+y)%4==0) mogo_pixel(p.c,r.x+x,r.y+y,11);
    }
    box(p,r.x+8,r.y+1,r.w-16,1,14);
    box(p,r.x+8,r.y+r.h-2,r.w-16,1,6);
    box(p,r.x,r.y+6,1,r.h-12,10);
    box(p,r.x+r.w-1,r.y+6,1,r.h-12,10);
    int cy=r.y+r.h-18;
    static const uint8_t radius[]={5,5,5,4};
    int screws[2]={r.x+16,r.x+r.w-17};
    for (int s=0;s<2;s++) {
        int cx=screws[s];
        for (int i=-3;i<=3;i++) {
            int d=radius[i<0?-i:i];
            mogo_pixel(p.c,cx+i,cy-d,7);
            mogo_pixel(p.c,cx+i,cy+d,7);
            mogo_pixel(p.c,cx-d,cy+i,7);
            mogo_pixel(p.c,cx+d,cy+i,7);
        }
        box(p,cx-2,cy,5,1,6);
    }
}

#if defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("O2")))
#endif
void shelf_rail(painter_t p,bool dark,int top) {
    if (dark) {
        box(p,36,top+214,612,12,0);
        box(p,36,top+214,612,1,5);
        box(p,36,top+225,612,1,1);
        return;
    }
    enum { W=644,H=45 };
    int y0=top+181;
    uint8_t *sums=mogo_alloc(W*H);
    if (sums) {
        /* Snapshot the three vertical samples per pixel before writing.
         * The additional center weight reads each original nibble once. */
        bool direct=shelf_direct(p.c,20,y0,W,H);
        for (int x=0;x<W;x++) {
            uint8_t column[H];
            const uint8_t *bits=direct?p.c->bits+(20+x)*(MOGO_HEIGHT/2):NULL;
            for (int y=0;y<H;y++) {
                int row=y0+y;
                column[y]=bits?(bits[row/2]>>((row&1)*4))&15:mogo_gray(p.c,x+20,row);
            }
            for (int y=0;y<H;y++)
                sums[x*H+y]=column[y<6?0:y-6]+column[y]+column[y+6<H?y+6:H-1];
        }
        for (int x=0;x<W;x++) {
            const uint8_t *a=sums+(x<6?0:x-6)*H,*b=sums+x*H,*c=sums+(x+6<W?x+6:W-1)*H;
            /* Match E4P draw_frosted's asymmetric lower corners. */
            int edge=x<W/2?x:W-1-x;
            int first=edge<9?9-edge:0,last=edge<7?H-7+edge:H;
            uint8_t *bits=direct?p.c->bits+(20+x)*(MOGO_HEIGHT/2):NULL;
            for (int y=first;y<last;y++) {
                int row=y0+y,shift=(row&1)*4;
                int center=bits?(bits[row/2]>>shift)&15:mogo_gray(p.c,x+20,row);
                int sum=4*center+a[y]+b[y]+c[y];
                /* E4P's 38% tint yields 4..13. Lift just this overlay
                 * one GRAY4 step on A03, leaving the artwork untouched. */
                int gray=((sum/13)*62+430)/100+1;
                if (bits) bits[row/2]=(bits[row/2]&~(15<<shift))|(gray<<shift);
                else mogo_pixel(p.c,20+x,row,gray);
            }
        }
        mogo_free(sums);
    } else {
        for (int y=0;y<H;y++) for (int x=0;x<W;x++)
            if ((x+y)%4==0) mogo_pixel(p.c,20+x,y0+y,11);
    }
    box(p,28,y0+1,W-16,1,14);
    box(p,28,y0+H-2,W-16,1,6);
    box(p,20,y0+6,1,H-12,10);
    box(p,20+W-1,y0+6,1,H-12,10);
    /* Radius-five outline, with the translucent interior still visible. */
    int cy=y0+H-18;
    static const uint8_t radius[]={5,5,5,4};
    for (int x=36;x<=20+W-17;x+=W-32) {
        for (int i=-3;i<=3;i++) {
            int d=radius[i<0?-i:i];
            mogo_pixel(p.c,x+i,cy-d,7);
            mogo_pixel(p.c,x+i,cy+d,7);
            mogo_pixel(p.c,x-d,cy+i,7);
            mogo_pixel(p.c,x+d,cy+i,7);
        }
        box(p,x-2,cy,5,1,6);
    }
}
