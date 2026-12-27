// SPDX-License-Identifier: GPL-3.0-only
/* One handle owned by the UI thread only during a bounded decode. */
#include "gallery.h"
#include "mogo_memory.h"
#include "storage_file.h"
#include "../../../assets/mogo/gray.inc"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

bool gallery_filename(const char *name) {
    if (!name || !*name || *name=='.' || strpbrk(name,"/\\")) return false;
    const char *ext=strrchr(name,'.');
    return ext && (!strcasecmp(ext,".png") || !strcasecmp(ext,".jpg") || !strcasecmp(ext,".jpeg"));
}
bool gallery_path(const char *root,const char *path) {
    size_t n=strlen(root);
    if (strnlen(path,STORAGE_PATH_MAX)>=STORAGE_PATH_MAX || strncmp(path,root,n) || path[n]!='/') return false;
    for (const char *p=path+n+1;;) {
        if (!*p || *p=='.' || *p=='/' || strchr(p,'\\')) return false;
        const char *next=strchr(p,'/');
        if (!next) return gallery_filename(p);
        p=next+1;
    }
}
typedef struct {
    FILE *file;
    uint32_t session;
    cover_cancel_fn cancel;
    void *cancel_ctx;
    bool aborted;
    uint8_t data[4096];
    size_t pos,len;
} input_t;
static bool live(uint32_t session) {
    return storage_card_io_available() && storage_session_valid(STORAGE_SD,session);
}
static bool read_block(void *source,uint8_t *dst,size_t n) {
    input_t *in=source;
    while (n) {
        if (in->cancel && in->cancel(in->cancel_ctx)) { in->aborted=true; return false; }
        if (in->pos==in->len) {
            if (!live(in->session)) return false;
            in->pos=0;
            in->len=fread(in->data,1,sizeof in->data,in->file);
            if (!in->len) return false;
        }
        size_t k=in->len-in->pos;
        if (k>n) k=n;
        if (dst) { memcpy(dst,in->data+in->pos,k); dst+=k; }
        n-=k; in->pos+=k;
    }
    return true;
}
bool gallery_read(book_wallpaper_t *photo,const char *path,uint32_t session) {
    book_wallpaper_clear(photo);
    if (!*path) return cover_portrait(mogo_gray_test,sizeof mogo_gray_test,&photo->image);
    if (strlen(path)>=sizeof photo->path || !live(session)) return false;
    strcpy(photo->path,path);
    photo->session=session;
    input_t *in=mogo_calloc(1,sizeof *in);
    if (!in) return false;
    in->session=session;
    storage_lock();
    photo->revision=storage_path_revision(path);
    struct stat s;
    bool ok=live(session) && !storage_file_writers(path) && !stat(path,&s) && S_ISREG(s.st_mode) &&
        s.st_size>0 && (uint64_t)s.st_size<=PHOTO_BYTES_LIMIT;
    if (ok) in->file=fopen(path,"rb");
    ok=in->file && cover_stream(read_block,in,s.st_size,&photo->image);
    if (in->file && fclose(in->file)) ok=false;
    ok=ok && live(session) && book_wallpaper_ready(photo,path);
    storage_unlock();
    mogo_free(in);
    if (!ok) book_wallpaper_clear(photo);
    return ok;
}
bool gallery_read_thumb(cover_image_t *out,const char *path,uint32_t session,
                        unsigned max_w,unsigned max_h,bool crop,
                        cover_cancel_fn cancel,void *cancel_ctx,bool *cancelled_out) {
    if (cancelled_out) *cancelled_out=false;
    if (!out || out->gray || !path || !*path || strlen(path)>=STORAGE_PATH_MAX || !live(session))
        return false;
    if (cancel && cancel(cancel_ctx)) { if (cancelled_out) *cancelled_out=true; return false; }
    input_t *in=mogo_calloc(1,sizeof *in);
    if (!in) return false;
    in->session=session; in->cancel=cancel; in->cancel_ctx=cancel_ctx;
    storage_lock();
    uint32_t rev=storage_path_revision(path);
    struct stat s;
    bool ok=live(session) && !storage_file_writers(path) && !stat(path,&s) && S_ISREG(s.st_mode) &&
        s.st_size>0 && (uint64_t)s.st_size<=PHOTO_BYTES_LIMIT;
    if (ok) in->file=fopen(path,"rb");
    ok=in->file && cover_stream_fast(read_block,in,s.st_size,max_w,max_h,crop,cancel,cancel_ctx,out);
    if (in->file && fclose(in->file)) ok=false;
    ok=ok && !in->aborted && (!cancel || !cancel(cancel_ctx)) &&
       live(session) && !storage_file_writers(path) && storage_path_revision(path)==rev;
    storage_unlock();
    bool aborted=in->aborted || (cancel && cancel(cancel_ctx));
    mogo_free(in);
    if (!ok) {
        mogo_free(out->gray);
        memset(out,0,sizeof *out);
        if (cancelled_out && aborted) *cancelled_out=true;
    }
    return ok;
}
bool gallery_read_alpha(const char *path,uint32_t session,
                        uint8_t **out_gray,uint8_t **out_alpha,unsigned *out_w,unsigned *out_h,
                        uint32_t *out_rev) {
    if (!path || !*path || strlen(path)>=STORAGE_PATH_MAX || !live(session) ||
        !out_gray || !out_alpha || !out_w || !out_h) return false;
    *out_gray=NULL; *out_alpha=NULL; *out_w=0; *out_h=0;
    input_t *in=mogo_calloc(1,sizeof *in);
    if (!in) return false;
    in->session=session;
    storage_lock();
    uint32_t rev=storage_path_revision(path);
    struct stat s;
    bool ok=live(session) && !storage_file_writers(path) && !stat(path,&s) && S_ISREG(s.st_mode) &&
        s.st_size>0 && (uint64_t)s.st_size<=PHOTO_BYTES_LIMIT;
    if (ok) in->file=fopen(path,"rb");
    ok=in->file && cover_stream_alpha(read_block,in,s.st_size,out_gray,out_alpha,out_w,out_h);
    if (in->file && fclose(in->file)) ok=false;
    ok=ok && live(session) && !storage_file_writers(path) && storage_path_revision(path)==rev;
    storage_unlock();
    mogo_free(in);
    if (!ok) {
        mogo_free(*out_gray); mogo_free(*out_alpha);
        *out_gray=NULL; *out_alpha=NULL; *out_w=0; *out_h=0;
    } else if (out_rev) *out_rev=rev;
    return ok;
}
bool gallery_read_alpha_thumb(const char *path,uint32_t session,
                              unsigned max_w,unsigned max_h,
                              cover_cancel_fn cancel,void *cancel_ctx,bool *cancelled_out,
                              uint8_t **out_gray,uint8_t **out_alpha,unsigned *out_w,unsigned *out_h) {
    if (cancelled_out) *cancelled_out=false;
    if (!path || !*path || strlen(path)>=STORAGE_PATH_MAX || !live(session) ||
        !out_gray || !out_alpha || !out_w || !out_h) return false;
    *out_gray=NULL; *out_alpha=NULL; *out_w=0; *out_h=0;
    if (cancel && cancel(cancel_ctx)) { if (cancelled_out) *cancelled_out=true; return false; }
    input_t *in=mogo_calloc(1,sizeof *in);
    if (!in) return false;
    in->session=session; in->cancel=cancel; in->cancel_ctx=cancel_ctx;
    storage_lock();
    uint32_t rev=storage_path_revision(path);
    struct stat s;
    bool ok=live(session) && !storage_file_writers(path) && !stat(path,&s) && S_ISREG(s.st_mode) &&
        s.st_size>0 && (uint64_t)s.st_size<=PHOTO_BYTES_LIMIT;
    if (ok) in->file=fopen(path,"rb");
    ok=in->file && cover_stream_alpha_fast(read_block,in,s.st_size,max_w,max_h,cancel,cancel_ctx,
                                           out_gray,out_alpha,out_w,out_h);
    if (in->file && fclose(in->file)) ok=false;
    ok=ok && !in->aborted && (!cancel || !cancel(cancel_ctx)) &&
       live(session) && !storage_file_writers(path) && storage_path_revision(path)==rev;
    storage_unlock();
    bool aborted=in->aborted || (cancel && cancel(cancel_ctx));
    mogo_free(in);
    if (!ok) {
        mogo_free(*out_gray); mogo_free(*out_alpha);
        *out_gray=NULL; *out_alpha=NULL; *out_w=0; *out_h=0;
        if (cancelled_out && aborted) *cancelled_out=true;
    }
    return ok;
}
void gallery_close(gallery_t *g) {
    book_wallpaper_clear(&g->photo);
    mogo_free(g->paths);
    memset(g,0,sizeof *g);
}
bool gallery_current(const gallery_t *g) {
    return g->paths && g->revision==storage_revision() &&
        (g->mounted?live(g->session):!storage_card_io_available()) &&
        (!g->photo.image.gray || !*g->photo.path || book_wallpaper_ready(&g->photo,g->photo.path));
}
bool gallery_select(gallery_t *g,unsigned i) {
    if (i>=g->count || !gallery_current(g)) return false;
    g->index=i; g->page=i/GALLERY_ROWS;
    g->error=!gallery_read(&g->photo,g->paths[i],g->session);
    return !g->error;
}
static void scan_folder(gallery_t *g,const char *folder,const char *skip) {
    if (!live(g->session)) return;
    DIR *d=opendir(folder);
    if (!d) return;
    struct dirent *ent;
    while (live(g->session) && (ent=readdir(d))) {
        if (!gallery_filename(ent->d_name)) continue;
        gallery_path_t path;
        int n=snprintf(path,sizeof path,"%s/%s",folder,ent->d_name);
        if (n<0 || (size_t)n>=sizeof path || (skip && !strcmp(skip,path))) continue;
        struct stat st;
        if (stat(path,&st) || !S_ISREG(st.st_mode)) continue;
        if (g->count==GALLERY_LIMIT) { g->limited=true; break; }
        strcpy(g->paths[g->count++],path);
    }
    closedir(d);
}
static int by_name(const void *a,const void *b) {
    int order=strcasecmp(strrchr(a,'/')+1,strrchr(b,'/')+1);
    return order?order:strcmp(a,b);
}
void gallery_open(gallery_t *g,const char *root,const char *selected,gallery_kind_t kind) {
    gallery_close(g);
    g->paths=mogo_calloc(GALLERY_LIMIT,sizeof *g->paths);
    if (!g->paths) { g->error=true; return; }
    storage_lock();
    g->mounted=storage_card_io_available();
    g->session=storage_card_session();
    g->revision=storage_revision();
    gallery_path_t folder;
    if (!g->mounted) g->count=kind==GALLERY_ALL;
    else if (kind==GALLERY_FOLDER) {
        if (selected && gallery_path(root,selected) && live(g->session)) {
            strcpy(g->paths[g->count++],selected);
            strcpy(folder,selected);
            *strrchr(folder,'/')=0;
            scan_folder(g,folder,selected);
        }
    } else if (kind==GALLERY_WALL_DIR || kind==GALLERY_COVERS_DIR) {
        const char *sub=kind==GALLERY_COVERS_DIR?"/pictures/covers":"/pictures/wallpapers";
        if (strlen(root)+strlen(sub)<sizeof folder) {
            strcpy(folder,root); strcat(folder,sub);
            scan_folder(g,folder,NULL);
        }
    } else if (kind==GALLERY_COVERS) {
        if (strlen(root)+strlen("/pictures/covers")<sizeof folder) {
            strcpy(folder,root); strcat(folder,"/pictures/covers");
            scan_folder(g,folder,NULL);
        }
        if (!g->count) {
            static const char *const fallback[]={"/pictures/wallpapers","/pictures","/images"};
            for (unsigned i=0;i<3 && !g->limited;i++)
                if (strlen(root)+strlen(fallback[i])<sizeof folder) {
                    strcpy(folder,root); strcat(folder,fallback[i]);
                    scan_folder(g,folder,NULL);
                }
        }
    } else {
        static const char *const dirs[]={"/pictures/wallpapers","/pictures/covers","/pictures/backgrounds",
                                          "/pictures","/images",""};
        if (kind==GALLERY_ALL) g->count=1; /* Built-in gray test has an empty path. */
        unsigned end=kind==GALLERY_ROTATE?1:kind==GALLERY_ALL?5:6;
        for (unsigned i=kind==GALLERY_ALL?3:0;i<end && !g->limited;i++)
            if (strlen(root)+strlen(dirs[i])<sizeof folder) {
                strcpy(folder,root); strcat(folder,dirs[i]);
                scan_folder(g,folder,NULL);
            }
    }
    storage_unlock();
    if (!gallery_current(g)) { gallery_close(g); g->error=true; return; }
    if (kind==GALLERY_FOLDER) gallery_select(g,0);
    if (kind==GALLERY_WALL || kind==GALLERY_ROTATE || kind==GALLERY_COVERS ||
        kind==GALLERY_WALL_DIR || kind==GALLERY_COVERS_DIR)
        qsort(g->paths,g->count,sizeof *g->paths,by_name);
}
