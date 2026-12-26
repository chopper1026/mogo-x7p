// SPDX-License-Identifier: GPL-3.0-only
#include "font_source.h"
#include "font_metadata.h"
#include "tab_trace.h"
#include "font_download.h"
#include "mogo_memory.h"
#include "storage_file.h"
#ifdef MOGO_HOST
#include <dirent.h>
#else
#include <dfs_posix.h>
#endif
#include <sys/stat.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>

#define FONT_RECORD STORAGE_FLASH_ROOT "/mogo/typefaces.bin"
#define FONT_MAGIC 0x31544658u

typedef char font_path_t[FONT_PATH_BYTES];
typedef struct {
    font_path_t path[2];
    int8_t weight;
    uint8_t reserved[3];
} selection_t;
typedef struct {
    font_source_t src;
    font_path_t path;
    FILE *file;
    uint32_t session,revision;
    bool pinned,failed,skip_index;
    unsigned refs;
} external_t;

#ifdef MOGO_ACPU_FONT
#include "mem_section.h"
L2_RET_BSS_SECT_BEGIN(reader_selection)
static selection_t saved L2_RET_BSS_SECT(reader_selection);
L2_RET_BSS_SECT_END
#else
static selection_t saved;
#endif
static external_t *active[3];
static const char *const folders[]={"/fonts/","/assets/fonts/"};
static font_path_t *catalog;
static unsigned count,capacity;
static bool partial,attached,listing;
static uint32_t session,serial,volume_revision,folder_revision[2];
static const char *root(void) { return storage_root(STORAGE_SD); }

static bool valid_name(const char *name) {
    if (!name || !*name || *name=='.' || strchr(name,'/') || strchr(name,'\\')) return false;
    const char *dot=strrchr(name,'.');
    return dot && (!strcasecmp(dot,".ttf") || !strcasecmp(dot,".otf"));
}
static bool valid_path(const char *path) {
    if (!memchr(path,0,FONT_PATH_BYTES)) return false;
    if (!*path) return true;
    size_t n=strlen(root());
    if (strncmp(path,root(),n)) return false;
    for (unsigned i=0;i<2;i++) {
        size_t len=strlen(folders[i]);
        if (!strncmp(path+n,folders[i],len)) return valid_name(path+n+len);
    }
    return false;
}
static bool live(uint32_t id) {
    return storage_card_io_available() && storage_session_valid(STORAGE_SD,id);
}
static void close_file(external_t *f) {
    if (f && f->file) {
        storage_lock();
        fclose(f->file);
        f->file=NULL;
        storage_unlock();
    }
}
void fonts_end_frame(void) {
    for (unsigned i=0;i<3;i++) close_file(active[i]);
}
static bool current(const external_t *f);
/* Keep original SFNT bytes. The rasterizer still owns cmap lookup, scaling,
 * rounding, kerning and fallback. Only the reader can own this optional index. */
enum { INDEX_STEP=32768, INDEX_LIMIT=1280*1024 };
typedef struct {
    crf_font_tables tables;
    uint32_t loaded, ready, last;
    uint8_t *scratch;
    uint8_t data[];
} font_index_t;
static external_t *indexed;
static font_index_t *index_data;

static void drop_index(void) {
    if (!indexed) return;
    crf_set_box_reader(indexed->src.context,NULL,NULL);
    /* fill_index already runs under the card lock. Trim and font changes
     * also detach the source under that lock before freeing any bytes. */
    storage_lock();
    font_index_t *old=index_data;
    indexed=NULL;
    index_data=NULL;
    storage_unlock();
    mogo_free(old->scratch);
    mogo_free(old);
}

void fonts_trim_index(void) { drop_index(); }

static uint32_t location(const font_index_t *idx,uint32_t gid) {
    unsigned width=idx->tables.entry_bytes;
    const uint8_t *p=idx->data+width*gid;
    uint32_t high=((unsigned)p[0]<<8)|p[1];
    return width==2?high*2:(high<<16)|((unsigned)p[2]<<8)|p[3];
}
static unsigned table_bytes(const crf_font_tables *t) {
    return t->loca.length+t->hmtx.length+t->cmap.length;
}
static bool copy_table(const font_index_t *idx,uint32_t pos,void *dst,size_t n) {
    const crf_font_tables *t=&idx->tables;
    const crf_range ranges[]={t->loca,t->hmtx,t->cmap};
    unsigned base=0;
    for (unsigned i=0;i<3;i++) {
        uint32_t delta=pos-ranges[i].offset;
        if (delta<ranges[i].length && n<=ranges[i].length-delta && base+delta+n<=idx->loaded) {
            memcpy(dst,idx->data+base+delta,n);
            return 1;
        }
        base+=ranges[i].length;
    }
    return false;
}
bool fonts_table_copy(const crf_font_identity *id,uint32_t pos,void *dst,size_t n) {
    return indexed && !memcmp(id,&indexed->src.id,sizeof(*id)) && copy_table(index_data,pos,dst,n);
}
static int index_read(void *user,uint32_t pos,void *dst,size_t n) {
    font_index_t *idx=user;
    if (copy_table(idx,pos,dst,n)) return 1;
    const crf_font_tables *t=&idx->tables;
    /* Rasterization of outlines should not search the index for every
     * coordinate. stb reads the four signed bounds as individual shorts. */
    if (!idx->ready || n!=2 || pos-t->glyf.offset>=t->glyf.length || pos<t->glyf.offset+2) return 0;
    uint32_t key=pos-t->glyf.offset-2;
    uint32_t gid=idx->last;
    if (key-location(idx,gid)>6 || location(idx,gid+1)-location(idx,gid)<10) {
        uint32_t low=0,high=idx->ready;
        while (low<high) {
            uint32_t mid=(low+high)/2;
            if (location(idx,mid)<=key) low=mid+1;
            else high=mid;
        }
        if (!low) return 0;
        gid=low-1;
        if (key-location(idx,gid)>6 || location(idx,gid+1)-location(idx,gid)<10) return 0;
        idx->last=gid;
    }
    memcpy(dst,idx->data+table_bytes(t)+8*gid+(key-location(idx,gid)),n);
    return 1;
}

/* Read at most one chunk per idle iteration. Never publish a partial
 * header or keep a card handle across frames. A speculative I/O failure
 * must not disable the user's actual typeface. Caller holds storage lock. */
static bool fill_index(external_t *f,font_index_t *idx) {
    const crf_font_tables *t=&idx->tables;
    unsigned base=table_bytes(t);
    if (idx->loaded<base) {
        const crf_range ranges[]={t->loca,t->hmtx,t->cmap};
        unsigned offset=idx->loaded;
        for (unsigned i=0;i<3;i++) {
            if (offset>=ranges[i].length) { offset-=ranges[i].length; continue; }
            unsigned n=ranges[i].length-offset;
            if (n>INDEX_STEP) n=INDEX_STEP;
            if (fseek(f->file,ranges[i].offset+offset,SEEK_SET) ||
                fread(idx->data+idx->loaded,1,n,f->file)!=n) return false;
            idx->loaded+=n;
            return true;
        }
    }
    uint32_t start=location(idx,idx->ready);
    if (start>=t->glyf.length) return false;
    unsigned n=t->glyf.length-start;
    if (n>INDEX_STEP) n=INDEX_STEP;
    if (fseek(f->file,t->glyf.offset+start,SEEK_SET) || fread(idx->scratch,1,n,f->file)!=n) return false;
    while (idx->ready<t->glyphs) {
        uint32_t at=location(idx,idx->ready),end=location(idx,idx->ready+1);
        if (end<at || end>t->glyf.length || (end!=at && end-at<10)) return false;
        if (end!=at) {
            if (at+10>start+n) break;
            memcpy(idx->data+base+8*idx->ready,idx->scratch+(at-start)+2,8);
        }
        idx->ready++;
    }
    if (idx->ready==t->glyphs) {
        mogo_free(idx->scratch);
        idx->scratch=NULL;
    }
    return true;
}

bool fonts_warm_index(void) {
    external_t *f=active[FONT_READER]?active[FONT_READER]:active[FONT_SYSTEM];
    if (!f || f->skip_index || f->failed) return false;
    if (indexed && indexed!=f) drop_index();
    if (index_data && !index_data->scratch) return false;
    if (!index_data) {
        crf_font_tables t;
        if (!crf_get_tables(f->src.context,&t)) return false;
        size_t bytes=sizeof(font_index_t)+table_bytes(&t)+8*t.glyphs;
        /* Keep the cold EPUB directory budget after allocating the index.
         * A system-only face must not claim the extra reader allowance. */
        size_t reserve=(active[FONT_READER]?4u:5u)*1024*1024;
        if (bytes>INDEX_LIMIT || mogo_available()<bytes+INDEX_STEP+reserve) return false;
        font_index_t *idx=mogo_calloc(1,bytes);
        if (!idx || !(idx->scratch=mogo_alloc(INDEX_STEP))) {
            mogo_free(idx);
            f->skip_index=true;
            return false;
        }
        idx->tables=t;
        indexed=f;
        index_data=idx;
        crf_set_box_reader(f->src.context,index_read,idx);
    }
    if (!current(f)) { drop_index(); return false; }
    if (!f->file) f->file=fopen(f->path,"rb");
    if (!f->file || !fill_index(f,index_data) || !current(f)) {
        drop_index();
        f->skip_index=true;
        return false;
    }
    return index_data->scratch!=NULL;
}
bool fonts_resume_index(void) {
    /* During reading only finish already allocated work for the active face. */
    return indexed && indexed==active[FONT_READER] && index_data->scratch && fonts_warm_index();
}
unsigned fonts_index_percent(void) {
    return index_data && indexed==active[FONT_READER]?index_data->ready*100u/index_data->tables.glyphs:0;
}

static void drop(external_t *f) {
    if (!f || --f->refs) return;
    if (indexed==f) drop_index();
    close_file(f);
    if (f->pinned) storage_path_unpin(f->path);
    if (f->src.context) crf_destroy(f->src.context);
    mogo_free(f);
}
static bool current(const external_t *f) {
    return !f->failed && live(f->session) && f->revision==storage_path_revision(f->path) &&
           !storage_file_writers(f->path);
}
static crf_status read_bytes(void *ctx,const crf_font_identity *id,uint32_t pos,
                             void *dst,size_t n,size_t *read_out) {
    external_t *f=ctx;
    *read_out=0;
    if (id->generation!=f->src.id.generation || pos>id->file_size || n>id->file_size-pos)
        return CRF_STALE_SOURCE;
#ifdef MOGO_TAB_TRACE
    uint32_t start=native_ms();
#endif
    storage_lock();
    if (current(f)) {
#ifdef MOGO_ACPU_FONT
        if (font_block_copy(id,pos,dst,n)) {
            *read_out=n;
            storage_unlock();
            return CRF_OK;
        }
#endif
        if (!f->file) f->file=fopen(f->path,"rb");
        if (f->file && !fseek(f->file,(long)pos,SEEK_SET)) {
            if (f==active[FONT_READER]) book_font_read();
            *read_out=fread(dst,1,n,f->file);
#ifdef MOGO_ACPU_FONT
            if (*read_out==n && f==active[FONT_READER]) font_block_store(id,pos,dst,n);
#endif
        }
    }
    if (*read_out!=n) f->failed=true;
    storage_unlock();
#ifdef MOGO_TAB_TRACE
    tab_font(native_elapsed(start),1);
#endif
    return f->failed?CRF_IO_ERROR:CRF_OK;
}
static void *allocate(void *user,size_t n) { (void)user; return mogo_alloc(n); }
static void release(void *user,void *p) { (void)user; mogo_free(p); }
static font_result_t acquire(const char *path,external_t **out,bool large) {
    *out=NULL;
    if (!*path) return FONT_OK;
    if (!live(session)) return FONT_GONE;
    for (unsigned i=0;i<2;i++) {
        external_t *f=active[i];
        if (f && !strcmp(path,f->path) && current(f)) {
            ++f->refs;
            *out=f;
            return FONT_OK;
        }
    }
    external_t *f=mogo_calloc(1,sizeof *f);
    if (!f) return FONT_NO_SPACE;
    f->refs=1;
    strcpy(f->path,path);
    f->session=session;
    struct stat st;
    storage_lock();
    f->pinned=live(session) && storage_path_pin(path);
    bool ok=f->pinned && !storage_file_writers(path) && !stat(path,&st) && S_ISREG(st.st_mode);
    if (ok) f->revision=storage_path_revision(path);
    storage_unlock();
    if (!ok) { drop(f); return FONT_GONE; }
    if (st.st_size<12 || (uint64_t)st.st_size>CRF_MAX_FILE_BYTES) { drop(f); return FONT_BAD; }
    f->src.id=(crf_font_identity){3,f->revision,++serial,st.st_size,0};
    crf_config cfg;
    crf_config_init(&cfg);
    cfg.read_at=read_bytes; cfg.read_user=f;
    cfg.alloc=allocate; cfg.free=release;
    /* Keep the rasterizer's original workspace even with a larger block
     * cache. A shared system/reader face needs just one context. */
    cfg.cache_bytes=large && mogo_available()>=5u*1024*1024 ? 256u*1024 : 128u*1024;
    cfg.memory_limit=384u*1024+cfg.cache_bytes;
    crf_result result;
    crf_status rc=crf_create(&cfg,&f->src.context);
    if (rc==CRF_NO_MEMORY && cfg.cache_bytes>128u*1024) {
        cfg.cache_bytes=128u*1024;
        cfg.memory_limit=512u*1024;
        rc=crf_create(&cfg,&f->src.context);
    }
    if (rc==CRF_OK) rc=crf_open(f->src.context,&f->src.id,&result);
    close_file(f);
    if (rc!=CRF_OK || !current(f)) {
        font_result_t err=rc==CRF_NO_MEMORY?FONT_NO_SPACE:current(f)?FONT_BAD:FONT_GONE;
        drop(f);
        return err;
    }
    *out=f;
    return FONT_OK;
}
#ifdef MOGO_ACPU_FONT
bool fonts_snapshot_reader(char path[FONT_PATH_BYTES],uint32_t *session_out,crf_font_identity *id) {
    const external_t *f=active[FONT_READER];
    if (!f || f->failed) return false;
    memcpy(path,f->path,FONT_PATH_BYTES);
    *session_out=f->session;
    *id=f->src.id;
    return true;
}
#endif
const font_source_t *fonts_source(font_role_t role) {
    external_t *f=active[role];
    return f && !f->failed?&f->src:NULL;
}
void fonts_sample_end(void) { drop(active[FONT_SAMPLE]); active[FONT_SAMPLE]=NULL; }
void fonts_close_list(void) {
    fonts_sample_end();
    mogo_free(catalog);
    catalog=NULL;
    capacity=count=0;
    partial=listing=false;
}
void fonts_release(void) {
    font_prefetch_cancel();
    fonts_close_list();
    for (unsigned i=0;i<2;i++) { drop(active[i]); active[i]=NULL; }
    attached=false;
}
static void folder_path(char *out,unsigned i) {
    snprintf(out,FONT_PATH_BYTES,"%s%s",root(),folders[i]);
    out[strlen(out)-1]=0;
}
bool fonts_poll(void) {
    bool ready=storage_card_io_available();
    bool change=ready!=attached || (ready && session!=storage_card_session());
    if (!ready) {
        if (attached) fonts_release();
        return change;
    }
    uint32_t volume=storage_volume_revision(STORAGE_SD);
    if (!change && volume==volume_revision && !(active[0] && active[0]->failed) &&
        !(active[1] && active[1]->failed)) return false;
    volume_revision=volume;
    for (unsigned i=0;i<2;i++) {
        font_path_t folder;
        folder_path(folder,i);
        uint32_t rev=storage_directory_revision(folder);
        bool watch=(listing && !font_download_busy()) || fonts_missing(FONT_SYSTEM) || fonts_missing(FONT_READER);
        if ((rev!=folder_revision[i] && watch) || (active[i] && !current(active[i]))) change=true;
        folder_revision[i]=rev;
    }
    if (!change) return false;
    fonts_release();
    session=storage_card_session();
    attached=true;
    for (unsigned i=0;i<2;i++)
        acquire(saved.path[i],&active[i],true);
    return true;
}
void fonts_init(void) {
    fonts_release();
    if (!storage_record_load(FONT_RECORD,FONT_MAGIC,1,&saved,sizeof saved) ||
        !valid_path(saved.path[0]) || !valid_path(saved.path[1]) || abs(saved.weight)>FONT_WEIGHT_LIMIT)
        saved=(selection_t){0};
    fonts_poll();
}
static const char *basename_of(const char *path) {
    const char *slash=strrchr(path,'/');
    return slash?slash+1:path;
}
static int compare(const void *a,const void *b) {
    return strcasecmp(basename_of(a),basename_of(b));
}
void fonts_scan(void) {
    fonts_close_list();
    fonts_poll();
    listing=true;
    if (!attached) return;
    for (unsigned i=0;i<2;i++) {
        font_path_t folder;
        folder_path(folder,i);
        storage_lock();
        DIR *dir=live(session)?opendir(folder):NULL;
        struct dirent *entry;
        while (dir && live(session) && (entry=readdir(dir))) {
            const char *name=entry->d_name;
            if (!valid_name(name)) continue;
            font_path_t path;
            int len=snprintf(path,sizeof path,"%s/%s",folder,name);
            if (len<0 || len>=(int)sizeof path) { partial=true; continue; }
            struct stat st;
            if (stat(path,&st) || !S_ISREG(st.st_mode)) continue;
            unsigned j=0;
            while (j<count && strcasecmp(basename_of(catalog[j]),name)) j++;
            if (j<count) continue;
            if (count==capacity) {
                unsigned next=capacity?capacity*2:16;
                void *items=capacity?mogo_realloc(catalog,next*sizeof *catalog):mogo_alloc(next*sizeof *catalog);
                if (!items) { partial=true; break; }
                catalog=items;
                capacity=next;
            }
            strcpy(catalog[count++],path);
        }
        if (dir) closedir(dir);
        storage_unlock();
    }
    if (count>1) qsort(catalog,count,sizeof *catalog,compare);
}
unsigned fonts_count(void) { if (!listing) fonts_scan(); return count+1; }
unsigned fonts_selected(font_role_t role) {
    if (!active[role]) return 0;
    for (unsigned i=0;i<count;i++)
        if (!strcmp(active[role]->path,catalog[i])) return i+1;
    return UINT32_MAX;
}
bool fonts_same(void) { return !strcmp(saved.path[0],saved.path[1]); }
bool fonts_missing(font_role_t role) { return *saved.path[role] && !active[role]; }
bool fonts_partial(void) { return partial; }
static const char *display(const char *path,char *title) {
    if (!path || !*path) return "Mogo SC";
    const char *name=basename_of(path);
    if (!strcasecmp(name,RECOMMENDED_FONT)) return "霞鹜新晰黑";
    strcpy(title,name);
    char *dot=strrchr(title,'.');
    if (dot) *dot=0;
    return title;
}
const char *fonts_name(font_role_t role) {
    static font_path_t title[3];
    return display(active[role]?active[role]->path:NULL,title[role]);
}
const char *fonts_item(unsigned i) {
    static font_path_t title;
    return display(i && i<=count?catalog[i-1]:NULL,title);
}
bool fonts_sample(unsigned index) {
    fonts_sample_end();
    return index<=count && acquire(index?catalog[index-1]:"",&active[FONT_SAMPLE],false)==FONT_OK;
}
static font_result_t apply(font_role_t role,const char *path,bool both,int weight) {
    external_t *candidate=NULL;
    font_result_t rc=acquire(path,&candidate,true);
    if (rc!=FONT_OK) return rc;
    selection_t next=saved;
    next.weight=weight;
    for (unsigned i=0;i<2;i++) if (both || role==i) {
        memset(next.path[i],0,sizeof next.path[i]);
        strcpy(next.path[i],path);
    }
    if (memcmp(&next,&saved,sizeof next) && !storage_record_save(FONT_RECORD,FONT_MAGIC,1,&next,sizeof next)) {
        drop(candidate);
        return FONT_SAVE_ERROR;
    }
    if (both || role==FONT_READER) font_prefetch_cancel();
    saved=next;
    if ((both || role==FONT_READER) && indexed!=candidate) drop_index();
    if (both && candidate) ++candidate->refs;
    for (unsigned i=0;i<2;i++) if (both || role==i) {
        drop(active[i]);
        active[i]=candidate;
    }
    return FONT_OK;
}
font_result_t fonts_choose(font_role_t role,unsigned index,bool both) {
    if (role>FONT_READER || index>count) return FONT_GONE;
    return apply(role,index?catalog[index-1]:"",both,saved.weight);
}
font_result_t fonts_recommended(void) {
    font_path_t path;
    snprintf(path,sizeof path,"%s/fonts/" RECOMMENDED_FONT,root());
    return apply(FONT_SYSTEM,path,true,saved.weight);
}
void fonts_snapshot(reader_face_t *out) {
    *out=(reader_face_t){.weight=saved.weight,.present=1};
    strcpy(out->path,saved.path[FONT_READER]);
}
font_result_t fonts_restore(const reader_face_t *face) {
    if (!face->present) return FONT_OK;
    if (!valid_path(face->path) || abs(face->weight)>FONT_WEIGHT_LIMIT) return FONT_BAD;
    return apply(FONT_READER,face->path,false,face->weight);
}
int fonts_weight(void) { return saved.weight; }
bool fonts_set_weight(int steps) {
    if (abs(steps)>FONT_WEIGHT_LIMIT) return false;
    selection_t next=saved;
    next.weight=steps;
    if (!storage_record_save(FONT_RECORD,FONT_MAGIC,1,&next,sizeof next)) return false;
    saved=next;
    return true;
}
