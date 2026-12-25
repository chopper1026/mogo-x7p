// SPDX-License-Identifier: GPL-3.0-only
/* X7P precise card index and readable exports. Only the index is authoritative.
 * A published index carries the last export fingerprint to resume interrupted
 * writes without overwriting a different book or a manually edited export. */
#include "highlights.h"
#include "book/reader_selection.h"
#include "mogo_memory.h"
#include "storage_file.h"
#include "system_reset_guard.h"
#include "system_time.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>
#include <unistd.h>

enum { HL_MAGIC=0x394c4858, LIMIT=4*1024*1024, EXPORT_LIMIT=8*1024*1024 };
static size_t clip(char *dst,size_t cap,const char *src) {
    size_t n=src?strlen(src):0;
    if (n>=cap) {
        n=cap-1;
        while (n && (src[n]&0xc0)==0x80) --n;
    }
    if (n) memcpy(dst,src,n);
    dst[n]=0;
    return n;
}
static int status(const char *path) {
    struct stat st;
    if (stat(path,&st)) return (errno==ENOENT || errno==-ENOENT)?0:-1;
    if (!S_ISREG(st.st_mode) || st.st_size<0 || st.st_size>EXPORT_LIMIT) return -1;
    return st.st_size?(int)st.st_size:-1;
}
static bool load_bytes(const char *path,void *p,size_t n) {
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    bool ok=fread(p,1,n,f)==n && fgetc(f)==EOF && !ferror(f);
    return fclose(f)==0 && ok;
}
static uint32_t digest(hl_index_t *p) {
    uint32_t crc=p->crc;
    p->crc=0;
    uint32_t actual=storage_crc32(p,p->size);
    p->crc=crc;
    return actual;
}
static bool next_text(const hl_index_t *p,size_t *at,uint32_t offset,size_t max,bool required) {
    if (*at!=offset || offset>=p->size) return false;
    const char *str=hl_text(p,offset);
    size_t n=strnlen(str,p->size-offset);
    if (n>max || n==p->size-offset || (n?!reader_selection_utf8(str,n):required)) return false;
    *at+=n+1;
    return true;
}
static bool valid(hl_index_t *p,unsigned bytes,const reading_owner_t *owner) {
    if (p->magic!=HL_MAGIC || p->version!=1 || p->size!=bytes || p->slot>999 || p->synced>1 ||
        p->previous_size>EXPORT_LIMIT || p->crc!=digest(p) ||
        memcmp(&p->owner,owner,sizeof *owner) ||
        p->count>(bytes-sizeof *p)/sizeof(hl_entry_t)) return false;
    size_t at=sizeof *p+p->count*sizeof(hl_entry_t);
    for (unsigned i=0;i<p->count;i++) {
        hl_entry_t *e=p->entries+i;
        if (e->start>=e->end || e->end>INT32_MAX || e->chapter>=UINT16_MAX ||
            !memchr(e->title,0,sizeof e->title) || !memchr(e->date,0,sizeof e->date) ||
            !next_text(p,&at,e->quote,HL_QUOTE,true) || !next_text(p,&at,e->note,HL_NOTE,false)) return false;
        if (i && (e[-1].chapter>e->chapter ||
            (e[-1].chapter==e->chapter && e[-1].end>e->start))) return false;
    }
    return at==bytes;
}
static bool unchanged(const highlights_t *h) {
    if (h->error || !storage_file_recover(h->path)) return false;
    int n=status(h->path);
    if (!h->index) return n==0;
    if (n!=(int)h->index->size) return false;
    void *bytes=mogo_alloc(n);
    bool ok=bytes && load_bytes(h->path,bytes,n) && !memcmp(bytes,h->index,n);
    mogo_free(bytes);
    return ok;
}
static char *render(const hl_index_t *p,const char *title,unsigned *len) {
    *len=0;
    if (!p || !p->count) return NULL;
    size_t cap=p->size+(size_t)p->count*144+256;
    if (cap>EXPORT_LIMIT) return NULL;
    char *buf=mogo_alloc(cap);
    if (!buf) return NULL;
    int n=snprintf(buf,cap,"《%s》\n共 %u 条划线\n",title,(unsigned)p->count);
    if (n<0 || (size_t)n>=cap) goto fail;
    size_t at=n;
    for (unsigned i=0;i<p->count;i++) {
        const hl_entry_t *e=p->entries+i;
        const char *note=hl_text(p,e->note);
        n=snprintf(buf+at,cap-at,"\n────────────────────────────────\n%s%s%s%s%s\n%s%s%s",
            e->title,*e->title && *e->date?" · ":"",e->date,*e->title || *e->date?"\n\n":"",
            hl_text(p,e->quote),*note?"\n注释：":"",note,*note?"\n":"");
        if (n<0 || (size_t)n>=cap-at) goto fail;
        at+=(size_t)n;
    }
    *len=(unsigned)at;
    return buf;
fail:
    mogo_free(buf);
    return NULL;
}
static void output_path(highlights_t *h,unsigned slot) {
    char stem[128];
    clip(stem,sizeof stem,h->title);
    for (char *s=stem;*s;s++)
        if ((unsigned char)*s<32 || strchr("\\/:*?\"<>|~",*s)) *s='_';
    if (slot) snprintf(h->output,sizeof h->output,"%s/%s-X7P-%u.txt",h->folder,stem,slot);
    else snprintf(h->output,sizeof h->output,"%s/%s.txt",h->folder,stem);
}
// The factory replace routine owns .tmp and .old. Do not claim these names
// next to a user file when choosing a new export path.
static bool sidecars_free(const char *path) {
    char side[340];
    snprintf(side,sizeof side,"%s.tmp",path);
    if (status(side)) return false;
    snprintf(side,sizeof side,"%s.old",path);
    return !status(side);
}
static bool bind_output(highlights_t *h,hl_index_t *next) {
    const hl_index_t *old=h->index;
    if (old && old->count) {
        output_path(h,old->slot);
        int n=status(h->output);
        if (!n && sidecars_free(h->output)) { next->slot=old->slot; return true; }
        if (n<0) return false;
        if (n) {
            unsigned len;
            char *expected=render(old,h->title,&len);
            if (!expected) return false;
            char *copy=mogo_alloc(n);
            bool ok=copy && load_bytes(h->output,copy,n);
            bool match=ok && (unsigned)n==len && !memcmp(copy,expected,len);
            mogo_free(expected);
            if (match && sidecars_free(h->output)) {
                next->slot=old->slot;
                next->previous_size=n;
                next->previous_crc=storage_crc32(copy,n);
            } else match=false;
            mogo_free(copy);
            if (!ok || match) return ok;
        }
    }
    for (unsigned slot=0;slot<=999;slot++) {
        output_path(h,slot);
        if (!status(h->output) && sidecars_free(h->output)) { next->slot=slot; return true; }
    }
    return false;
}
static bool publish_txt(highlights_t *h,const reading_state_t *book) {
    hl_index_t *p=h->index;
    if (!p || !reading_same_source(book)) return false;
    if (!p->count && !p->previous_size) return true;
    output_path(h,p->slot);
    if (!storage_file_recover(h->output)) return false;
    int n=status(h->output);
    if (n<0) return false;
    unsigned len;
    char *desired=render(p,h->title,&len);
    if (p->count && !desired) return false;
    bool done=!n && !len;
    bool owned=!n;
    if (n && ((unsigned)n==len || (unsigned)n==p->previous_size)) {
        void *old=mogo_alloc(n);
        if (old && load_bytes(h->output,old,n)) {
            done=(unsigned)n==len && !memcmp(old,desired,len);
            owned=(unsigned)n==p->previous_size && storage_crc32(old,n)==p->previous_crc;
        }
        mogo_free(old);
    }
    if (!done && owned && sidecars_free(h->output) && reading_same_source(book) &&
        system_reset_write_allowed() && !storage_file_writers(h->output)) {
        done=len?storage_file_replace_session(h->output,desired,len,book->session):unlink(h->output)==0;
    }
    mogo_free(desired);
    return done;
}
// Reopen a completed snapshot without touching the public folder. This is
// important when a user restores an older TXT, even an exact prior export.
// If the final acknowledgement is interrupted, retry the same publication.
static bool sync_txt(highlights_t *h,const reading_state_t *book) {
    hl_index_t *p=h->index;
    output_path(h,p->slot);
    if (p->synced) return true;
    if (!publish_txt(h,book) || !reading_same_source(book)) return false;
    uint32_t previous=p->crc;
    p->synced=1;
    p->crc=digest(p);
    if (storage_file_replace_session(h->path,p,p->size,book->session)) return true;
    p->synced=0;
    p->crc=previous;
    return false;
}
bool hl_retry(highlights_t *h,const reading_state_t *book) {
    if (!h->pending) return true;
    if (reading_verify_source(book) && unchanged(h)) h->pending=!sync_txt(h,book);
    return !h->pending;
}
void hl_close(highlights_t *h) {
    hl_end_select(h);
    mogo_free(h->index);
    *h=(highlights_t){0};
}
void hl_open(highlights_t *h,const reading_state_t *book,const char *root) {
    hl_close(h);
    const reading_owner_t *o=&book->progress.owner;
    const char *base=strrchr(o->path,'/');
    clip(h->title,sizeof h->title,base?base+1:o->path);
    char *dot=strrchr(h->title,'.');
    if (dot && dot!=h->title) *dot=0;
    h->error=true;
    int n=snprintf(h->folder,sizeof h->folder,"%s/highlights",root);
    if (n<=0 || n>=(int)sizeof h->folder) return;
    n=snprintf(h->path,sizeof h->path,"%s/.mogo-x7p/highlights/%08lx-%08lx.bin",root,
        (unsigned long)storage_crc32(o->path,strlen(o->path)),(unsigned long)storage_crc32(o,sizeof *o));
    if (n<=0 || n>=(int)sizeof h->path || !reading_same_source(book) || !storage_file_recover(h->path)) return;
    int bytes=status(h->path);
    if (!bytes) { h->error=false; return; }
    if (bytes<(int)sizeof(hl_index_t) || bytes>LIMIT) return;
    hl_index_t *p=mogo_alloc(bytes);
    if (!p || !load_bytes(h->path,p,bytes) || !valid(p,bytes,o)) { mogo_free(p); return; }
    h->index=p;
    h->error=false;
    h->pending=!sync_txt(h,book);
}

typedef struct {
    hl_entry_t e;
    char note[HL_NOTE+1],quote[HL_QUOTE+1];
} draft_t;
static bool overlaps(const hl_entry_t *e,const hl_entry_t *a) {
    return a && e->chapter==a->chapter && e->start<a->end && e->end>a->start;
}
static bool join(draft_t *d,const char *note) {
    if (!*note || !strcmp(d->note,note)) return true;
    size_t n=strlen(d->note),add=strlen(note);
    if (n+add+(n?1:0)>HL_NOTE || !reader_selection_utf8(note,add)) return false;
    if (n) d->note[n++]='\n';
    memcpy(d->note+n,note,add+1);
    return true;
}
static void push(hl_index_t *p,hl_entry_t e,const char *quote,const char *note) {
    size_t n=strlen(quote)+1;
    e.quote=p->size;
    memcpy((char *)p+p->size,quote,n);
    p->size+=n;
    n=strlen(note)+1;
    e.note=p->size;
    memcpy((char *)p+p->size,note,n);
    p->size+=n;
    p->entries[p->count++]=e;
}
static bool skip(const hl_entry_t *e,unsigned i,int replacing,const draft_t *d) {
    return (int)i==replacing || (d && overlaps(e,&d->e));
}
static bool commit(highlights_t *h,const reading_state_t *book,draft_t *d,int replacing,unsigned *saved) {
    if ((h->selection && replacing!=-2) || !reading_verify_source(book) || !unchanged(h)) return false;
    hl_index_t *old=h->index;
    unsigned count=d?1:0,chosen=0;
    size_t size=sizeof(hl_index_t)+(d?strlen(d->quote)+strlen(d->note)+2:0);
    for (unsigned i=0;i<hl_count(h);i++) {
        const hl_entry_t *e=old->entries+i;
        if ((replacing==-2 && h->selection[i]) || skip(e,i,replacing,d)) continue;
        ++count;
        size+=strlen(hl_text(old,e->quote))+strlen(hl_text(old,e->note))+2;
    }
    size+=count*sizeof(hl_entry_t);
    if (size>LIMIT) return false;
    hl_index_t *p=mogo_calloc(1,size);
    if (!p) return false;
    p->magic=HL_MAGIC;
    p->version=1;
    p->owner=book->progress.owner;
    p->size=sizeof *p+count*sizeof(hl_entry_t);
    bool inserted=false;
    for (unsigned i=0;i<hl_count(h);i++) {
        const hl_entry_t *e=old->entries+i;
        if ((replacing==-2 && h->selection[i]) || skip(e,i,replacing,d)) continue;
        if (d && !inserted && (d->e.chapter<e->chapter ||
            (d->e.chapter==e->chapter && d->e.start<e->start))) {
            chosen=p->count;
            push(p,d->e,d->quote,d->note);
            inserted=true;
        }
        push(p,*e,hl_text(old,e->quote),hl_text(old,e->note));
    }
    if (d && !inserted) {
        chosen=p->count;
        push(p,d->e,d->quote,d->note);
    }
    if (p->size!=size || p->count!=count || !bind_output(h,p)) { mogo_free(p); return false; }
    p->crc=digest(p);
    if (!valid(p,size,&book->progress.owner) || !reading_same_source(book) ||
        !storage_file_replace_session(h->path,p,size,book->session)) {
        if (old) output_path(h,old->slot);
        mogo_free(p);
        return false;
    }
    mogo_free(old);
    h->index=p;
    h->pending=!sync_txt(h,book);
    if (saved) *saved=chosen;
    return true;
}
static bool decode(draft_t *d,const reading_state_t *book,const mogo_page_source_t *s) {
    unsigned first=d->e.start,bytes=d->e.end-first;
    if (bytes>4*HL_QUOTE || first<s->start || d->e.end>s->end) return false;
    unsigned char *buf=NULL;
    const unsigned char *raw;
    if (s->resident) {
        if (d->e.end>s->len) return false;
        raw=(const unsigned char *)s->bytes+first;
    } else {
        buf=mogo_alloc(bytes);
        if (!buf) return false;
        FILE *f=fopen(book->progress.owner.path,"rb");
        bool ok=f && !fseek(f,first,SEEK_SET) && fread(buf,1,bytes,f)==bytes;
        if (!f || fclose(f) || !ok) { mogo_free(buf); return false; }
        raw=buf;
    }
    size_t at=0,used=0;
    bool cr=false;
    while (at<bytes) {
        book_txt_unit_t u={0};
        size_t n=book_txt_decode(s->encoding,raw+at,bytes-at,&u);
        if (!n || n>bytes-at) goto fail;
        at+=n;
        if (cr && u.cp=='\n') { cr=false; continue; }
        cr=u.cp=='\r';
        char data[8];
        size_t len=book_txt_utf8_encode(cr?'\n':u.cp,data);
        if (u.extra) len+=book_txt_utf8_encode(u.extra,data+len);
        if (used+len>HL_QUOTE) goto fail;
        memcpy(d->quote+used,data,len);
        used+=len;
    }
    d->quote[used]=0;
    mogo_free(buf);
    return used!=0;
fail:
    mogo_free(buf);
    return false;
}
bool hl_change(highlights_t *h,const reading_state_t *book,const mogo_page_source_t *src,
               uint32_t chapter,uint32_t start,uint32_t end,int replacing,unsigned *saved) {
    if (h->error || chapter>=src->chapters || start>=end || replacing < -1 ||
        replacing>=(int)hl_count(h) || !reading_verify_source(book)) return false;
    draft_t *d=mogo_calloc(1,sizeof *d);
    if (!d) return false;
    d->e=(hl_entry_t){.chapter=chapter,.start=start,.end=end};
    clip(d->e.title,sizeof d->e.title,mogo_chapter_title(src,chapter));
    struct tm tm;
    if (system_time_get_local(&tm)) strftime(d->e.date,sizeof d->e.date,"%Y-%m-%d %H:%M",&tm);
    bool ok=true;
    for (unsigned i=0;i<hl_count(h);i++) {
        const hl_entry_t *e=h->index->entries+i;
        if ((int)i!=replacing && !overlaps(e,&d->e)) continue;
        if ((int)i!=replacing) {
            if (e->start<d->e.start) d->e.start=e->start;
            if (e->end>d->e.end) d->e.end=e->end;
        }
        if (!join(d,hl_text(h->index,e->note))) { ok=false; break; }
    }
    ok=ok && decode(d,book,src) && commit(h,book,d,replacing,saved);
    mogo_free(d);
    return ok;
}
bool hl_note(highlights_t *h,const reading_state_t *book,unsigned index,const char *note) {
    if (index>=hl_count(h) || !note) return false;
    draft_t *d=mogo_calloc(1,sizeof *d);
    if (!d) return false;
    d->e=h->index->entries[index];
    strcpy(d->quote,hl_text(h->index,d->e.quote));
    bool ok=join(d,note) && commit(h,book,d,index,NULL);
    mogo_free(d);
    return ok;
}
bool hl_remove(highlights_t *h,const reading_state_t *book,unsigned index) {
    return index<hl_count(h) && commit(h,book,NULL,index,NULL);
}

bool hl_begin_select(highlights_t *h) {
    if (h->selection || !hl_count(h)) return false;
    h->selection=mogo_calloc(hl_count(h),1);
    return h->selection!=NULL;
}
void hl_end_select(highlights_t *h) {
    mogo_free(h->selection);
    h->selection=NULL;
    h->selected=0;
}
void hl_select(highlights_t *h,unsigned first,unsigned count) {
    if (!h->selection || first>=hl_count(h)) return;
    if (count>hl_count(h)-first) count=hl_count(h)-first;
    bool all=true;
    for (unsigned i=first;i<first+count;i++) if (!h->selection[i]) all=false;
    for (unsigned i=first;i<first+count;i++) {
        if (h->selection[i]!=all) continue;
        h->selection[i]=!all;
        if (all) --h->selected;
        else ++h->selected;
    }
}
bool hl_remove_selected(highlights_t *h,const reading_state_t *book) {
    if (!h->selection || !h->selected || !commit(h,book,NULL,-2,NULL)) return false;
    hl_end_select(h);
    return true;
}
