// SPDX-License-Identifier: GPL-3.0-only
#include "../book_trace.h"
#include "document.h"
#include "book_epub.h"
#include "palm_reader.h"
#include "re_legacy_text.h"
#include "re_zip.h"
#include "re_zip_archive.h"
#include "mogo_memory.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <limits.h>

enum { TXT_WINDOW=16384, CHAPTER_LIMIT=1024*1024 };

void mogo_source_close(mogo_page_source_t *s) {
    mogo_free(s->bytes);
    mogo_free(s->index);
    epub_release(s->epub);
    *s=(mogo_page_source_t){0};
}

mogo_position_t mogo_chapter_start(const mogo_page_source_t *s,unsigned chapter) {
    uint32_t offset=0;
    if (!s->resident && s->index && chapter<s->index->count) offset=s->index->items[chapter].source;
    return (mogo_position_t){chapter,offset};
}

const char *mogo_chapter_title(const mogo_page_source_t *s,unsigned chapter) {
    if (s->epub) return epub_title(s->epub,chapter);
    if (!s->index || chapter>=s->index->count || !s->index->items[chapter].title[0]) return NULL;
    return s->index->items[chapter].title;
}

unsigned mogo_chapter_progress(const mogo_page_source_t *s,mogo_position_t pos) {
    if (pos.offset<=s->start || s->end<=s->start+1) return 0;
    if (pos.offset>=s->end-1) return 100;
    return (uint64_t)(pos.offset-s->start)*100/(s->end-s->start-1);
}

static mogo_result_t read_txt(mogo_page_source_t *s,const char *path,mogo_position_t *pos,
                              mogo_index_t *previous) {
    FILE *f=fopen(path,"rb");
    if (!f) return MOGO_ERR_IO;
    mogo_result_t err=MOGO_ERR_IO;
    long len;
    if (fseek(f,0,SEEK_END) || (len=ftell(f))<=0 || len>INT32_MAX) goto done;
    s->source_size=(uint32_t)len;
    if (mogo_index_matches(previous,path,s->source_size)) s->index=previous;
    else {
        err=mogo_txt_index(f,path,s->source_size,&s->index);
        if (err!=MOGO_OK) goto done;
    }
    const mogo_index_t *idx=s->index;
    err=MOGO_ERR_IO;
    s->chapters=idx->count;
    s->encoding=idx->encoding;
    // Older checkpoints always stored chapter zero and the original byte offset.
    if (pos->offset>=idx->total) pos->offset=idx->bom;
    else if (!pos->offset && pos->chapter) {
        if (pos->chapter>=idx->count) { err=MOGO_ERR_INVALID_ARG; goto done; }
        pos->offset=idx->items[pos->chapter].source;
    }
    if (pos->offset<idx->bom) pos->offset=idx->bom;
    pos->chapter=mogo_txt_chapter(idx,pos->offset);
    s->start=pos->chapter?idx->items[pos->chapter].source:idx->bom;
    s->end=pos->chapter+1<idx->count?idx->items[pos->chapter+1].source:idx->total;
    if (s->end<=pos->offset) goto done;
    size_t n=s->end-pos->offset;
    if (n>TXT_WINDOW+3) n=TXT_WINDOW+3;
    s->bytes=mogo_alloc(n+1);
    if (!s->bytes) { err=MOGO_ERR_NO_MEM; goto done; }
    if (fseek(f,pos->offset,SEEK_SET) || fread(s->bytes,1,n,f)!=n || ferror(f)) goto done;
    s->len=n;
    s->bytes[n]=0;
    err=MOGO_OK;
done:
    fclose(f);
    return err;
}

static mogo_result_t extract(re_zip_archive_t *z,const char *path,size_t limit,char **text) {
    int i=re_zip_find_compat(z,path);
    if (i<0) return MOGO_ERR_NOT_FOUND;
    size_t n=re_zip_entry_size(z,i);
    if (!n || n>limit) return MOGO_ERR_INVALID_SIZE;
    char *p=mogo_alloc(n+1);
    if (!p) return MOGO_ERR_NO_MEM;
    mogo_result_t e=re_zip_extract(z,i,p,n);
    if (e!=MOGO_OK || memchr(p,0,n)) {
        mogo_free(p);
        return e==MOGO_OK?MOGO_ERR_INVALID_RESPONSE:e;
    }
    p[n]=0;
    *text=p;
    return MOGO_OK;
}

unsigned mogo_toc_count(const mogo_page_source_t *s) {
    return s->epub?epub_toc_count(s->epub):s->chapters;
}
unsigned mogo_toc_selected(const mogo_page_source_t *s,mogo_position_t pos) {
    return s->epub?epub_selected(s->epub,pos.chapter,pos.offset):pos.chapter;
}
const char *mogo_toc_label(const mogo_page_source_t *s,unsigned row) {
    return s->epub?epub_label(s->epub,row):mogo_chapter_title(s,row);
}
uint8_t mogo_toc_level(const mogo_page_source_t *s,unsigned row) {
    if (s->epub) return epub_level(s->epub,row);
    return s->index && row<s->index->count?s->index->items[row].level:0;
}

static size_t visible_text(char *src,book_epub_t *book,unsigned chapter) {
    re_markup_xhtml_t it={.cursor=src,.end=src+strlen(src)};
    re_markup_token_t t;
    const char *attrs;
    size_t used=0;
    for (;;) {
        re_markup_buffer_result_t r=re_markup_xhtml_next(&it,&t,&attrs);
        if (r==RE_MARKUP_BUFFER_END) break;
        if (r==RE_MARKUP_BUFFER_TAG && (re_legacy_block_tag(t.name) || !strcmp(t.name,"br"))) {
            if (used && src[used-1]!='\n') src[used++]='\n';
        }
        if (book && r==RE_MARKUP_BUFFER_TAG && !t.closing)
            epub_anchor(book,chapter,attrs,t.bytes+t.len-1,(uint32_t)used);
        if (r!=RE_MARKUP_BUFFER_TEXT) continue;
        for (size_t i=0;i<t.len;) {
            uint32_t cp;
            size_t n=re_legacy_scalar_next(t.bytes+i,t.len-i,false,false,&cp);
            if (!n || n>t.len-i) return 0;
            char b[4];
            size_t k=book_txt_utf8_encode(cp,b);
            i+=n;
            if (src+used+k>t.bytes+i) return 0;
            if (cp<=32) {
                if (used && (unsigned char)src[used-1]>32) src[used++]=' ';
            } else { memcpy(src+used,b,k); used+=k; }
        }
    }
    src[used]=0;
    return used;
}

mogo_result_t mogo_epub_text(book_epub_t *book,re_zip_archive_t *zip,unsigned chapter,
                            size_t limit,char **bytes,size_t *len) {
    const char *entry=epub_entry(book,zip,chapter);
    if (!entry) return MOGO_ERR_NOT_FOUND;
    mogo_result_t e=extract(zip,entry,limit,bytes);
    if (e==MOGO_OK) *len=visible_text(*bytes,book,chapter);
    return e;
}

static mogo_result_t read_epub(mogo_page_source_t *s,const char *path,mogo_position_t *pos,
                               book_epub_t *previous,unsigned row) {
    re_zip_archive_t *z=NULL;
    re_zip_epub_open_mode_t mode;
    book_start(ZIP);
    mogo_result_t e=re_zip_open_epub(path,&z,&mode,NULL,NULL);
    book_stop(ZIP);
    if (e!=MOGO_OK) return e;
    if (epub_matches(previous,z)) s->epub=previous;
    else if (row!=UINT32_MAX) { e=MOGO_ERR_INVALID_STATE; goto done; }
    else if ((e=epub_package(z,&s->epub))!=MOGO_OK) goto done;
    s->chapters=epub_spine_count(s->epub);
    book_start(TEXT);
    e=mogo_epub_text(s->epub,z,pos->chapter,CHAPTER_LIMIT,&s->bytes,&s->len);
    book_stop(TEXT);
    if (e!=MOGO_OK) goto done;
    s->resident=true;
    s->encoding=BOOK_TXT_UTF8;
    s->source_size=(uint32_t)s->len;
    if (row!=UINT32_MAX) {
        if (!epub_target(s->epub,row,&pos->chapter,&pos->offset) ||
            pos->offset==UINT32_MAX || (pos->offset && pos->offset>=s->len)) e=MOGO_ERR_NOT_FOUND;
    } else if (pos->offset>=s->len) pos->offset=0;
done:
    re_zip_close(z);
    return e;
}

static mogo_result_t read_position(mogo_page_source_t *out,const char *path,mogo_position_t *pos,unsigned row) {
    if (!out || !path || !pos) return MOGO_ERR_INVALID_ARG;
    const char *ext=strrchr(path,'.');
    if (!ext) return MOGO_ERR_NOT_SUPPORTED;
    mogo_page_source_t temp={0};
    mogo_position_t next=*pos;
    mogo_result_t e=!strcasecmp(ext,".epub")?read_epub(&temp,path,&next,out->epub,row):
                    !strcasecmp(ext,".txt")?read_txt(&temp,path,&next,out->resident?NULL:out->index):MOGO_ERR_NOT_SUPPORTED;
    if (!strcasecmp(ext,".mobi") || !strcasecmp(ext,".azw3")) {
        char *html=NULL;
        size_t html_len=0;
        e=mogo_palm_load(path,&html,&html_len,NULL);
        if (e==MOGO_OK) {
            mogo_index_t *idx=NULL;
            if (mogo_palm_chapters(html,html_len,&idx)==MOGO_OK && idx && idx->count) {
                temp.index=idx;
                temp.chapters=idx->count;
                if (next.chapter>=idx->count) { next.chapter=0; next.offset=0; }
                uint32_t c_start=idx->items[next.chapter].source;
                uint32_t c_end=next.chapter+1<idx->count?idx->items[next.chapter+1].source:(uint32_t)html_len;
                if (c_end<=c_start || c_end>html_len) { c_start=0; c_end=(uint32_t)html_len; }
                size_t slice_len=c_end-c_start;
                temp.bytes=mogo_alloc(slice_len+1);
                if (temp.bytes) {
                    memcpy(temp.bytes,html+c_start,slice_len);
                    temp.bytes[slice_len]=0;
                } else e=MOGO_ERR_NO_MEM;
                mogo_free(html);
            } else {
                temp.bytes=html;
                temp.chapters=1;
                next.chapter=0;
            }
            if (e==MOGO_OK) {
                temp.resident=true;
                temp.encoding=BOOK_TXT_UTF8;
                temp.len=visible_text(temp.bytes,NULL,0);
                temp.source_size=(uint32_t)temp.len;
                if (next.offset>=temp.len) next.offset=0;
            }
        }
    }
    if (e==MOGO_OK) {
        if (temp.resident) temp.end=temp.source_size;
        if (temp.epub==out->epub) out->epub=NULL;
        if (temp.index==out->index) out->index=NULL;
        mogo_source_close(out);
        *out=temp;
        *pos=next;
    } else {
        if (temp.epub==out->epub) temp.epub=NULL;
        if (temp.index==out->index) temp.index=NULL;
        mogo_source_close(&temp);
    }
    return e;
}

mogo_result_t mogo_read_source(mogo_page_source_t *out,const char *path,mogo_position_t *pos) {
    return read_position(out,path,pos,UINT32_MAX);
}

mogo_result_t mogo_read_entry(mogo_page_source_t *out,const char *path,mogo_position_t *pos,unsigned row) {
    if (!out || !path || !pos || row>=mogo_toc_count(out)) return MOGO_ERR_INVALID_ARG;
    mogo_position_t next=mogo_chapter_start(out,row);
    if (out->epub && !epub_target(out->epub,row,&next.chapter,&next.offset)) return MOGO_ERR_NOT_FOUND;
    mogo_result_t e=read_position(out,path,&next,row);
    if (e==MOGO_OK) *pos=next;
    return e;
}

bool mogo_seek_percent(const mogo_page_source_t *s,const char *path,unsigned percent,uint32_t *offset) {
    if (!s || !path || !offset || s->end<=s->start || percent>100) return false;
    uint32_t at=s->start+(uint64_t)(s->end-s->start-1)*percent/100;
    if (s->resident) {
        if (at>=s->len || s->encoding!=BOOK_TXT_UTF8) return false;
        if (percent==100) while (at && (unsigned char)s->bytes[at]<=32) --at;
        while (at && (s->bytes[at]&0xc0)==0x80) --at;
    } else {
        if (!s->index || !mogo_index_matches(s->index,path,s->source_size)) return false;
        FILE *f=fopen(path,"rb");
        if (!f) return false;
        bool ok=mogo_txt_boundary(s->index,f,&at,s->start,percent==100);
        fclose(f);
        if (!ok || at<s->start) return false;
    }
    *offset=at;
    return true;
}

unsigned mogo_book_progress(const mogo_page_source_t *s,mogo_position_t pos) {
    unsigned local=mogo_chapter_progress(s,pos);
    if (s->epub) return epub_progress(s->epub,pos.chapter,local);
    if (!s->index) return local;
    if (s->resident && pos.chapter<s->index->count && s->index->total) {
        uint32_t cs=s->index->items[pos.chapter].source;
        uint32_t ce=pos.chapter+1<s->index->count?s->index->items[pos.chapter+1].source:s->index->total;
        uint64_t approx=cs+(uint64_t)(ce>cs?ce-cs:0)*local/100;
        return approx>=s->index->total?100:(unsigned)(approx*100/s->index->total);
    }
    mogo_page_source_t whole=*s;
    whole.start=s->index->bom;
    whole.end=s->source_size;
    return mogo_chapter_progress(&whole,pos);
}
unsigned mogo_preview_percent(const mogo_page_source_t *s,unsigned percent) {
    if (percent>100) return UINT32_MAX;
    if (s->epub) return epub_find_percent(s->epub,percent,&percent);
    if (!s->index) return 0;
    if (s->resident && s->index->total) {
        return mogo_txt_chapter(s->index,(uint32_t)((uint64_t)(s->index->total-1)*percent/100));
    }
    uint32_t start=s->index->bom;
    return mogo_txt_chapter(s->index,start+(uint64_t)(s->source_size-start-1)*percent/100);
}
mogo_result_t mogo_read_percent(mogo_page_source_t *s,const char *path,mogo_position_t *pos,unsigned percent) {
    if (!s || !path || !pos || percent>100) return MOGO_ERR_INVALID_ARG;
    mogo_position_t next={0};
    if (s->epub) {
        unsigned local;
        next.chapter=epub_find_percent(s->epub,percent,&local);
        mogo_page_source_t temp={0};
        mogo_result_t e=read_epub(&temp,path,&next,s->epub,UINT32_MAX);
        temp.end=temp.source_size;
        if (e==MOGO_OK && temp.epub!=s->epub) e=MOGO_ERR_INVALID_STATE;
        if (e==MOGO_OK && !mogo_seek_percent(&temp,path,local,&next.offset)) e=MOGO_ERR_INVALID_SIZE;
        if (e!=MOGO_OK) {
            if (temp.epub==s->epub) temp.epub=NULL;
            mogo_source_close(&temp);
            return e;
        }
        s->epub=NULL;
        mogo_source_close(s);
        *s=temp;
    } else if (s->resident && s->index && s->index->total) {
        uint32_t target=(uint32_t)((uint64_t)(s->index->total-1)*percent/100);
        next.chapter=mogo_txt_chapter(s->index,target);
        uint32_t cs=s->index->items[next.chapter].source;
        uint32_t ce=next.chapter+1<s->index->count?s->index->items[next.chapter+1].source:s->index->total;
        unsigned local=ce>cs?(unsigned)((uint64_t)(target-cs)*100/(ce-cs)):0;
        mogo_result_t e=mogo_read_source(s,path,&next);
        if (e!=MOGO_OK) return e;
        if (!mogo_seek_percent(s,path,local,&next.offset)) next.offset=0;
    } else {
        mogo_page_source_t whole=*s;
        whole.start=s->index?s->index->bom:0;
        whole.end=s->source_size;
        if (!mogo_seek_percent(&whole,path,percent,&next.offset)) return MOGO_ERR_IO;
        if (s->index) {
            mogo_result_t e=mogo_read_source(s,path,&next);
            if (e!=MOGO_OK) return e;
        }
    }
    *pos=next;
    return MOGO_OK;
}
