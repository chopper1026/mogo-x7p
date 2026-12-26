// SPDX-License-Identifier: GPL-3.0-only
#include "shelf_store.h"
#include "storage_file.h"
#include "mogo_memory.h"
#include "book/book_search.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

enum { LIMIT=8192, FOLDERS=126, MAGIC=0x31485358, ORDER_MAGIC=0x314f5358, PLAN_MAX=1000 };
_Static_assert(sizeof(((book_shelf_entry_t *)0)->path)==STORAGE_PATH_MAX,"shelf paths");
typedef struct {
    uint32_t magic,size,count,crc;
    unsigned char records[]; /* sorted pairs of flag byte and NUL-terminated path */
} image_t;
typedef struct {
    uint32_t magic,size,count,crc;
    unsigned char names[]; /* NUL-terminated folder names in display order */
} order_image_t;

static bool current(const shelf_store_t *s) {
    return storage_session_valid(STORAGE_SD,s->session) && storage_card_io_available() &&
           storage_revision()==s->revision && !storage_file_writers(s->file);
}
static bool order_file_path(const char *shelf_file,char out[STORAGE_PATH_MAX]) {
    if (!shelf_file) return false;
    const char *slash=strrchr(shelf_file,'/');
    if (!slash) return false;
    size_t dir=(size_t)(slash-shelf_file);
    int n=snprintf(out,STORAGE_PATH_MAX,"%.*s/shelf-order.bin",(int)dir,shelf_file);
    return n>0 && n<STORAGE_PATH_MAX;
}
static bool valid(const image_t *im,size_t n,const char *root) {
    if (im->magic!=MAGIC || im->size!=n || im->count>LIMIT ||
        im->crc!=storage_crc32(im->records,n-sizeof *im)) return false;
    const unsigned char *p=im->records,*end=(const unsigned char *)im+n;
    const char *prev=NULL;
    for (unsigned i=0;i<im->count;i++) {
        if (p==end || !*p || *p>(SHELF_FAVORITE|SHELF_HIDDEN)) return false;
        const char *path=(const char *)++p;
        const unsigned char *zero=memchr(p,0,end-p);
        if (!zero || !reading_valid_path(path,root) || (prev && strcmp(prev,path)>=0)) return false;
        prev=path;
        p=zero+1;
    }
    return p==end;
}
static bool read_image_at(const char *file,const char *root,uint32_t session,image_t **out,bool recover) {
    *out=NULL;
    if (!file || !storage_session_valid(STORAGE_SD,session) || !storage_card_io_available() ||
        storage_file_writers(file) || (recover && !storage_file_recover(file))) return false;
    struct stat st;
    if (stat(file,&st)) return errno==ENOENT || errno==-ENOENT;
    if (!S_ISREG(st.st_mode) || st.st_size<(long)sizeof(image_t) ||
        st.st_size>(long)(sizeof(image_t)+LIMIT*(STORAGE_PATH_MAX+1))) return false;
    size_t n=(size_t)st.st_size;
    image_t *im=mogo_alloc(n);
    if (!im) return false;
    FILE *f=fopen(file,"rb");
    bool ok=f && fread(im,1,n,f)==n && fgetc(f)==EOF && !ferror(f);
    if (f && fclose(f)) ok=false;
    if (!ok || !valid(im,n,root)) { mogo_free(im); return false; }
    *out=im;
    return true;
}
static bool read_image(const shelf_store_t *s,image_t **out) {
    return current(s) && read_image_at(s->file,s->root,s->session,out,true);
}
static bool matches(const shelf_store_t *s,const image_t *expected) {
    image_t *got;
    if (!read_image(s,&got)) return false;
    bool same=(!got && !expected) || (got && expected && got->size==expected->size &&
                                     !memcmp(got,expected,got->size));
    mogo_free(got);
    return same && current(s);
}
static int path_order(const void *a,const void *b) {
    const book_shelf_entry_t *x=*(book_shelf_entry_t *const *)a,*y=*(book_shelf_entry_t *const *)b;
    return strcmp(x->path,y->path);
}
static int folder_order(const void *a,const void *b) {
    return book_search_compare_name(*(char *const *)a,*(char *const *)b);
}
static book_shelf_entry_t **ordered(shelf_store_t *s) {
    book_shelf_entry_t **list=mogo_alloc((size_t)s->count*sizeof *list);
    if (!list) return NULL;
    for (int i=0;i<s->count;i++) list[i]=s->items+i;
    qsort(list,(size_t)s->count,sizeof *list,path_order);
    return list;
}
static const char *record_path(const unsigned char *record) { return (const char *)record+1; }
static const unsigned char *advance(const unsigned char *record) {
    return record+strlen(record_path(record))+2;
}
static bool restore(shelf_store_t *s,bool recover) {
    image_t *im;
    if (!current(s) || !read_image_at(s->file,s->root,s->session,&im,recover)) return false;
    s->snapshot=im;
    if (!im || !s->count) return true;
    book_shelf_entry_t **list=ordered(s);
    if (!list) return false;
    const unsigned char *p=im->records;
    int i=0;
    for (unsigned j=0;j<im->count && i<s->count;j++,p=advance(p)) {
        while (i<s->count && strcmp(list[i]->path,record_path(p))<0) i++;
        if (i<s->count && !strcmp(list[i]->path,record_path(p))) {
            list[i]->favorite=(*p&SHELF_FAVORITE)!=0;
            list[i]->hidden=(*p&SHELF_HIDDEN)!=0;
        }
    }
    mogo_free(list);
    return true;
}

static bool valid_order(const order_image_t *im,size_t n) {
    if (im->magic!=ORDER_MAGIC || im->size!=n || im->count>FOLDERS ||
        im->crc!=storage_crc32(im->names,n-sizeof *im)) return false;
    const unsigned char *p=im->names,*end=(const unsigned char *)im+n;
    for (unsigned i=0;i<im->count;i++) {
        if (p==end) return false;
        const unsigned char *zero=memchr(p,0,(size_t)(end-p));
        if (!zero || zero==p) return false;
        p=zero+1;
    }
    return p==end;
}
static void apply_saved_order(shelf_store_t *s) {
    char path[STORAGE_PATH_MAX];
    if (s->folder_count<=1 || !order_file_path(s->file,path) || !storage_file_recover(path)) return;
    struct stat st;
    if (stat(path,&st) || !S_ISREG(st.st_mode) || st.st_size<(long)sizeof(order_image_t) ||
        st.st_size>(long)(sizeof(order_image_t)+FOLDERS*128)) return;
    size_t n=(size_t)st.st_size;
    order_image_t *im=mogo_alloc(n);
    if (!im) return;
    FILE *f=fopen(path,"rb");
    bool ok=f && fread(im,1,n,f)==n && fgetc(f)==EOF && !ferror(f);
    if (f && fclose(f)) ok=false;
    if (ok && valid_order(im,n)) {
        char **next=mogo_calloc((size_t)FOLDERS,sizeof(char *));
        bool used[FOLDERS]={0};
        if (next) {
            int out=0;
            const unsigned char *p=im->names;
            for (unsigned i=0;i<im->count;i++) {
                const char *name=(const char *)p;
                for (int j=0;j<s->folder_count;j++) {
                    if (!used[j] && !strcmp(s->folders[j],name)) {
                        next[out++]=s->folders[j];
                        used[j]=true;
                        break;
                    }
                }
                p+=strlen(name)+1;
            }
            for (int j=0;j<s->folder_count;j++) if (!used[j]) next[out++]=s->folders[j];
            mogo_free(s->folders);
            s->folders=next;
        }
    }
    mogo_free(im);
}
static bool save_order_list(const char *shelf_file,uint32_t session,char *const *folders,int count) {
    char path[STORAGE_PATH_MAX];
    if (!order_file_path(shelf_file,path) || !storage_session_valid(STORAGE_SD,session) ||
        !storage_card_io_available()) return false;
    size_t payload=0;
    for (int i=0;i<count;i++) payload+=strlen(folders[i])+1;
    size_t total=sizeof(order_image_t)+payload;
    order_image_t *im=mogo_alloc(total);
    if (!im) return false;
    im->magic=ORDER_MAGIC;
    im->size=(uint32_t)total;
    im->count=(uint32_t)count;
    size_t at=0;
    for (int i=0;i<count;i++) {
        size_t len=strlen(folders[i])+1;
        memcpy(im->names+at,folders[i],len);
        at+=len;
    }
    im->crc=storage_crc32(im->names,payload);
    bool ok=storage_file_replace_session(path,im,total,session);
    mogo_free(im);
    return ok;
}
bool shelf_store_reorder_folder(shelf_store_t *s,const char *name,int delta) {
    if (!s || !name || !*name || (delta!=-1 && delta!=1) || s->folder_count<2) return false;
    int idx=-1;
    for (int i=0;i<s->folder_count;i++) if (!strcmp(s->folders[i],name)) { idx=i; break; }
    if (idx<0 || idx+delta<0 || idx+delta>=s->folder_count) return false;
    char *tmp=s->folders[idx];
    s->folders[idx]=s->folders[idx+delta];
    s->folders[idx+delta]=tmp;
    if (!save_order_list(s->file,s->session,s->folders,s->folder_count)) {
        s->folders[idx+delta]=s->folders[idx];
        s->folders[idx]=tmp;
        return false;
    }
    s->volume_revision=storage_volume_revision(STORAGE_SD);
    return true;
}

typedef struct { uint8_t bits; char *path; } reloc_row_t;
static int reloc_cmp(const void *a,const void *b) {
    return strcmp(((const reloc_row_t *)a)->path,((const reloc_row_t *)b)->path);
}
bool shelf_store_relocate_index(const char *file,const char *root,uint32_t session,
                                const char *old_prefix,const char *new_prefix) {
    if (!file || !root || !old_prefix || !*old_prefix) return false;
    image_t *im=NULL;
    if (!read_image_at(file,root,session,&im,true)) return false;
    if (!im) return true;
    reloc_row_t *rows=mogo_calloc(im->count?im->count:1,sizeof *rows);
    if (!rows) { mogo_free(im); return false; }
    unsigned used=0;
    bool changed=false;
    const unsigned char *p=im->records;
    for (unsigned i=0;i<im->count;i++,p=advance(p)) {
        const char *rp=record_path(p);
        const char *suffix=file_tree_path_suffix(rp,old_prefix);
        if (!suffix) {
            char *copy=mogo_alloc(strlen(rp)+1);
            if (!copy) goto fail;
            strcpy(copy,rp);
            rows[used++]=(reloc_row_t){*p,copy};
            continue;
        }
        changed=true;
        if (!new_prefix || !*new_prefix) continue;
        char next_path[STORAGE_PATH_MAX];
        int n=snprintf(next_path,sizeof next_path,"%s%s",new_prefix,suffix);
        if (n<=0 || n>=STORAGE_PATH_MAX || !reading_valid_path(next_path,root)) continue;
        char *copy=mogo_alloc((size_t)n+1);
        if (!copy) goto fail;
        memcpy(copy,next_path,(size_t)n+1);
        rows[used++]=(reloc_row_t){*p,copy};
    }
    if (!changed) {
        for (unsigned i=0;i<used;i++) mogo_free(rows[i].path);
        mogo_free(rows);
        mogo_free(im);
        return true;
    }
    if (used>1) qsort(rows,used,sizeof *rows,reloc_cmp);
    unsigned dedup=0;
    size_t payload=0;
    for (unsigned i=0;i<used;i++) {
        if (dedup && !strcmp(rows[dedup-1].path,rows[i].path)) {
            rows[dedup-1].bits|=rows[i].bits;
            mogo_free(rows[i].path);
            continue;
        }
        payload+=strlen(rows[i].path)+2;
        rows[dedup++]=rows[i];
    }
    size_t total=sizeof(image_t)+payload;
    image_t *next=mogo_alloc(total);
    if (!next) { used=dedup; goto fail; }
    next->magic=MAGIC;
    next->size=(uint32_t)total;
    next->count=dedup;
    size_t at=0;
    for (unsigned i=0;i<dedup;i++) {
        size_t len=strlen(rows[i].path)+1;
        next->records[at]=rows[i].bits;
        memcpy(next->records+at+1,rows[i].path,len);
        at+=len+1;
        mogo_free(rows[i].path);
    }
    next->crc=storage_crc32(next->records,payload);
    bool ok=valid(next,total,root) && storage_file_replace_session(file,next,total,session);
    mogo_free(next);
    mogo_free(rows);
    mogo_free(im);
    return ok;
fail:
    for (unsigned i=0;i<used;i++) mogo_free(rows[i].path);
    mogo_free(rows);
    mogo_free(im);
    return false;
}

/* Two linear merge passes. Preserve records for books temporarily absent from
 * this scan. No live entry changes until the on-card image is read back. */
static size_t merge(const shelf_store_t *s,book_shelf_entry_t **list,unsigned flag,bool value,image_t *out) {
    const image_t *old=s->snapshot;
    const unsigned char *p=old?old->records:NULL;
    unsigned left=old?old->count:0,count=0;
    int i=0;
    size_t n=0;
    while (left || i<s->count) {
        int cmp=!left?-1:i==s->count?1:strcmp(list[i]->path,record_path(p));
        const char *path=cmp>0?record_path(p):list[i]->path;
        unsigned bits=cmp<0?0:*p;
        if (cmp<=0) {
            if (list[i]->selected) bits=value?bits|flag:bits&~flag;
            ++i;
        }
        if (cmp>=0) { p=advance(p); --left; }
        if (!bits) continue;
        if (++count>LIMIT) return 0;
        size_t len=strlen(path)+1;
        if (out) { out->records[n]=bits; memcpy(out->records+n+1,path,len); }
        n+=len+1;
    }
    if (out) {
        out->magic=MAGIC; out->count=count; out->size=(uint32_t)(sizeof *out+n);
        out->crc=storage_crc32(out->records,n);
    }
    return sizeof *out+n;
}
bool shelf_store_change(shelf_store_t *s,unsigned flag,bool value) {
    if (s->damaged || s->incomplete || (flag!=SHELF_FAVORITE && flag!=SHELF_HIDDEN) ||
        !book_shelf_selected_count(s->items,s->count) || !matches(s,s->snapshot)) return false;
    for (int i=0;i<s->count;i++) if (s->items[i].selected) {
        const book_shelf_entry_t *e=s->items+i;
        struct stat st;
        if (storage_file_writers(e->path) || stat(e->path,&st) || !S_ISREG(st.st_mode) ||
            (uint32_t)st.st_size!=e->size || st.st_mtime!=e->modified) return false;
    }
    book_shelf_entry_t **list=ordered(s);
    if (!list) return false;
    size_t n=merge(s,list,flag,value,NULL);
    image_t *next=n?mogo_alloc(n):NULL;
    if (next) merge(s,list,flag,value,next);
    mogo_free(list);
    if (!next || !valid(next,n,s->root) || !current(s) ||
        !storage_file_replace_session(s->file,next,n,s->session) || !matches(s,next)) {
        mogo_free(next);
        return false;
    }
    for (int i=0;i<s->count;i++) if (s->items[i].selected) {
        if (flag==SHELF_HIDDEN) s->items[i].hidden=value;
        else s->items[i].favorite=value;
        s->items[i].selected=false;
    }
    mogo_free(s->snapshot);
    s->snapshot=next;
    s->volume_revision=storage_volume_revision(STORAGE_SD);
    return true;
}

static void notify_moved_books(const char *old_dir,const char *new_dir,unsigned depth,
                               shelf_path_cb_t cb,void *ctx) {
    if (!cb || depth>8) return;
    DIR *d=opendir(new_dir);
    if (!d) return;
    char *buf=mogo_alloc(STORAGE_PATH_MAX*2);
    if (!buf) { closedir(d); return; }
    char *old_child=buf,*new_child=buf+STORAGE_PATH_MAX;
    struct dirent *e;
    while ((e=readdir(d))) {
        if (!strcmp(e->d_name,".") || !strcmp(e->d_name,"..")) continue;
        if (snprintf(old_child,STORAGE_PATH_MAX,"%s/%s",old_dir,e->d_name)>=STORAGE_PATH_MAX ||
            snprintf(new_child,STORAGE_PATH_MAX,"%s/%s",new_dir,e->d_name)>=STORAGE_PATH_MAX) continue;
        struct stat st;
        if (stat(new_child,&st)) continue;
        if (S_ISDIR(st.st_mode)) notify_moved_books(old_child,new_child,depth+1,cb,ctx);
        else if (S_ISREG(st.st_mode) && file_tree_is_book_path(new_child)) cb(old_child,new_child,ctx);
    }
    mogo_free(buf);
    closedir(d);
}

file_tree_err_t shelf_store_create_category(shelf_store_t *s,const char *name) {
    if (!s || !s->root || !file_tree_category_name_valid(name)) return FT_ERR_ARG;
    if (!storage_card_io_available() || !storage_session_valid(STORAGE_SD,s->session)) return FT_ERR_IO;
    if (s->folder_count>=FOLDERS) return FT_ERR_SIZE;
    if (!storage_mkdirs(s->root)) return FT_ERR_IO;
    char path[STORAGE_PATH_MAX];
    int n=snprintf(path,sizeof path,"%s/%s",s->root,name);
    if (n<=0 || n>=STORAGE_PATH_MAX) return FT_ERR_SIZE;
    struct stat st;
    errno=0;
    if (!stat(path,&st)) return FT_ERR_EXISTS;
    if (errno!=ENOENT && errno!=-ENOENT) return FT_ERR_IO;
    if (mkdir(path,0775)) return FT_ERR_IO;
    return FT_OK;
}

file_tree_err_t shelf_store_rename_category(shelf_store_t *s,const char *old_name,const char *new_name,
                                            shelf_path_cb_t on_move,void *ctx) {
    if (!s || !s->root || !old_name || !*old_name || !file_tree_category_name_valid(new_name))
        return FT_ERR_ARG;
    if (!storage_card_io_available() || !storage_session_valid(STORAGE_SD,s->session)) return FT_ERR_IO;
    if (!strcmp(old_name,new_name)) return FT_OK;
    char old_dir[STORAGE_PATH_MAX],new_dir[STORAGE_PATH_MAX];
    if (snprintf(old_dir,sizeof old_dir,"%s/%s",s->root,old_name)>=STORAGE_PATH_MAX ||
        snprintf(new_dir,sizeof new_dir,"%s/%s",s->root,new_name)>=STORAGE_PATH_MAX) return FT_ERR_SIZE;
    file_tree_err_t err=file_tree_move(old_dir,new_dir);
    if (err!=FT_OK) return err;
    (void)shelf_store_relocate_index(s->file,s->root,s->session,old_dir,new_dir);
    for (int i=0;i<s->folder_count;i++) {
        if (!strcmp(s->folders[i],old_name)) {
            char *copy=mogo_alloc(strlen(new_name)+1);
            if (copy) { strcpy(copy,new_name); mogo_free(s->folders[i]); s->folders[i]=copy; }
            break;
        }
    }
    (void)save_order_list(s->file,s->session,s->folders,s->folder_count);
    notify_moved_books(old_dir,new_dir,0,on_move,ctx);
    return FT_OK;
}

file_tree_err_t shelf_store_move_selected(shelf_store_t *s,const char *dest_dir,const char *only_under,
                                          unsigned *moved,shelf_path_cb_t on_move,void *ctx) {
    if (moved) *moved=0;
    if (!s || !s->root || !dest_dir || !*dest_dir) return FT_ERR_ARG;
    if (!storage_card_io_available() || !storage_session_valid(STORAGE_SD,s->session)) return FT_ERR_IO;
    struct stat dst_st;
    if (stat(dest_dir,&dst_st) || !S_ISDIR(dst_st.st_mode)) return FT_ERR_NOT_FOUND;
    bool to_root=!strcmp(dest_dir,s->root);
    /* Preflight every selected target before mutating any file. */
    for (int i=0;i<s->count;i++) {
        const book_shelf_entry_t *e=s->items+i;
        if (!e->selected) continue;
        if (only_under && !file_tree_same_or_below(e->path,only_under)) continue;
        if (storage_file_writers(e->path)) return FT_ERR_IO;
        if (!to_root && file_tree_same_or_below(e->path,dest_dir)) continue;
        const char *base=strrchr(e->path,'/');
        if (!base || !base[1]) return FT_ERR_ARG;
        char target[STORAGE_PATH_MAX];
        if (snprintf(target,sizeof target,"%s/%s",dest_dir,base+1)>=STORAGE_PATH_MAX) return FT_ERR_SIZE;
        if (!strcmp(e->path,target)) continue;
        struct stat st;
        errno=0;
        if (!stat(target,&st)) return FT_ERR_EXISTS;
        if (errno!=ENOENT && errno!=-ENOENT) return FT_ERR_IO;
    }
    for (int i=0;i<s->count;i++) {
        book_shelf_entry_t *e=s->items+i;
        if (!e->selected) continue;
        if (only_under && !file_tree_same_or_below(e->path,only_under)) continue;
        if (!to_root && file_tree_same_or_below(e->path,dest_dir)) continue;
        const char *base=strrchr(e->path,'/');
        char target[STORAGE_PATH_MAX];
        snprintf(target,sizeof target,"%s/%s",dest_dir,base+1);
        if (!strcmp(e->path,target)) continue;
        file_tree_err_t err=file_tree_move(e->path,target);
        if (err!=FT_OK) return err;
        (void)shelf_store_relocate_index(s->file,s->root,s->session,e->path,target);
        if (on_move) on_move(e->path,target,ctx);
        if (moved) ++*moved;
    }
    return FT_OK;
}

file_tree_err_t shelf_store_delete_selected(shelf_store_t *s,unsigned *deleted,
                                            shelf_path_cb_t on_delete,void *ctx) {
    if (deleted) *deleted=0;
    if (!s || !s->root) return FT_ERR_ARG;
    if (!storage_card_io_available() || !storage_session_valid(STORAGE_SD,s->session)) return FT_ERR_IO;
    file_tree_err_t last_err=FT_OK;
    for (int i=0;i<s->count;i++) {
        book_shelf_entry_t *e=s->items+i;
        if (!e->selected) continue;
        if (storage_file_writers(e->path)) { last_err=FT_ERR_IO; continue; }
        if (unlink(e->path)) { last_err=FT_ERR_IO; continue; }
        (void)shelf_store_relocate_index(s->file,s->root,s->session,e->path,NULL);
        if (on_delete) on_delete(e->path,NULL,ctx);
        if (deleted) ++*deleted;
    }
    return last_err;
}

static bool plan_push(shelf_plan_t *plan,shelf_plan_action_t action,const char *from,const char *to,file_tree_err_t err) {
    if (plan->count>=PLAN_MAX) { plan->error=FT_ERR_SIZE; return false; }
    if (plan->count==plan->capacity) {
        unsigned cap=plan->capacity?plan->capacity*2:16;
        if (cap>PLAN_MAX) cap=PLAN_MAX;
        shelf_plan_item_t *next=mogo_realloc(plan->items,cap*sizeof *next);
        if (!next) { plan->error=FT_ERR_NO_MEM; return false; }
        plan->items=next;
        plan->capacity=cap;
    }
    shelf_plan_item_t *it=plan->items+plan->count++;
    memset(it,0,sizeof *it);
    it->action=action;
    it->error=err;
    if (from) snprintf(it->from,sizeof it->from,"%s",from);
    if (to) snprintf(it->to,sizeof it->to,"%s",to);
    if (action==SH_PLAN_MOVE) ++plan->moves;
    if (err!=FT_OK && plan->error==FT_OK) plan->error=err;
    return true;
}
void shelf_plan_delete_category(const shelf_store_t *s,const char *folder_name,shelf_plan_t *plan) {
    shelf_plan_clear(plan);
    if (!s || !s->root || !folder_name || !*folder_name) { plan->error=FT_ERR_ARG; return; }
    char src_dir[STORAGE_PATH_MAX];
    if (snprintf(src_dir,sizeof src_dir,"%s/%s",s->root,folder_name)>=STORAGE_PATH_MAX) {
        plan->error=FT_ERR_SIZE; return;
    }
    DIR *d=opendir(src_dir);
    if (!d) { plan->error=FT_ERR_NOT_FOUND; return; }
    for (;;) {
        errno=0;
        struct dirent *e=readdir(d);
        if (!e) { if (errno) plan->error=FT_ERR_IO; break; }
        if (!strcmp(e->d_name,".") || !strcmp(e->d_name,"..")) continue;
        char from[STORAGE_PATH_MAX],to[STORAGE_PATH_MAX];
        if (snprintf(from,sizeof from,"%s/%s",src_dir,e->d_name)>=STORAGE_PATH_MAX ||
            snprintf(to,sizeof to,"%s/%s",s->root,e->d_name)>=STORAGE_PATH_MAX) {
            plan_push(plan,SH_PLAN_CONFLICT,src_dir,s->root,FT_ERR_SIZE);
            continue;
        }
        struct stat st;
        if (stat(from,&st)) {
            plan_push(plan,SH_PLAN_CONFLICT,from,to,FT_ERR_IO);
            continue;
        }
        if (e->d_name[0]=='.' || !S_ISREG(st.st_mode) || !file_tree_is_book_path(from)) {
            plan_push(plan,SH_PLAN_CONFLICT,from,s->root,FT_ERR_UNSUPPORTED);
            continue;
        }
        struct stat dst;
        errno=0;
        if (!stat(to,&dst)) {
            plan_push(plan,SH_PLAN_CONFLICT,from,to,FT_ERR_EXISTS);
            continue;
        }
        if (errno!=ENOENT && errno!=-ENOENT) {
            plan_push(plan,SH_PLAN_CONFLICT,from,to,FT_ERR_IO);
            continue;
        }
        if (!plan_push(plan,SH_PLAN_MOVE,from,to,FT_OK)) break;
    }
    closedir(d);
    (void)plan_push(plan,SH_PLAN_REMOVE,src_dir,"",FT_OK);
}
file_tree_err_t shelf_plan_execute(shelf_store_t *s,shelf_plan_t *plan,
                                   shelf_path_cb_t on_move,void *ctx) {
    if (!s || !plan || plan->error!=FT_OK) return plan?plan->error:FT_ERR_ARG;
    if (!storage_card_io_available() || !storage_session_valid(STORAGE_SD,s->session)) return FT_ERR_IO;
    plan->completed=0;
    for (unsigned i=0;i<plan->count;i++) {
        const shelf_plan_item_t *it=plan->items+i;
        if (it->action==SH_PLAN_MOVE) {
            file_tree_err_t err=file_tree_move(it->from,it->to);
            if (err!=FT_OK) return err;
            (void)shelf_store_relocate_index(s->file,s->root,s->session,it->from,it->to);
            if (on_move) on_move(it->from,it->to,ctx);
            ++plan->completed;
        } else if (it->action==SH_PLAN_REMOVE) {
            if (rmdir(it->from)) return FT_ERR_IO;
        }
    }
    return FT_OK;
}

void shelf_store_release(shelf_store_t *s) {
    for (int i=0;i<s->folder_count;i++) mogo_free(s->folders[i]);
    for (unsigned i=0;i<9;i++) mogo_free(s->covers[i].pixels);
    mogo_free(s->folders);
    mogo_free(s->items);
    mogo_free(s->snapshot);
    memset(s,0,sizeof *s);
}
static bool add_book(shelf_store_t *s,const char *path,const char *name,const struct stat *st,
                     const reading_recent_t *recent) {
    const char *ext=strrchr(name,'.');
    if (!ext || (strcasecmp(ext,".txt") && strcasecmp(ext,".epub") &&
        strcasecmp(ext,".mobi") && strcasecmp(ext,".azw3"))) return true;
    if (s->count==LIMIT || strlen(name)>=sizeof s->items->name || (uint64_t)st->st_size>UINT32_MAX) return false;
    if ((unsigned)s->count==s->capacity) {
        unsigned n=s->capacity?s->capacity+s->capacity/2:16;
        if (n>LIMIT) n=LIMIT;
        void *more=mogo_realloc(s->items,n*sizeof *s->items);
        if (!more) return false;
        s->capacity=n; s->items=more;
    }
    book_shelf_entry_t *item=s->items+s->count++;
    memset(item,0,sizeof *item);
    item->art_id=(uint32_t)s->count;
    strcpy(item->path,path);
    memcpy(item->name,name,(size_t)(ext-name));
    item->size=(uint32_t)st->st_size; item->modified=st->st_mtime;
    for (int i=0;i<READING_RECENT;i++) if (!strcmp(path,recent[i].path)) {
        item->recent=(uint32_t)(READING_RECENT-i);
        if (!strcasecmp(ext,".txt") && item->size && recent[i].pos.offset<=item->size) {
            item->has_progress=true;
            item->pct=(uint8_t)((uint64_t)recent[i].pos.offset*100/item->size);
        }
        break;
    }
    return true;
}
typedef struct pending { struct pending *next; char path[]; } pending_t;
static bool enqueue(pending_t **head,const char *path) {
    pending_t *d=mogo_alloc(sizeof *d+strlen(path)+1);
    if (!d) return false;
    strcpy(d->path,path);
    d->next=*head; *head=d;
    return true;
}
static bool add_folder(shelf_store_t *s,const char *name) {
    if (s->folder_count>=FOLDERS) return false;
    char *copy=mogo_alloc(strlen(name)+1);
    if (!copy) return false;
    strcpy(copy,name);
    s->folders[s->folder_count++]=copy;
    return true;
}
static void scan_books(shelf_store_t *s,const char *root,const char *file,const reading_recent_t *recent,
                       bool (*stop)(void *),void *ctx) {
    shelf_store_release(s);
    s->root=root; s->file=file;
    s->session=storage_card_session(); s->revision=storage_revision();
    uint32_t vol=storage_volume_revision(STORAGE_SD);
    if (!storage_card_io_available()) return;
    pending_t *head=NULL;
    s->folders=mogo_calloc(FOLDERS,sizeof(char *));
    bool ok=s->folders && enqueue(&head,root);
    unsigned dirs=0;
    while (head) {
        pending_t *here=head;
        head=head->next;
        if (ok && stop && stop(ctx)) ok=false;
        DIR *d=ok?opendir(here->path):NULL;
        if (!d && ok) ok=!strcmp(here->path,root) && (errno==ENOENT || errno==-ENOENT);
        while (d && ok) {
            if (stop && (s->count>256 || dirs>256 || s->incomplete || stop(ctx))) { ok=false; break; }
            errno=0;
            struct dirent *entry=readdir(d);
            if (!entry) { if (errno) ok=false; break; }
            const char *name=entry->d_name;
            if (*name=='.' || strchr(name,'/') || strchr(name,'\\')) continue;
            char path[STORAGE_PATH_MAX];
            int len=snprintf(path,sizeof path,"%s/%s",here->path,name);
            struct stat st;
            if (len<0 || len>=STORAGE_PATH_MAX || stat(path,&st)) { s->incomplete=true; continue; }
            if (S_ISDIR(st.st_mode)) {
                if (!strcmp(here->path,root) && !add_folder(s,name)) s->incomplete=true;
                ok=++dirs<=LIMIT && enqueue(&head,path);
            } else if (S_ISREG(st.st_mode)) ok=add_book(s,path,name,&st,recent);
        }
        if (d && closedir(d)) ok=false;
        mogo_free(here);
    }
    if (!ok || !current(s)) s->incomplete=true;
    if (stop) {
        /* No index recovery, category order or reusable volume snapshot for
         * speculative reads. All open directories have already been closed. */
        if (s->incomplete || stop(ctx)) { s->incomplete=true; return; }
        s->damaged=!restore(s,false);
        if (stop(ctx) || vol!=storage_volume_revision(STORAGE_SD)) s->incomplete=true;
        return;
    }
    if (s->folder_count>1) qsort(s->folders,(size_t)s->folder_count,sizeof *s->folders,folder_order);
    apply_saved_order(s);
    s->damaged=!restore(s,true);
    if (!s->incomplete && !s->damaged && vol==storage_volume_revision(STORAGE_SD))
        s->volume_revision=vol;
}

void shelf_store_scan(shelf_store_t *s,const char *root,const char *file,const reading_recent_t *recent) {
    scan_books(s,root,file,recent,NULL,NULL);
}

void shelf_store_probe(shelf_store_t *s,const char *root,const char *file,const reading_recent_t *recent,
                       bool (*stop)(void *),void *ctx) {
    if (stop) scan_books(s,root,file,recent,stop,ctx);
}
