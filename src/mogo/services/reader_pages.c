// SPDX-License-Identifier: GPL-3.0-only
#include "reader_pages.h"
#include "mogo_memory.h"
#include "storage_file.h"
#include <stdio.h>

enum { MAX_SAMPLES=8192,WINDOW=16384+3 };
void reader_pages_clear(reader_pages_t *p) {
    mogo_free(p->samples);
    *p=(reader_pages_t){0};
}
static bool matches(const reader_pages_t *p,mogo_type_t t) {
    return p->style.size==t.size && p->style.margin==t.margin && p->style.spacing==t.spacing &&
        p->style.body.top==t.body.top && p->style.body.bottom==t.body.bottom &&
        p->style.font_px==t.font_px && p->style.margin_left==t.margin_left &&
        p->style.margin_right==t.margin_right && p->style.margin_top==t.margin_top &&
        p->style.margin_bottom==t.margin_bottom && p->style.line_pct==t.line_pct &&
        p->style.para_pct==t.para_pct && p->style.tracking==t.tracking &&
        p->style.indent==t.indent && p->style.indent_adjust==t.indent_adjust;
}
static bool remember(reader_pages_t *p) {
    if (p->seen%p->step) return true;
    if (p->used==MAX_SAMPLES) {
        p->used/=2;
        p->step*=2;
        for (unsigned i=1;i<p->used;i++) p->samples[i]=p->samples[i*2];
    }
    if (p->used==p->capacity) {
        unsigned n=p->capacity?p->capacity*2:64;
        uint32_t *more=mogo_realloc(p->samples,sizeof(uint32_t)*n);
        if (!more) return false;
        p->samples=more;
        p->capacity=n;
    }
    p->samples[p->used++]=p->cursor;
    return true;
}
static bool window(mogo_page_source_t *view,const reading_state_t *book,uint32_t offset,uint32_t revision) {
    const char *path=book->progress.owner.path;
    size_t n=view->end-offset;
    if (n>WINDOW) n=WINDOW;
    storage_lock();
    FILE *file=reading_same_source(book) && storage_path_revision(path)==revision &&
               !storage_file_writers(path)?fopen(path,"rb"):NULL;
    bool ok=file && !fseek(file,offset,SEEK_SET) && fread(view->bytes,1,n,file)==n && !ferror(file);
    if (file && fclose(file)) ok=false;
    if (ok) ok=storage_card_io_available() && storage_session_valid(STORAGE_SD,book->session) &&
                storage_path_revision(path)==revision;
    storage_unlock();
    view->len=n;
    return ok;
}
unsigned reader_pages_query(reader_pages_t *p,const reading_state_t *book,const mogo_page_source_t *s,
                            mogo_position_t pos,mogo_type_t style,mogo_glyph_fn draw,unsigned budget) {
    const char *path=book->progress.owner.path;
    uint32_t revision=storage_path_revision(path);
    if (!p->step || !matches(p,style) || p->chapter!=pos.chapter || p->start!=s->start ||
        p->end!=s->end || p->session!=book->session || p->revision!=revision) {
        reader_pages_clear(p);
        *p=(reader_pages_t){.chapter=pos.chapter,.style=style,.cursor=s->start,.start=s->start,
            .end=s->end,.session=book->session,.revision=revision,.step=1};
    }
    if (p->failed || pos.offset<s->start || pos.offset>=s->end || !storage_card_io_available() ||
        !storage_session_valid(STORAGE_SD,book->session) || storage_file_writers(path)) return 0;
    if (p->total && pos.offset>=p->left && pos.offset<p->right) return p->page;
    if (p->total) {
        unsigned lo=0,hi=p->used;
        while (lo+1<hi) {
            unsigned mid=(lo+hi)/2;
            if (p->samples[mid]<=pos.offset) lo=mid;
            else hi=mid;
        }
        // A lookup may span several idle ticks when sampling is sparse.
        if (p->cursor>pos.offset || p->cursor<p->samples[lo]) {
            p->cursor=p->samples[lo];
            p->seen=lo*p->step;
        }
    }
    if (p->total && p->step==1) {
        while (p->seen+1<p->used && p->samples[p->seen+1]<=pos.offset) p->seen++;
        p->left=p->samples[p->seen];
        p->right=p->seen+1<p->used?p->samples[p->seen+1]:p->end;
        p->cursor=p->left;
        return p->page=p->seen+1;
    }
    if (!budget) return 0;
    mogo_page_source_t view=*s;
    char *buf=NULL;
    if (!s->resident) {
        buf=mogo_alloc(WINDOW);
        if (!buf) return 0;
        view.bytes=buf;
        if (!window(&view,book,p->cursor,revision)) { mogo_free(buf); return 0; }
    }
    uint32_t limit=s->resident?p->end:p->cursor+(uint32_t)view.len;
    while (budget-- && p->cursor<p->end) {
        if (!s->resident && limit<p->end && limit-p->cursor<8192) break;
        if (!p->total && !remember(p)) { p->failed=true; break; }
        mogo_position_t at={p->chapter,p->cursor};
        mogo_page_result_t page=mogo_draw_text_page(NULL,&view,at,style,draw,NULL);
        uint32_t next=page.more && page.next.chapter==p->chapter?page.next.offset:p->end;
        if (next<=p->cursor || next>limit) { p->failed=true; break; }
        p->seen++;
        if (p->cursor<=pos.offset && next>pos.offset) {
            p->page=p->seen; p->left=p->cursor; p->right=next;
        }
        if (!s->resident) {
            view.bytes+=next-p->cursor;
            view.len-=next-p->cursor;
        }
        p->cursor=next;
        if (p->total && next>pos.offset) break;
        if (next==p->end) p->total=p->seen;
    }
    mogo_free(buf);
    return !p->failed && p->total && pos.offset>=p->left && pos.offset<p->right?p->page:0;
}
