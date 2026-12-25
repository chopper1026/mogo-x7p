// SPDX-FileCopyrightText: 2026 mogo
// SPDX-License-Identifier: GPL-3.0-only
/* Geometry adapted from ui_reader_highlight. Rendering and hit testing share
 * the same menu slots. Only the active book owns a keyboard session. */
#include "reader_annotations.h"
#include <stdio.h>
#define T(zh,en) (english?(en):(zh))

void an_reset(annotation_ui_t *a,reader_selection_t *s) {
    if (a->mode==AN_EDITOR) ui_keyboard_end();
    memset(a,0,sizeof *a);
    reader_selection_cancel(s);
}
bool an_select(annotation_ui_t *a,reader_selection_t *s,const mogo_page_map_t *m,
               const highlights_t *h,unsigned current,unsigned generation) {
    if (current>=hl_count(h)) return false;
    const hl_entry_t *e=h->index->entries+current;
    size_t lo=0,hi=m->count;
    while (lo<hi && m->source[lo].end<=e->start) ++lo;
    while (lo<hi && m->source[hi-1].start>=e->end) --hi;
    if (lo==hi || !reader_selection_select_range(s,m->utf8,m->len,m->cells,m->count,0,generation,
        m->cells[lo].start,m->cells[hi-1].start+m->cells[hi-1].length)) return false;
    a->current=current;
    a->mode=AN_EXISTING;
    // Do not look up a clipped fraction after reflow.
    if (m->source[lo].start!=e->start || m->source[hi-1].end!=e->end) s->dict_eligible=false;
    return true;
}
static void menu(painter_t p,annotation_ui_t *a,const reader_selection_t *s,
                 const highlights_t *h,mogo_rect_t b,bool english,int top) {
    bool existing=a->mode==AN_EXISTING;
    bool note=a->current<hl_count(h) && *hl_text(h->index,h->index->entries[a->current].note);
    const char *words[]={"",T("划线","Highlight"),T("查词","Look up"),note?T("查看注释","Edit note"):T("写注释","Note"),
                          T("重新划线","Redraw"),T("删除","Delete")};
    a->count=0;
    if (a->mode==AN_NEW) a->commands[a->count++]=AN_ADD;
    else {
        a->commands[a->count++]=AN_NOTE;
        if (existing) a->commands[a->count++]=AN_REDO;
        a->commands[a->count++]=AN_DELETE;
    }
    if (s->dict_eligible && a->mode!=AN_SAVED) a->commands[a->count++]=AN_LOOKUP;
    int sum=0,widths[4],min=a->count<=2?152:a->count==3?124:116;
    for (int i=0;i<a->count;i++) {
        const char *str=words[a->commands[i]];
        int w=36+(int)reader_selection_utf8(str,strlen(str))*(english?19:42);
        widths[i]=w>min?w:min;
        sum+=widths[i];
    }
    int w=(sum>636?636:sum)+24,cx=b.x+b.w/2,x=cx-w/2,y=b.y-98;
    if (x<12) x=12;
    if (x+w>672) x=672-w;
    bool below=y<top;
    if (below) y=b.y+b.h+24;
    if (y>1116) y=1116;
    rounded(p,x+2,y+3,w,84,16,8);
    rounded(p,x,y,w,84,16,0);
    rounded(p,x+2,y+2,w-4,80,14,15);
    if (cx<x+24) cx=x+24;
    if (cx>x+w-24) cx=x+w-24;
    for (int d=0;d<8;d++) {
        int yy=below?y-1-d:y+84+d;
        box(p,cx-7+d,yy,15-2*d,1,0);
        if (d<7) box(p,cx-6+d,yy,13-2*d,1,15);
    }
    int left=x+12;
    for (int i=0;i<a->count;i++) {
        int width=i==a->count-1?x+w-12-left:widths[i]*(w-24)/sum;
        a->buttons[i]=(mogo_rect_t){left,y,width,84};
        if (i) box(p,left,y+18,1,48,10);
        label(p,left+width/2,y+42,width-8,words[a->commands[i]],0);
        left+=width;
    }
}
an_action_t an_hit(const annotation_ui_t *a,int x,int y) {
    for (int i=0;i<a->count;i++) {
        mogo_rect_t r=a->buttons[i];
        if (x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h) return a->commands[i];
    }
    return AN_DISMISS;
}
void an_draw_ex(painter_t p,annotation_ui_t *a,const reader_selection_t *s,const mogo_page_map_t *m,
                const highlights_t *h,unsigned chapter,bool dark,bool english,bool guides,bool vertical) {
    int ink=dark?15:0;
    size_t cursor=0;
    for (unsigned i=0;i<hl_count(h) && cursor<m->count;i++) {
        const hl_entry_t *e=h->index->entries+i;
        if (e->chapter>chapter) break;
        if (e->chapter<chapter || (a->mode==AN_ADJUST && i==a->current)) continue;
        while (cursor<m->count && m->source[cursor].end<=e->start) ++cursor;
        while (cursor<m->count && m->source[cursor].start<e->end) {
            book_layout_glyph_t g=m->cells[cursor++];
            if (vertical) {
                int lx=g.x>=8?g.x-(guides?5:4):g.x+g.width+2;
                box(p,lx,g.y,2,g.height,ink);
                box(p,lx-3,g.y,1,g.height,ink);
                if (cursor==m->count || m->source[cursor].start>=e->end)
                    box(p,lx-2,g.y+g.height+2,5,5,ink);
            } else {
                int y=g.y+g.height+(guides?1:2);
                box(p,g.x,y,g.width,2,ink);
                box(p,g.x,y+4,g.width,1,ink);
                if (cursor==m->count || m->source[cursor].start>=e->end) box(p,g.x+g.width+2,y-1,5,5,ink);
            }
        }
    }
    a->count=0;
    if (!s->active || s->anchor>=m->count || s->focus>=m->count) return;
    size_t lo=s->anchor<s->focus?s->anchor:s->focus,hi=s->anchor+s->focus-lo;
    int x0=MOGO_WIDTH,y0=MOGO_HEIGHT,x1=0,y1=0;
    for (size_t i=lo;i<=hi;i++) {
        book_layout_glyph_t g=m->cells[i];
        if (g.x<x0) x0=g.x;
        if (g.y<y0) y0=g.y;
        if (g.x+g.width>x1) x1=g.x+g.width;
        if (g.y+g.height>y1) y1=g.y+g.height;
        // Reverse just the selected glyph cells on the portrait reading page.
        for (int x=g.x;x<g.x+g.width && x<MOGO_WIDTH;x++) for (int y=g.y;y<g.y+g.height && y<MOGO_HEIGHT;y++) {
            if (x<0 || y<0) continue;
            uint8_t pair=p.c->bits[(x*MOGO_HEIGHT+y)>>1];
            mogo_pixel(p.c,x,y,15-((pair>>((y&1)*4))&15));
        }
    }
    book_layout_glyph_t first=m->cells[lo],last=m->cells[hi];
    if (vertical) {
        int fx=first.x>=8?first.x-4:first.x+first.width+3;
        int lx=last.x>=8?last.x-4:last.x+last.width+3;
        rounded(p,fx-7,first.y-13,14,14,7,ink);
        rounded(p,lx-7,last.y+last.height-1,14,14,7,ink);
    } else {
        rounded(p,first.x-12,first.y-9,14,14,7,ink);
        rounded(p,last.x+last.width-2,last.y+last.height-5,14,14,7,ink);
    }
    if (!s->dragging && (a->mode==AN_SAVED || a->mode==AN_NEW || a->mode==AN_EXISTING))
        menu(p,a,s,h,(mogo_rect_t){x0,y0,x1-x0,y1-y0},english,m->body.bottom?m->body.top:READER_TOP);
}
void an_draw(painter_t p,annotation_ui_t *a,const reader_selection_t *s,const mogo_page_map_t *m,
             const highlights_t *h,unsigned chapter,bool dark,bool english,bool guides) {
    an_draw_ex(p,a,s,m,h,chapter,dark,english,guides,false);
}
void an_edit(annotation_ui_t *a,const char *note) {
    a->mode=AN_EDITOR;
    a->repeated=false;
    if (note!=a->draft) snprintf(a->draft,sizeof a->draft,"%s",note);
    ui_text_edit_init(&a->edit,a->draft,sizeof a->draft);
    ui_keyboard_begin(&a->edit,false);
}
/* Share the line pitch and viewport with hit testing. Keep the insertion
 * point visible as the editor changes from seven lines to four. */
static unsigned note_pitch(void) {
    unsigned px=ui_px(26);
    return px<=30?42:px+14;
}
static void wrap(annotation_ui_t *a,mogo_glyph_fn draw) {
    size_t n=strlen(a->draft);
    unsigned row=0,current=0;
    int x=0;
    a->lines[0]=0;
    for (size_t i=0;i<n;) {
        uint32_t cp;
        size_t step=book_txt_utf8_one((const unsigned char *)a->draft+i,n-i,&cp);
        if (!step) break;
        int w=draw(NULL,0,0,cp,1,0,15);
        if (cp!='\n' && x+w>580 && x) { a->lines[++row]=i; x=0; }
        if (i==a->edit.cursor) current=row;
        i+=step;
        if (cp=='\n') { a->lines[++row]=i; x=0; } else x+=w;
    }
    if (a->edit.cursor==n) current=row;
    a->lines[row+1]=n;
    a->rows=row+1;
    unsigned visible=294/note_pitch();
    a->first=current<visible?0:current+1-visible;
}
void an_editor_draw(painter_t p,annotation_ui_t *a,const char *quote,bool english) {
    box(p,0,0,684,1216,15);
    label(p,68,107,124,T("取消","Cancel"),0);
    label(p,342,107,346,T("划线注释","Highlight note"),0);
    label(p,610,107,122,T("保存","Save"),0);
    box(p,36,142,612,1,10);
    box(p,36,166,5,82,6);
    ui_wrap(p.c,(mogo_rect_t){55,168,591,80},22,quote,2,ALIGN_LEFT,5);
    char buf[70];
    snprintf(buf,sizeof buf,T("注释内容（%u/500）","Note (%u/500)"),(unsigned)strlen(a->draft));
    label(p,166,295,260,buf,0);
    if (*a->draft) {
        rounded(p,544,274,104,42,12,5); rounded(p,545,275,102,40,11,15);
        label(p,596,295,100,T("清空","Clear"),0);
    }
    rounded(p,36,324,612,310,12,0); rounded(p,37,325,610,308,11,15);
    wrap(a,p.draw);
    if (!*a->draft) label(p,342,357,558,T("输入注释（留空保存即仅保留划线）","Save a blank note to keep just the highlight"),8);
    unsigned pitch=note_pitch();
    for (unsigned r=a->first;r<a->first+294/pitch && r<a->rows;r++) {
        int x=52,y=332+(r-a->first)*pitch;
        for (size_t i=a->lines[r];; ) {
            if (i==a->edit.cursor && (i<a->lines[r+1] || r+1==a->rows)) box(p,x,y+2,2,pitch-8,0);
            if (i>=a->lines[r+1] || a->draft[i]=='\n') break;
            uint32_t cp;
            size_t n=book_txt_utf8_one((const unsigned char *)a->draft+i,a->lines[r+1]-i,&cp);
            if (!n) break;
            x+=p.draw(p.c,x,y,cp,1,0,15);
            i+=n;
        }
    }
    ui_keyboard_draw(&p,NOTE_TOP);
}
an_action_t an_editor_tap(annotation_ui_t *a,int x,int y,uint32_t now,mogo_glyph_fn draw) {
    if (y<146 && x<160) return AN_DISMISS;
    if (y<146 && x>=524) return AN_SAVE;
    if (x>=544 && x<648 && y>=274 && y<316) an_edit(a,"");
    else if (x>=36 && x<648 && y>=324 && y<634) {
        unsigned row=a->first+(y>332?(y-332)/note_pitch():0);
        if (row>=a->first+294/note_pitch()) row=a->first+294/note_pitch()-1;
        if (row>=a->rows) ui_text_edit_place(&a->edit,strlen(a->draft));
        else {
            size_t i=a->lines[row],end=a->lines[row+1];
            int left=52;
            while (i<end && a->draft[i]!='\n') {
                uint32_t cp;
                size_t n=book_txt_utf8_one((const unsigned char *)a->draft+i,end-i,&cp);
                int w=draw(NULL,0,0,cp,1,0,15);
                if (!n || x<left+w/2) break;
                left+=w; i+=n;
            }
            ui_text_edit_place(&a->edit,i);
        }
    } else if (ui_keyboard_tap(x,y,NOTE_TOP,now)==UI_KEYBOARD_DONE) return AN_SAVE;
    return AN_NOTE;
}
