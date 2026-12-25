// SPDX-License-Identifier: GPL-3.0-only
// The X7P catalog publishes a generation
// of each changed month. A failed second rename cannot expose an unpaired month.
#include "journal_store.h"
#include "storage_file.h"
#include "mogo_memory.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define BASE "/.mogo-x7p/reading-stats"
#define CATALOG BASE "/state.bin"
typedef struct {
    uint32_t magic,crc,reserved,unused,count;
    journal_ref_t refs[];
} journal_header_t;
enum { MAGIC=0x314a3758, LIMIT=READING_STATS_INDEX_LIMIT+sizeof(journal_header_t)+
                            READING_STATS_MAX_MONTHS*sizeof(journal_ref_t) };
_Static_assert(sizeof(journal_ref_t)==12 && sizeof(journal_header_t)==20,"journal v1");

static bool online(const journal_store_t *s) {
    return s->root && storage_card_io_available() && storage_session_valid(STORAGE_SD,s->session);
}
static bool make_path(char name[128],const journal_store_t *s,const char *suffix) {
    int n=snprintf(name,128,"%s%s",s->root,suffix);
    return n>0 && n<128;
}
static bool missing(void) { return errno==ENOENT || errno==-ENOENT; }
static uint8_t *read_data(const journal_store_t *s,const char *suffix,size_t limit,size_t *size) {
    *size=SIZE_MAX;
    char name[128];
    if (!online(s) || !make_path(name,s,suffix) || storage_file_writers(name)) return NULL;
    if (!storage_file_recover(name)) return NULL;
    struct stat st;
    if (stat(name,&st)) {
        if (missing()) *size=0;
        return NULL;
    }
    if (!S_ISREG(st.st_mode) || st.st_size<=0 || (uint64_t)st.st_size>limit) return NULL;
    uint8_t *buf=mogo_alloc(st.st_size);
    if (!buf) return NULL;
    FILE *f=fopen(name,"rb");
    bool ok=f && fread(buf,1,st.st_size,f)==(size_t)st.st_size && !ferror(f);
    if (f && fclose(f)) ok=false;
    if (!ok) { mogo_free(buf); return NULL; }
    *size=st.st_size;
    return buf;
}
static bool write_data(const journal_store_t *s,const char *suffix,const void *data,size_t len) {
    char path[128];
    return online(s) && make_path(path,s,suffix) && !storage_file_writers(path) &&
           storage_file_replace_session(path,data,len,s->session);
}
static const journal_ref_t *find(const journal_store_t *s,uint32_t month) {
    for (unsigned i=0;i<s->count;i++) if (s->refs[i].month==month) return s->refs+i;
    return NULL;
}
static bool load_index(journal_store_t *s) {
    size_t n;
    uint8_t *buf=read_data(s,CATALOG,LIMIT,&n);
    if (buf) {
        const journal_header_t *h=(const journal_header_t *)buf;
        if (n<sizeof *h || h->magic!=MAGIC || h->count>READING_STATS_MAX_MONTHS ||
            h->reserved>1 || h->crc!=storage_crc32(buf+8,n-8)) goto bad;
        size_t skip=sizeof *h+h->count*sizeof(journal_ref_t);
        if (skip>=n || !reading_stats_index_decode(&s->model,buf+skip,n-skip)) goto bad;
        for (unsigned i=0;i<h->count;i++) {
            const journal_ref_t *r=h->refs+i;
            if (r->slot>1 || !reading_stats_has_month(&s->model,r->month) || find(s,r->month)) goto bad;
            s->refs[s->count++]=*r;
        }
        if (s->count!=s->model.month_count) goto bad;
        s->index_crc=storage_crc32(buf,n);
        s->published=true;
        mogo_free(buf);
        return true;
    }
    return n==0;
bad:
    mogo_free(buf);
    return false;
}

static bool current(const journal_store_t *s,const char *suffix,uint32_t crc,bool expected) {
    size_t n;
    uint8_t *data=read_data(s,suffix,LIMIT,&n);
    bool ok=expected?(data && storage_crc32(data,n)==crc):n==0;
    mogo_free(data);
    return ok;
}
static bool read_month(const journal_store_t *s,uint32_t ym,reading_stats_month_t *out) {
    reading_journal_date_t d;
    if (!reading_stats_month_info(ym,&d)) return false;
    if (!reading_stats_has_month(&s->model,ym)) {
        reading_stats_month_clear(out);
        out->month=ym;
        return true;
    }
    char suffix[80];
    const journal_ref_t *ref=find(s,ym);
    if (!ref) return false;
    snprintf(suffix,sizeof suffix,BASE "/m%06lu-%c.bin",(unsigned long)ym,'a'+ref->slot);
    size_t n;
    uint8_t *data=read_data(s,suffix,READING_JOURNAL_FILE_LIMIT,&n);
    reading_stats_month_t next={0};
    bool ok=data && ref->crc==storage_crc32(data,n) &&
            reading_stats_month_decode(&next,data,n) && next.month==ym;
    mogo_free(data);
    if (!ok) { reading_stats_month_clear(&next); return false; }
    reading_stats_month_clear(out);
    *out=next;
    return true;
}

static bool stage_bytes(const journal_store_t *s,uint32_t month,const uint8_t *data,size_t n,
                        uint32_t crc,journal_ref_t *out) {
    const journal_ref_t *old=find(s,month);
    char suffix[80];
    if (!n || n>READING_JOURNAL_FILE_LIMIT || !data) return false;
    journal_ref_t ref={.month=month,.slot=old?1-old->slot:0,.crc=crc};
    snprintf(suffix,sizeof suffix,BASE "/m%06lu-%c.bin",(unsigned long)month,'a'+ref.slot);
    size_t size;
    uint8_t *prev=read_data(s,suffix,READING_JOURNAL_FILE_LIMIT,&size);
    if (size) {
        // Only replace a previous private MGM1 generation of this same month.
        uint32_t id=0;
        if (prev && size>=24 && !memcmp(prev,"MGM1",4)) memcpy(&id,prev+12,4);
        mogo_free(prev);
        if (id!=month) return false;
    }
    if (!write_data(s,suffix,data,n)) return false;
    *out=ref;
    return true;
}
static bool stage(const journal_store_t *s,const reading_stats_month_t *m,journal_ref_t *out) {
    size_t n=reading_stats_month_encode(m,NULL,0);
    if (!n || n>READING_JOURNAL_FILE_LIMIT) return false;
    uint8_t *data=mogo_alloc(n);
    if (!data) return false;
    bool ok=reading_stats_month_encode(m,data,n)==n &&
            stage_bytes(s,m->month,data,n,storage_crc32(data,n),out);
    mogo_free(data);
    return ok;
}
static bool publish_index(journal_store_t *s,const journal_ref_t *staged,unsigned num,
                          const uint8_t *index_data,size_t n) {
    unsigned count=s->count;
    for (unsigned i=0;i<num;i++) if (!find(s,staged[i].month)) ++count;
    if (count>READING_STATS_MAX_MONTHS || !n || n>READING_STATS_INDEX_LIMIT) return false;
    size_t offset=sizeof(journal_header_t)+sizeof(journal_ref_t)*count;
    journal_header_t *h=mogo_alloc(offset+n);
    if (!h) return false;
    h->magic=MAGIC;
    h->reserved=h->unused=0;
    h->count=s->count;
    memcpy(h->refs,s->refs,s->count*sizeof(journal_ref_t));
    for (unsigned i=0;i<num;i++) {
        const journal_ref_t *old=find(s,staged[i].month);
        h->refs[old?(unsigned)(old-s->refs):h->count++]=staged[i];
    }
    uint8_t *data=(uint8_t *)h;
    memcpy(data+offset,index_data,n);
    h->crc=storage_crc32(data+8,offset+n-8);
    bool ok=write_data(s,CATALOG,data,offset+n);
    if (ok) {
        memcpy(s->refs,h->refs,count*sizeof(journal_ref_t));
        s->count=count;
        s->index_crc=storage_crc32(data,offset+n);
        s->published=true;
    }
    mogo_free(h);
    return ok;
}
static bool publish(journal_store_t *s) {
    char path[128];
    if (!make_path(path,s,BASE) || !storage_mkdirs(path) ||
        !current(s,CATALOG,s->index_crc,s->published)) return false;
    journal_ref_t staged[2];
    unsigned num=0;
    if (s->tail.month && !stage(s,&s->tail,&staged[num++])) return false;
    if (s->active_dirty && !stage(s,&s->model.active,&staged[num++])) return false;
    if (!num) return false;
    size_t n=reading_stats_index_encode(&s->model,NULL,0);
    if (!n || n>READING_STATS_INDEX_LIMIT) return false;
    uint8_t *index_data=mogo_alloc(n);
    if (!index_data) return false;
    bool ok=reading_stats_index_encode(&s->model,index_data,n)==n &&
            publish_index(s,staged,num,index_data,n);
    mogo_free(index_data);
    return ok;
}
bool journal_prepare(const journal_store_t *s,journal_prepared_t *out) {
    if (!s || !out) return false;
    memset(out,0,sizeof *out);
    if (!s->dirty || !s->active_dirty || !s->loaded || s->tail.month ||
        s->write_failed || s->error || !s->root || !s->model.active.month) return false;
    size_t mn=reading_stats_month_encode(&s->model.active,NULL,0);
    size_t in=reading_stats_index_encode(&s->model,NULL,0);
    if (!mn || mn>READING_JOURNAL_FILE_LIMIT || !in || in>READING_STATS_INDEX_LIMIT) return false;
    uint8_t *mdata=mogo_alloc(mn);
    uint8_t *idata=mogo_alloc(in);
    if (!mdata || !idata || reading_stats_month_encode(&s->model.active,mdata,mn)!=mn ||
        reading_stats_index_encode(&s->model,idata,in)!=in) {
        mogo_free(mdata);
        mogo_free(idata);
        return false;
    }
    out->root=s->root;
    out->session=s->session;
    out->index_crc=s->index_crc;
    out->month=s->model.active.month;
    out->month_crc=storage_crc32(mdata,mn);
    out->published=s->published;
    out->count=s->count;
    memcpy(out->refs,s->refs,s->count*sizeof(journal_ref_t));
    out->month_data=mdata;
    out->month_size=mn;
    out->index_data=idata;
    out->index_size=in;
    return true;
}
bool journal_commit_prepared(journal_prepared_t *p) {
    if (!p || !p->month_data || !p->index_data) return false;
    journal_store_t tmp={0};
    tmp.root=p->root;
    tmp.session=p->session;
    tmp.index_crc=p->index_crc;
    tmp.published=p->published;
    tmp.count=p->count;
    memcpy(tmp.refs,p->refs,p->count*sizeof(journal_ref_t));
    char path[128];
    journal_ref_t staged;
    if (!online(&tmp) || !make_path(path,&tmp,BASE) || !storage_mkdirs(path) ||
        !current(&tmp,CATALOG,tmp.index_crc,tmp.published) ||
        !stage_bytes(&tmp,p->month,p->month_data,p->month_size,p->month_crc,&staged) ||
        !publish_index(&tmp,&staged,1,p->index_data,p->index_size)) return false;
    memcpy(p->refs,tmp.refs,tmp.count*sizeof(journal_ref_t));
    p->count=tmp.count;
    p->index_crc=tmp.index_crc;
    p->published=tmp.published;
    return true;
}
void journal_prepared_clear(journal_prepared_t *p) {
    if (!p) return;
    mogo_free(p->month_data);
    mogo_free(p->index_data);
    memset(p,0,sizeof *p);
}
bool journal_flush(journal_store_t *s) {
    if (!s->dirty) return true;
    if (!s->loaded || !online(s) || !publish(s)) { s->write_failed=true; return false; }
    if (s->tail.month) {
        if (!s->viewed.month) s->viewed=s->tail;
        else reading_stats_month_clear(&s->tail);
        s->tail=(reading_stats_month_t){0};
    }
    s->dirty=s->active_dirty=s->write_failed=false;
    return true;
}

void journal_release(journal_store_t *s) {
    reading_stats_book_detail_clear(&s->detail);
    reading_stats_month_clear(&s->tail);
    reading_stats_month_clear(&s->viewed);
    reading_journal_clear(&s->model);
    memset(s,0,sizeof *s);
}

bool journal_sync(journal_store_t *s,const char *root,uint32_t session,int32_t day) {
    if (!storage_card_io_available() || !storage_session_valid(STORAGE_SD,session)) return false;
    if (s->root && s->session!=session) journal_release(s);
    if (!s->loaded) {
        journal_release(s);
        s->root=root;
        s->session=session;
        if (!load_index(s)) {
            journal_release(s);
            s->error=true;
            return false;
        }
        s->loaded=true;
    }
    reading_journal_date_t d;
    if (!reading_stats_date_from_serial(day,&d)) {
        s->today=(reading_journal_date_t){0};
        return false;
    }
    if (s->today.serial==day && !s->error) return true;
    uint32_t ym=d.year*100+d.month;
    if (s->model.active.month!=ym) {
        // A failed month-end write keeps both months in RAM. The next
        // successful index publication commits both, even after a clock rollback.
        journal_flush(s);
        bool revisit=s->tail.month==ym;
        reading_stats_month_t next={0};
        if (revisit) next=s->tail;
        else if ((s->active_dirty && s->tail.month) || !read_month(s,ym,&next)) {
            s->error=true;
            return false;
        }
        if (revisit) s->tail=(reading_stats_month_t){0};
        if (s->active_dirty) s->tail=s->model.active;
        else reading_stats_month_clear(&s->model.active);
        s->model.active=next;
        s->active_dirty=revisit;
        reading_stats_month_clear(&s->viewed);
        s->viewed.month=0;
    }
    reading_journal_sync(&s->model,&d);
    s->today=d;
    s->error=false;
    return true;
}
bool journal_record(journal_store_t *s,const reading_owner_t *o,const char *title,
                    unsigned chapter,uint32_t ms,unsigned turns,unsigned pct) {
    if (!s->loaded || !online(s) || !s->today.serial || s->error || (!ms && !turns)) return false;
    if (!reading_stats_record(&s->model,&s->today,o->path,title,o->bytes,chapter,ms,turns,pct)) {
        s->full=true;
        return false;
    }
    s->active_dirty=s->dirty=true;
    ++s->generation;
    return true;
}
const reading_stats_month_t *journal_month(const journal_store_t *s,uint32_t ym) {
    if (ym && s->tail.month==ym) return &s->tail;
    if (s->model.active.month==ym) return &s->model.active;
    return s->viewed.month==ym?&s->viewed:NULL;
}
bool journal_select(journal_store_t *s,uint32_t ym) {
    if (!s->loaded || !online(s)) return false;
    s->history_error=!journal_month(s,ym) && !read_month(s,ym,&s->viewed);
    return !s->history_error;
}
const char *journal_path(journal_store_t *s) {
    reading_stats_book_t *book=&s->detail.book;
    const char *path=book->path;
    struct stat st;
    const char *ext=strrchr(path,'.');
    bool readable=ext && (!strcasecmp(ext,".txt") || !strcasecmp(ext,".epub") ||
                          !strcasecmp(ext,".mobi") || !strcasecmp(ext,".azw3"));
    s->detail.file_exists=readable && s->detail.valid && online(s) && reading_valid_path(path,s->root) &&
        !storage_file_writers(path) && reading_journal_book_id(path,book->file_size)==book->book &&
        !stat(path,&st) && S_ISREG(st.st_mode) && st.st_size>0 && (uint64_t)st.st_size==book->file_size;
    return s->detail.file_exists?path:NULL;
}
bool journal_detail(journal_store_t *s,uint64_t id) {
    const reading_stats_book_t *b=reading_stats_find_book(&s->model,id);
    if (!b || !online(s)) return false;
    reading_stats_book_detail_clear(&s->detail);
    s->detail.book=*b;
    s->history_error=false;
    // Only load months within the selected book’s recorded span.
    reading_journal_date_t start,last;
    bool range=b->first_day<=b->last_day && reading_stats_date_from_serial(b->first_day,&start) &&
               reading_stats_date_from_serial(b->last_day,&last);
    for (unsigned i=0;i<s->model.month_count;i++) {
        uint32_t ym=s->model.months[i];
        if (range && (ym<(uint32_t)(start.year*100+start.month) ||
                      ym>(uint32_t)(last.year*100+last.month))) continue;
        reading_stats_month_t temp={0};
        const reading_stats_month_t *m=journal_month(s,ym);
        if (!m && read_month(s,ym,&temp)) m=&temp;
        if (!m || !reading_stats_book_detail_append_month(&s->detail,m,id)) s->history_error=true;
        reading_stats_month_clear(&temp);
        if (s->history_error) {
            reading_stats_book_detail_clear(&s->detail);
            return false;
        }
    }
    s->detail.valid=true;
    journal_path(s);
    return true;
}
