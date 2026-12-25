// SPDX-License-Identifier: Apache-2.0
// Sentence scoring and exclusions adapted from upstream main/book/book_excerpt.c.
#include "dashboard_excerpt.h"
#include "reader_engine/re_utf8_scalar.h"
#include "storage_file.h"
#include <stdio.h>
#include <stddef.h>
#include <errno.h>
#include <string.h>
#include <sys/stat.h>

#define QUOTE_MAGIC 0x3151584dU

static uint32_t hash_bytes(const void *data, size_t len) {
    const uint8_t *bytes = data;
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < len; ++i) hash = (hash ^ bytes[i]) * 16777619u;
    return hash;
}

static uint32_t checksum(const char *text) { return hash_bytes(text, strlen(text)); }

static bool terminator(uint32_t cp) {
    return cp == 0x3002 || cp == 0xff01 || cp == 0xff1f || cp == '!' || cp == '?';
}

static bool contains_ascii(const char *text, const char *needle) {
    for (; *text; ++text) {
        size_t i = 0;
        while (needle[i] && text[i]) {
            unsigned c = (uint8_t)text[i];
            if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            if (c != (unsigned char)needle[i]) break;
            ++i;
        }
        if (!needle[i]) return true;
    }
    return false;
}

static bool usable(const char *text,const uint32_t *history) {
    const char *const notices[] = {"版权", "著作权", "仅供", "禁止转载", "copyright",
                                  "all rights reserved", "isbn", "http://", "https://", "www."};
    for (size_t i = 0; i < sizeof(notices) / sizeof(notices[0]); ++i)
        if (strstr(text, notices[i]) || contains_ascii(text, notices[i])) return false;
    uint32_t hash = checksum(text);
    for (unsigned i = 0; i < EXCERPT_HISTORY; ++i) if (history[i] == hash) return false;
    return true;
}

static void reset_fragment(dash_excerpt_t *s,bool boundary) {
    s->boundary=boundary;
    s->used=s->chars=s->units=0;
}

// Retain just an eligible trailing fragment across adjacent confirmed pages.
// The layout map includes hard line breaks, but not soft wrapping.
static void select_sentence(dash_excerpt_t *s,const char *text,size_t len,bool eligible) {
    unsigned best=0;
    dash_quote_t *v=&s->value;
    char choice[BOOK_EXCERPT_CAP];
    for (size_t i=0;i<len;) {
        uint32_t cp;
        size_t n=re_utf8_read_scalar(text+i,len-i,&cp);
        if (!n || !cp) { reset_fragment(s,false); ++i; continue; }
        i+=n;
        if (cp=='\r' || cp=='\n') { reset_fragment(s,true); continue; }
        if (!s->chars && (cp<=32 || cp==0x3000 || cp==0x201c || cp==0x2018 || cp=='"' || cp=='\'')) continue;
        if (s->boundary) {
            s->units+=cp<128?1:2;
            if (s->units>100 || s->used+n>=sizeof s->fragment) reset_fragment(s,false);
            else {
                memcpy(s->fragment+s->used,text+i-n,n);
                s->used+=n;
                ++s->chars;
            }
        }
        if (!terminator(cp) && !(cp=='.' && (i==len || (uint8_t)text[i]<=32))) continue;
        if (eligible && s->boundary && s->chars>=8) {
            s->fragment[s->used]=0;
            unsigned score=s->units<=64?s->units:128-s->units;
            if (score>=best && usable(s->fragment,v->history)) {
                best=score;
                memcpy(choice,s->fragment,s->used+1);
            }
        }
        reset_fragment(s,true);
    }
    if (!best) return;
    memset(v->excerpt,0,sizeof v->excerpt);
    memcpy(v->excerpt,choice,strlen(choice));
    memmove(v->history+1,v->history,(EXCERPT_HISTORY-1)*sizeof v->history[0]);
    v->history[0]=checksum(choice);
    v->pages=0;
    s->dirty=true;
}

void dash_excerpt_observe(dash_excerpt_t *s,mogo_position_t pos,uint32_t end,unsigned pct,
                          const char *text,size_t len,bool start,bool opening,bool forward) {
    if (pos.offset>=end || pct>100) return;
    dash_quote_t *v=&s->value;
    bool same_chapter=pos.chapter==v->pos.chapter;
    bool overlap=same_chapter && pos.offset<v->end && end>v->pos.offset;
    bool advanced=forward && v->end && (pos.chapter>v->pos.chapter ||
        (same_chapter && pos.offset>=v->end));
    if (!advanced || !same_chapter || pos.offset!=v->end) reset_fragment(s,start);
    if (!overlap) {
        if (!advanced) v->pages=0;
        else if (v->pages<BOOK_EXCERPT_INTERVAL) ++v->pages;
    }
    if (!same_chapter || pos.offset!=v->pos.offset || end!=v->end || pct!=v->pct) s->dirty=true;
    v->pos=pos;
    v->end=end;
    v->pct=pct;
    select_sentence(s,text,len,(opening || advanced) &&
        (!*v->excerpt || (advanced && v->pages==BOOK_EXCERPT_INTERVAL)));
}

static bool same_book(const reading_owner_t *a,const reading_owner_t *b) {
    return a->bytes==b->bytes && a->sample==b->sample &&
        memchr(a->path,0,sizeof a->path) && !strcmp(a->path,b->path);
}
bool dash_excerpt_matches(const dash_excerpt_t *s,const reading_owner_t *o,uint32_t session) {
    return session==s->session && same_book(&s->value.owner,o);
}
static uint32_t quote_crc(const dash_quote_t *v) {
    size_t skip=offsetof(dash_quote_t,sequence);
    return storage_crc32((const uint8_t *)v+skip,sizeof *v-skip);
}
static bool cache_path(char path[128],const char *root,const reading_owner_t *owner,int slot) {
    int n=snprintf(path,128,"%s/.mogo-x7p/excerpts/%08lx-%08lx-%c.bin",root,
                   (unsigned long)checksum(owner->path),(unsigned long)owner->sample,'a'+slot);
    return n>0 && n<128;
}
// An unrelated or unreadable file is never an available replacement slot.
static bool read_slot(const char *path,const reading_owner_t *owner,dash_quote_t *out,bool *writable) {
    struct stat st;
    *writable=false;
    if (storage_file_writers(path) || !storage_file_recover(path)) return false;
    if (stat(path,&st)) {
        *writable=errno==ENOENT || errno==-ENOENT;
        return false;
    }
    if (!S_ISREG(st.st_mode) || st.st_size!=sizeof *out) return false;
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    bool ok=fread(out,1,sizeof *out,f)==sizeof *out && !ferror(f);
    if (fclose(f) || !ok || out->magic!=QUOTE_MAGIC || !same_book(&out->owner,owner)) return false;
    *writable=true;
    return out->crc==quote_crc(out) && out->end>out->pos.offset && out->pct<=100 &&
        out->pages<=BOOK_EXCERPT_INTERVAL && memchr(out->excerpt,0,sizeof out->excerpt) &&
        (!*out->excerpt || checksum(out->excerpt)==out->history[0]);
}

void dash_excerpt_load(dash_excerpt_t *s,const reading_owner_t *owner,uint32_t session,const char *root) {
    memset(s,0,sizeof *s);
    s->session=session;
    s->slot=-1;
    s->value.owner=*owner;
    s->value.magic=QUOTE_MAGIC;
    for (int slot=0;slot<2;slot++) {
        char path[128];
        dash_quote_t candidate;
        bool writable;
        if (!cache_path(path,root,owner,slot) || !read_slot(path,owner,&candidate,&writable)) continue;
        if (s->slot<0 || (int32_t)(candidate.sequence-s->value.sequence)>0) {
            s->value=candidate;
            s->slot=slot;
        }
    }
}

void dash_excerpt_flush(dash_excerpt_t *s,const reading_state_t *book,const char *root) {
    if (!s->dirty || !book->has_progress || book->dirty || !storage_card_io_available() ||
        !dash_excerpt_matches(s,&book->progress.owner,book->session) ||
        !reading_verify_source(book)) return;
    char path[128];
    int slot=s->slot==0?1:0;
    dash_quote_t *v=&s->value;
    if (!cache_path(path,root,&v->owner,slot)) return;
    char *end=strrchr(path,'/');
    *end=0;
    if (!storage_mkdirs(path)) return;
    *end='/';
    dash_quote_t disk;
    bool writable;
    if (read_slot(path,&v->owner,&disk,&writable) && (int32_t)(disk.sequence-v->sequence)>0) return;
    if (!writable) return;
    v->sequence++;
    v->crc=quote_crc(v);
    if (storage_file_replace_session(path,v,sizeof *v,s->session)) {
        s->slot=slot;
        s->dirty=false;
    } else v->sequence--;
}
