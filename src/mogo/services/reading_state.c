// SPDX-License-Identifier: GPL-3.0-only
/* Internal checkpoints and card-local, variable-length bookmark snapshots. */
#include "../book_trace.h"
#include "reading_state.h"
#include "storage_file.h"
#include "mogo_memory.h"
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { PROGRESS_ID=0x3850474d, MARKS_ID=0x384b4d58, LEGACY_ID=0x3150474d };
_Static_assert(sizeof(mogo_position_t)==8 && sizeof(reading_legacy_t)==6728,"legacy recent.bin layout");

bool reading_valid_path(const char *path,const char *root) {
    if (!path || !root || strnlen(path,STORAGE_PATH_MAX)==STORAGE_PATH_MAX) return false;
    size_t n=strlen(root);
    if (strncmp(path,root,n) || path[n]!='/' || !path[n+1] || strchr(path,'\\')) return false;
    for (const char *at=path+n+1;;) {
        const char *slash=strchr(at,'/');
        size_t k=slash?(size_t)(slash-at):strlen(at);
        if (!k || (k==1 && *at=='.') || (k==2 && !memcmp(at,"..",2))) return false;
        if (!slash) return true;
        at=slash+1;
    }
}

bool reading_legacy_load(const char *root,reading_legacy_t *old) {
    char file[128];
    int n=snprintf(file,sizeof file,"%s/recent.bin",root);
    if (n<=0 || n>=(int)sizeof file ||
        !storage_record_load(file,LEGACY_ID,2,old,sizeof *old) || old->size>2 || old->dark>1) return false;
    for (unsigned i=0;i<READING_RECENT;i++) {
        const reading_legacy_book_t *item=&old->books[i];
        if (!memchr(item->path,0,sizeof item->path) || item->depth>READING_HISTORY ||
            item->marked>READING_LEGACY_MARKS) return false;
    }
    return true;
}

static int file_status(const char *path,struct stat *st) {
    if (!storage_file_recover(path)) return -1;
    if (!stat(path,st)) return S_ISREG(st->st_mode)?1:-1;
    return errno==ENOENT || errno==-ENOENT?0:-1;
}

static uint64_t hash(const char *path) {
    uint64_t value=UINT64_C(14695981039346656037);
    for (const unsigned char *p=(const unsigned char *)path;*p;p++)
        value=(value^*p)*UINT64_C(1099511628211);
    return value;
}

/* Preserve path ownership, and distinguish equal-size editions even when
 * FAT timestamps have been rounded or changed during a copy. */
bool reading_identify(const char *path,reading_owner_t *out,int64_t *modified) {
    if (!path || !out || !modified || strnlen(path,sizeof out->path)==sizeof out->path) return false;
    struct stat st;
    if (stat(path,&st) || !S_ISREG(st.st_mode) || st.st_size<=0 || (uint64_t)st.st_size>INT32_MAX) return false;
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    size_t n=st.st_size<4096?(size_t)st.st_size:4096;
    unsigned char *buf=mogo_alloc(n);
    bool ok=buf!=NULL;
    uint32_t crc[3]={0};
    for (unsigned i=0;ok && i<3;i++) {
        long start=(long)((st.st_size-n)*i/2);
        ok=!fseek(f,start,SEEK_SET) && fread(buf,1,n,f)==n;
        if (ok) crc[i]=storage_crc32(buf,n);
        if (n==(size_t)st.st_size) break;
    }
    mogo_free(buf);
    if (fclose(f) || !ok) return false;
    strcpy(out->path,path);
    out->bytes=(uint32_t)st.st_size;
    out->sample=storage_crc32(crc,sizeof crc);
    *modified=st.st_mtime;
    return true;
}

static bool same_owner(const reading_owner_t *a,const reading_owner_t *b) {
    return memchr(a->path,0,sizeof a->path) && !strcmp(a->path,b->path) &&
           a->bytes==b->bytes && a->sample==b->sample;
}

bool reading_same_source(const reading_state_t *s) {
    if (!s || !storage_card_io_available() || !storage_session_valid(STORAGE_SD,s->session)) return false;
    struct stat st;
    return !stat(s->progress.owner.path,&st) && st.st_size==s->progress.owner.bytes &&
           st.st_mtime==s->modified;
}

static size_t marks_size(size_t count) {
    return count>(INT32_MAX-sizeof(reading_marks_t))/sizeof(mogo_position_t)?0:
           sizeof(reading_marks_t)+count*sizeof(mogo_position_t);
}
static uint32_t marks_crc(reading_marks_t *m) {
    uint32_t saved=m->crc;
    m->crc=0;
    uint32_t result=storage_crc32(m,marks_size(m->count));
    m->crc=saved;
    return result;
}

static reading_marks_t *new_marks(const reading_state_t *s,unsigned count) {
    size_t bytes=marks_size(count);
    reading_marks_t *m=bytes?mogo_alloc(bytes):NULL;
    if (m) *m=(reading_marks_t){.magic=MARKS_ID,.version=1,.count=count,.owner=s->progress.owner};
    return m;
}

/* Empty, unreadable and corrupt records are different states. A failed
 * validation must never turn into permission to overwrite a card file. */
static bool read_marks(const reading_state_t *s,reading_marks_t **out) {
    *out=NULL;
    struct stat st;
    int present=file_status(s->marks_file,&st);
    if (!present) return true;
    if (present<0 || st.st_size<(long)sizeof(reading_marks_t) || st.st_size>INT32_MAX) return false;
    FILE *f=fopen(s->marks_file,"rb");
    if (!f) return false;
    reading_marks_t header,*m=NULL;
    bool ok=fread(&header,1,sizeof header,f)==sizeof header && header.magic==MARKS_ID &&
        header.version==1 && marks_size(header.count)==(size_t)st.st_size &&
        same_owner(&header.owner,&s->progress.owner);
    if (ok) {
        m=new_marks(s,header.count);
        ok=m && fread(m->items,sizeof(*m->items),header.count,f)==header.count && !ferror(f);
        if (ok) {
            m->crc=header.crc;
            ok=marks_crc(m)==header.crc;
        }
    }
    if (fclose(f) || !ok) { mogo_free(m); return false; }
    *out=m;
    return true;
}
bool reading_verify_source(const reading_state_t *s) {
    reading_owner_t check={0};
    int64_t modified;
    return reading_same_source(s) && reading_identify(s->progress.owner.path,&check,&modified) &&
        same_owner(&check,&s->progress.owner) && modified==s->modified;
}
static bool publish(reading_state_t *s,reading_marks_t *next) {
    if (!next || s->marks_error || !reading_verify_source(s)) return false;
    reading_marks_t *on_disk=NULL;
    if (!read_marks(s,&on_disk)) return false;
    bool current=(s->marks_pending || !s->marks)?!on_disk:
        on_disk && on_disk->crc==s->marks->crc && on_disk->count==s->marks->count;
    mogo_free(on_disk);
    if (!current) return false;
    next->crc=marks_crc(next);
    if (!storage_file_replace_session(s->marks_file,next,marks_size(next->count),s->session)) return false;
    if (s->marks!=next) mogo_free(s->marks);
    s->marks=next;
    if (s->progress.legacy_marks) { s->progress.legacy_marks=0; s->dirty=true; }
    s->marks_pending=false;
    return true;
}

static void import_legacy(reading_state_t *s,const char *internal) {
    reading_legacy_t *old=mogo_alloc(sizeof *old);
    if (!old) { s->progress_error=true; return; }
    if (reading_legacy_load(internal,old)) for (unsigned i=0;i<READING_RECENT;i++) {
        const reading_legacy_book_t *r=old->books+i;
        if (strcmp(r->path,s->progress.owner.path)) continue;
        if (!s->has_progress) {
            s->progress.pos=r->pos;
            s->progress.depth=r->depth;
            memcpy(s->progress.history,r->history,r->depth*sizeof(*r->history));
        }
        s->progress.legacy_marks=r->marked && !s->marks;
        if (r->marked && !s->marks && !s->marks_error) {
            s->marks=new_marks(s,r->marked);
            if (s->marks) {
                for (unsigned j=0;j<r->marked;j++) s->marks->items[j]=r->marks[r->marked-j-1];
                s->marks_pending=true;
            } else s->marks_error=true;
        }
        break;
    }
    mogo_free(old);
}

static bool progress_load(reading_state_t *s,const char *root,uint64_t id) {
    const reading_owner_t *owner=&s->progress.owner;
    reading_progress_t disk;
    for (unsigned variant=0;variant<2;variant++) {
        int n=snprintf(s->progress_file,sizeof s->progress_file,"%s/progress/%08lx%08lx-%08lx.bin",
            root,(unsigned long)(id>>32),(unsigned long)(uint32_t)id,
            (unsigned long)(variant?storage_crc32(owner,sizeof *owner):0));
        if (n<0 || n>=(int)sizeof s->progress_file) return false;
        struct stat st;
        int present=file_status(s->progress_file,&st);
        if (!present) return true;
        if (present<0 || !storage_record_load(s->progress_file,PROGRESS_ID,1,&disk,sizeof disk) ||
            disk.depth>READING_HISTORY || (disk.reserved && !reading_progress_has_pct(&disk)) ||
            disk.legacy_marks>1 || !memchr(disk.owner.path,0,sizeof disk.owner.path) ||
            strcmp(disk.owner.path,owner->path)) return false;
        if (same_owner(&disk.owner,owner)) {
            s->progress=disk;
            s->has_progress=true;
            return true;
        }
        s->modified_book=true;
    }
    return false;
}

reading_state_t *reading_state_open(const char *path,const char *internal,const char *card,uint32_t session) {
    if (!reading_valid_path(path,card) || !storage_session_valid(STORAGE_SD,session)) return NULL;
    reading_state_t *s=mogo_calloc(1,sizeof *s);
    if (!s) return NULL;
    s->session=session;
    book_start(IDENTIFY);
    if (!reading_identify(path,&s->progress.owner,&s->modified)) { reading_state_release(s); return NULL; }
    book_stop(IDENTIFY);
    book_start(PROGRESS);
    uint64_t id=hash(path);
    s->progress_error=!storage_available(STORAGE_FLASH) || !progress_load(s,internal,id);
    book_stop(PROGRESS);
    book_start(MARKS);
    int n=snprintf(s->marks_file,sizeof s->marks_file,"%s/.mogo-x7p/bookmarks/%08lx%08lx-%08lx.bin",
        card,(unsigned long)(id>>32),(unsigned long)(uint32_t)id,
        (unsigned long)storage_crc32(&s->progress.owner,sizeof s->progress.owner));
    s->marks_error=n<=0 || n>=(int)sizeof s->marks_file || !read_marks(s,&s->marks);
    if (!s->progress_error && !s->modified_book && (!s->has_progress || s->progress.legacy_marks))
        import_legacy(s,internal);
    book_stop(MARKS);
    return s;
}

void reading_state_release(reading_state_t *s) {
    if (s) { reading_cancel_edit(s); mogo_free(s->marks); mogo_free(s); }
}

static bool bind_position(const mogo_page_source_t *source,mogo_position_t *p) {
    if (source->index) {
        if (p->offset>=source->source_size) return false;
        if (p->offset<source->index->bom) p->offset=source->index->bom;
        p->chapter=mogo_txt_chapter(source->index,p->offset);
    }
    return p->chapter<source->chapters && (source->epub || p->offset<source->source_size);
}
void reading_bind(reading_state_t *s,const mogo_page_source_t *source) {
    for (unsigned i=0;i<s->progress.depth;i++)
        if (!bind_position(source,&s->progress.history[i])) { s->progress.depth=0; break; }
    if (!s->marks) return;
    for (unsigned i=0;i<s->marks->count;i++) {
        if (!bind_position(source,s->marks->items+i)) {
            s->marks_error=true;
            mogo_free(s->marks);
            s->marks=NULL;
            s->marks_pending=false;
            return;
        }
    }
}

bool reading_flush(reading_state_t *s,uint32_t now) {
    if (!s) return true;
    s->attempt=now;
    // An unavailable or read-only card must not block internal checkpoints.
    // Keep the import flag until the TF snapshot has actually been published.
    if (s->marks_pending) {
        s->marks_attempt=now;
        (void)publish(s,s->marks);
    }
    if (!s->dirty) return true;
    if (s->progress_error || !storage_available(STORAGE_FLASH)) return false;
    struct stat st;
    int status=file_status(s->progress_file,&st);
    if (status!=(int)s->has_progress) return false;
    if (status) {
        reading_progress_t current;
        if (!storage_record_load(s->progress_file,PROGRESS_ID,1,&current,sizeof current) ||
            !same_owner(&current.owner,&s->progress.owner)) return false;
    }
    if (!storage_record_save(s->progress_file,PROGRESS_ID,1,&s->progress,sizeof s->progress)) return false;
    s->pending_turns=0;
    s->dirty=false;
    s->has_progress=true;
    s->elapsed_dirty=0;
    return true;
}
void reading_tick(reading_state_t *s,uint32_t now,bool body,bool activity) {
    if (!s) return;
    if (activity) s->activity=now;
    uint32_t elapsed=now-s->last_tick;
    if (s->ticking && body && elapsed<=5000 && now-s->activity<=300000) {
        s->progress.read_ms+=elapsed;
        s->elapsed_dirty+=elapsed;
        if (elapsed) s->dirty=true;
    }
    s->last_tick=now;
    s->ticking=body;
}
unsigned reading_mark_count(const reading_state_t *s) { return s && s->marks?s->marks->count:0; }

static bool on_page(mogo_position_t m,mogo_position_t pos,uint32_t end) {
    return m.chapter==pos.chapter && m.offset>=pos.offset && m.offset<end;
}
bool reading_marked(const reading_state_t *s,mogo_position_t pos,uint32_t end) {
    for (unsigned i=0;i<reading_mark_count(s);i++)
        if (on_page(s->marks->items[i],pos,end)) return true;
    return false;
}
bool reading_toggle(reading_state_t *s,mogo_position_t pos,uint32_t end) {
    if (!s || end<=pos.offset || s->marks_error || s->selected) return false;
    unsigned count=reading_mark_count(s),drop=0;
    for (unsigned i=0;i<count;i++) drop+=on_page(s->marks->items[i],pos,end);
    reading_marks_t *next=new_marks(s,drop?count-drop:count+1);
    if (!next) return false;
    // Newest first, independent of RTC corrections. Reflow can merge pages:
    // toggling off removes every anchor on this page and no others.
    unsigned j=0;
    if (!drop) next->items[j++]=pos;
    for (unsigned i=0;i<count;i++) {
        mogo_position_t m=s->marks->items[i];
        if (!on_page(m,pos,end)) next->items[j++]=m;
    }
    if (publish(s,next)) return true;
    mogo_free(next);
    return false;
}
bool reading_edit(reading_state_t *s) {
    if (!reading_mark_count(s) || s->marks_error || s->selected) return false;
    s->selected=mogo_calloc((s->marks->count+7u)/8u,1);
    s->selected_count=0;
    return s->selected!=NULL;
}
void reading_cancel_edit(reading_state_t *s) {
    if (!s) return;
    mogo_free(s->selected);
    s->selected=NULL;
    s->selected_count=0;
}
bool reading_selected(const reading_state_t *s,unsigned i) {
    return i<reading_mark_count(s) && s->selected && (s->selected[i/8]&(1u<<(i%8)));
}
void reading_select(reading_state_t *s,unsigned first,unsigned count) {
    if (first>=reading_mark_count(s) || !s->selected) return;
    if (count>s->marks->count-first) count=s->marks->count-first;
    bool all=true;
    for (unsigned i=first;i<first+count;i++) all&=reading_selected(s,i);
    for (unsigned i=first;i<first+count;i++) {
        if (reading_selected(s,i)!=all) continue;
        s->selected[i/8]^=1u<<(i%8);
        if (all) --s->selected_count;
        else ++s->selected_count;
    }
}
bool reading_delete(reading_state_t *s) {
    unsigned count=reading_mark_count(s);
    if (!count || !s->selected || !s->selected_count || s->selected_count>count) return false;
    reading_marks_t *next=new_marks(s,count-s->selected_count);
    if (!next) return false;
    for (unsigned i=0,j=0;i<count;i++)
        if (!reading_selected(s,i)) next->items[j++]=s->marks->items[i];
    if (publish(s,next)) { reading_cancel_edit(s); return true; }
    mogo_free(next);
    return false;
}

void reading_progress_scan(const char *internal,reading_progress_scan_cb cb,void *ctx) {
    if (!internal || !cb || !storage_available(STORAGE_FLASH)) return;
    char dir_path[128];
    int n=snprintf(dir_path,sizeof dir_path,"%s/progress",internal);
    if (n<=0 || n>=(int)sizeof dir_path) return;
    DIR *d=opendir(dir_path);
    if (!d) return;
    reading_progress_t *disk=mogo_alloc(sizeof *disk);
    if (disk) {
        struct dirent *e;
        while ((e=readdir(d))) {
            const char *name=e->d_name;
            size_t len=strlen(name);
            if (len<5 || strcmp(name+len-4,".bin")) continue;
            char file[192];
            int fn=snprintf(file,sizeof file,"%s/%s",dir_path,name);
            if (fn<=0 || fn>=(int)sizeof file) continue;
            if (!storage_record_load(file,PROGRESS_ID,1,disk,sizeof *disk)) continue;
            if (disk->depth>READING_HISTORY || (disk->reserved && !reading_progress_has_pct(disk)) ||
                disk->legacy_marks>1 || !memchr(disk->owner.path,0,sizeof disk->owner.path) ||
                !disk->owner.path[0]) continue;
            cb(disk,ctx);
        }
        mogo_free(disk);
    }
    closedir(d);
}

bool reading_clear_progress(const char *path,const char *internal,const char *card,uint32_t session) {
    (void)card; (void)session;
    if (!path || !*path || !internal || !storage_available(STORAGE_FLASH)) return false;
    char dir_path[160],prefix[20];
    uint64_t id=hash(path);
    if (snprintf(dir_path,sizeof dir_path,"%s/progress",internal)>=(int)sizeof dir_path) return false;
    snprintf(prefix,sizeof prefix,"%08lx%08lx-",(unsigned long)(id>>32),(unsigned long)(uint32_t)id);
    DIR *d=opendir(dir_path);
    if (!d) return errno==ENOENT || errno==-ENOENT;
    bool ok=true;
    struct dirent *e;
    while ((e=readdir(d))) {
        if (strncmp(e->d_name,prefix,17)) continue;
        char full[256];
        if (snprintf(full,sizeof full,"%s/%s",dir_path,e->d_name)>=(int)sizeof full) continue;
        reading_progress_t disk;
        if (storage_record_load(full,PROGRESS_ID,1,&disk,sizeof disk) &&
            memchr(disk.owner.path,0,sizeof disk.owner.path) && !strcmp(disk.owner.path,path)) {
            if (unlink(full)) ok=false;
        }
    }
    closedir(d);
    return ok;
}

bool reading_relocate_path(const char *old_path,const char *new_path,const char *internal,const char *card,uint32_t session) {
    if (!old_path || !new_path || !*old_path || !*new_path || !strcmp(old_path,new_path) ||
        strlen(new_path)>=STORAGE_PATH_MAX || !internal || !card) return false;
    bool ok=true;
    uint64_t old_id=hash(old_path),new_id=hash(new_path);
    char old_prefix[20];
    snprintf(old_prefix,sizeof old_prefix,"%08lx%08lx-",(unsigned long)(old_id>>32),(unsigned long)(uint32_t)old_id);
    if (storage_available(STORAGE_FLASH)) {
        char dir_path[160];
        if (snprintf(dir_path,sizeof dir_path,"%s/progress",internal)<(int)sizeof dir_path) {
            DIR *d=opendir(dir_path);
            if (d) {
                struct dirent *e;
                while ((e=readdir(d))) {
                    if (strncmp(e->d_name,old_prefix,17)) continue;
                    char src[256];
                    if (snprintf(src,sizeof src,"%s/%s",dir_path,e->d_name)>=(int)sizeof src) continue;
                    reading_progress_t disk;
                    if (!storage_record_load(src,PROGRESS_ID,1,&disk,sizeof disk) ||
                        !memchr(disk.owner.path,0,sizeof disk.owner.path) || strcmp(disk.owner.path,old_path))
                        continue;
                    memset(disk.owner.path,0,sizeof disk.owner.path);
                    strcpy(disk.owner.path,new_path);
                    char dst[256];
                    bool moved=false;
                    for (unsigned v=0;v<2 && !moved;v++) {
                        if (snprintf(dst,sizeof dst,"%s/%08lx%08lx-%08lx.bin",dir_path,
                            (unsigned long)(new_id>>32),(unsigned long)(uint32_t)new_id,
                            (unsigned long)(v?storage_crc32(&disk.owner,sizeof disk.owner):0))>=(int)sizeof dst) break;
                        struct stat st;
                        if (v==0 && stat(dst,&st)==0) continue;
                        if (storage_record_save(dst,PROGRESS_ID,1,&disk,sizeof disk)) {
                            (void)unlink(src);
                            moved=true;
                        }
                    }
                    if (!moved) ok=false;
                }
                closedir(d);
            }
        }
    }
    if (storage_card_io_available() && storage_session_valid(STORAGE_SD,session)) {
        char bm_dir[160];
        if (snprintf(bm_dir,sizeof bm_dir,"%s/.mogo-x7p/bookmarks",card)<(int)sizeof bm_dir) {
            DIR *d=opendir(bm_dir);
            if (d) {
                struct dirent *e;
                while ((e=readdir(d))) {
                    if (strncmp(e->d_name,old_prefix,17)) continue;
                    char src[256];
                    if (snprintf(src,sizeof src,"%s/%s",bm_dir,e->d_name)>=(int)sizeof src) continue;
                    struct stat st;
                    if (file_status(src,&st)<=0 || st.st_size<(long)sizeof(reading_marks_t) || st.st_size>INT32_MAX)
                        continue;
                    FILE *f=fopen(src,"rb");
                    if (!f) continue;
                    reading_marks_t *m=mogo_alloc((size_t)st.st_size);
                    bool read_ok=m && fread(m,1,(size_t)st.st_size,f)==(size_t)st.st_size && !ferror(f);
                    if (fclose(f)) read_ok=false;
                    if (read_ok && m->magic==MARKS_ID && m->version==1 &&
                        marks_size(m->count)==(size_t)st.st_size && marks_crc(m)==m->crc &&
                        memchr(m->owner.path,0,sizeof m->owner.path) && !strcmp(m->owner.path,old_path)) {
                        memset(m->owner.path,0,sizeof m->owner.path);
                        strcpy(m->owner.path,new_path);
                        m->crc=marks_crc(m);
                        char dst[256];
                        if (snprintf(dst,sizeof dst,"%s/%08lx%08lx-%08lx.bin",bm_dir,
                            (unsigned long)(new_id>>32),(unsigned long)(uint32_t)new_id,
                            (unsigned long)storage_crc32(&m->owner,sizeof m->owner))<(int)sizeof dst &&
                            storage_file_replace_session(dst,m,(size_t)st.st_size,session)) {
                            (void)unlink(src);
                        } else ok=false;
                    }
                    mogo_free(m);
                }
                closedir(d);
            }
        }
    }
    return ok;
}

void reading_days_add(reading_days_t *d,int32_t day,uint32_t ms,unsigned turns) {
    d->total_ms+=ms;
    d->total_turns+=turns;
    if (day==INT32_MIN) return;
    unsigned i=(uint32_t)day%32;
    if (d->slots[i].day!=day) {
        d->slots[i].day=day;
        d->slots[i].ms=d->slots[i].turns=0;
    }
    uint32_t before=d->slots[i].ms;
    d->slots[i].ms=UINT32_MAX-before<ms?UINT32_MAX:before+ms;
    before=d->slots[i].turns;
    d->slots[i].turns=UINT32_MAX-before<turns?UINT32_MAX:before+turns;
}
bool reading_days_recent(const reading_days_t *d,int32_t today,uint32_t seconds[30]) {
    if (today<INT32_MIN+30) return false;
    for (int i=0;i<30;i++) {
        int32_t day=today-29+i;
        unsigned k=(uint32_t)day%32;
        seconds[i]=d->slots[k].day==day?d->slots[k].ms/1000:0;
    }
    return true;
}
