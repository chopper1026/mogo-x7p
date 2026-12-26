// SPDX-License-Identifier: GPL-3.0-only
#include "book_wallpaper.h"
#include "app/book_cover_auto.h"
#include "book/book_art.h"
#include "reading_state.h"
#include "shelf_store.h"
#include "storage_file.h"
#include "mogo_memory.h"
#include <string.h>
#include <strings.h>

void book_wallpaper_clear(book_wallpaper_t *w) {
    mogo_free(w->image.gray);
    memset(w,0,sizeof *w);
}

/* The storage watch uses in-memory counters. Never open a file or wait
 * for storage when the PM state machine asks for its final frame. */
static bool current(const book_wallpaper_t *w) {
    return storage_card_io_available() && storage_session_valid(STORAGE_SD,w->session) &&
           !storage_file_writers(w->path) && storage_path_revision(w->path)==w->revision;
}
bool book_wallpaper_ready(const book_wallpaper_t *w,const char *path) {
    if (!w->image.gray || strcmp(w->path,path)) return false;
    if (storage_session_valid(STORAGE_SD,w->session)) return current(w);
    return storage_session_preserved(STORAGE_SD,w->session) &&
           !storage_file_writers(path) && storage_path_revision(path)==w->revision;
}

static bool automatic(cover_image_t *im,const char *path,const char *author) {
    const char *name=strrchr(path,'/');
    name=name?name+1:path;
    const char *ext=strrchr(name,'.');
    char title[256];
    if (!ext || ext==name || (size_t)(ext-name)>=sizeof title) return false;
    memcpy(title,name,ext-name);
    title[ext-name]=0;
    im->width=176; im->height=240;
    im->gray=mogo_alloc(im->width*im->height);
    return im->gray && book_auto_cover_render(path,title,author,im->width,im->height,im->gray);
}

/* A verified embedded shelf image is preferable to a generated title.
 * The shelf cache checks the full owner (including the sampled file data).
 * It packs the even pixel into the high half of each byte. */
static bool cached_cover(book_wallpaper_t *w,const reading_owner_t *owner,const char *card) {
    shelf_cover_t slot={0};
    storage_lock();
    bool ok=current(w) && shelf_load_cached_art(card,owner,w->revision,NULL,&slot);
    storage_unlock();
    if (!ok) return false;
    uint8_t *pixels=mogo_alloc(COVER_W*COVER_H);
    if (pixels) {
        for (unsigned i=0;i<COVER_W*COVER_H/2;i++) {
            pixels[2*i]=(slot.pixels[i]>>4)*17;
            pixels[2*i+1]=(slot.pixels[i]&15)*17;
        }
        w->image=(cover_image_t){pixels,COVER_W,COVER_H};
    }
    mogo_free(slot.pixels);
    return pixels!=NULL;
}

static void load_cover(book_wallpaper_t *w,const char *path,const char *card) {
    if (!path || !*path || strlen(path)>=sizeof w->path || !storage_card_io_available()) return;
    const char *ext=strrchr(path,'.');
    if (!ext) return;
    bool epub=!strcasecmp(ext,".epub");
    bool palm=!strcasecmp(ext,".mobi") || !strcasecmp(ext,".azw3");
    if (!epub && !palm && strcasecmp(ext,".txt")) return;
    strcpy(w->path,path);
    book_art_t art={0};
    reading_owner_t before={0},after={0};
    int64_t mtime=0,check=0;
    storage_lock();
    w->session=storage_card_session();
    w->revision=storage_path_revision(path);
    bool ok=current(w) && reading_identify(path,&before,&mtime);
    if (ok && (epub || palm)) {
        const size_t reserve=2*1024*1024+MOGO_PIXELS;
        size_t free_bytes=mogo_available();
        size_t limit=free_bytes>reserve?free_bytes-reserve:0;
        if (epub) epub_art(path,&art,limit);
        else palm_art(path,&art,limit);
    }
    storage_unlock();
    if (!ok) return;

    bool decoded=art.data && cover_portrait(art.data,art.size,&w->image);
    mogo_free(art.data);
    w->retryable=!decoded && (epub || palm);
    if (decoded) w->source=COVER_ORIGINAL;
    else if (w->retryable && cached_cover(w,&before,card)) w->source=COVER_CACHED;
    else {
        w->source=COVER_TITLE;
        ok=automatic(&w->image,path,art.author);
    }
    storage_lock();
    ok=ok && current(w) && reading_identify(path,&after,&check) &&
        mtime==check && before.bytes==after.bytes && before.sample==after.sample && current(w);
    storage_unlock();
    if (!ok) book_wallpaper_clear(w);
}


void book_wallpaper_prepare(book_wallpaper_t *w,const char *path,const char *card) {
    bool reuse=path && book_wallpaper_ready(w,path);
    if (reuse && !w->retryable) return;
    if (!reuse) book_wallpaper_clear(w);
    book_wallpaper_t next={0};
    load_cover(&next,path,card);
    /* Do not replace an existing thumbnail with a title on a failed retry.
     * Never borrow pixels from another session, path or file revision. */
    if (reuse && book_wallpaper_ready(w,path) &&
        (!next.image.gray || next.source>=w->source)) {
        book_wallpaper_clear(&next);
        return;
    }
    book_wallpaper_clear(w);
    *w=next;
}
