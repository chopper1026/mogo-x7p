// SPDX-License-Identifier: GPL-3.0-only
/* Directory-only rotation adapted from E4P wallpaper_order. Prepare while
 * mounted. Never advance the persistent cursor for a preview or a retry. */
#include "wall_art.h"
#include "storage_file.h"
#include "mogo_memory.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

static bool valid_standby_mode(uint8_t m) {
    return m<=WALL_ART_CROP || clock_wall(m) || calendar_wall(m) ||
           ticket_wall(m) || collage_wall(m) || bookmark_wall(m);
}
static bool valid_shutdown_mode(uint8_t m) {
    return m<=WALL_CROP || m==WALL_OFF_FIT || m==WALL_OFF_CROP ||
           calendar_wall(m) || ticket_wall(m) || collage_wall(m);
}

bool wall_record_valid(const wall_record_t *r,const char *root) {
    wallpaper_settings_t p=r->prefs;
    wall_order_t o=r->order;
    if (!valid_standby_mode(p.standby) || !valid_shutdown_mode(p.shutdown) ||
        p.reserved || p.hint>1 ||
        r->ticket_style>=TICKET_STYLE_COUNT || r->off_ticket_style>=TICKET_STYLE_COUNT ||
        r->reserved[0] || r->reserved[1] ||
        o.interval>5 || o.used>wall_locks(o.interval) || o.shuffle>1 || o.reserved ||
        (o.interval && (!o.seed || !custom_wall(p.standby)))) return false;
    for (int i=0;i<2;i++) {
        if (*r->paths[i]) {
            if (!gallery_path(root,r->paths[i])) return false;
        } else if (custom_wall(i?p.shutdown:p.standby)) return false;
    }
    if (*r->bookmark_path) {
        if (!gallery_path(root,r->bookmark_path)) return false;
    } else if (bookmark_wall(p.standby)) return false;
    return true;
}
void wall_art_release(wall_art_t *a) {
    for (unsigned i=0;i<2;i++) book_wallpaper_clear(&a->cache[i]);
    mogo_free(a->bookmark.image.gray);
    mogo_free(a->bookmark.image.alpha);
    memset(&a->bookmark,0,sizeof a->bookmark);
    a->staged=false;
    a->attempt=0;
}

static uint32_t shuffle_step(uint32_t x) {
    x^=x<<13; x^=x>>17;
    return x^(x<<5);
}
static void permutation(uint8_t *ids,unsigned count,wall_order_t state) {
    for (unsigned i=0;i<count;i++) ids[i]=i;
    if (!state.shuffle) return;
    for (unsigned i=count-1;i;i--) {
        state.seed=shuffle_step(state.seed);
        unsigned j=state.seed%(i+1);
        uint8_t tmp=ids[i]; ids[i]=ids[j]; ids[j]=tmp;
    }
}
bool wall_art_rotate(wall_art_t *a,const char *root) {
    gallery_t *g=mogo_calloc(1,sizeof *g);
    if (!g) return false;
    gallery_open(g,root,NULL,GALLERY_ROTATE);
    wall_order_t next=a->saved.order;
    unsigned n=g->count;
    bool ready=false;
    if (n) {
        uint8_t ids[GALLERY_LIMIT];
        permutation(ids,n,next);
        unsigned at=0;
        while (at<n && strcasecmp(g->paths[ids[at]],a->saved.paths[0])) at++;
        if (at==n) { at=next.position=next.used=0; }
        if (next.position>=n) next.position=0;
        bool advance=next.used>=wall_locks(next.interval);
        if (advance) {
            next.used=0;
            if (next.shuffle && ++next.position>=n) {
                unsigned last=ids[at];
                next.position=0; next.seed=shuffle_step(next.seed);
                permutation(ids,n,next);
                at=n>1 && ids[0]==last?1:0;
            } else at=(at+1)%n;
        }
        /* Inspect each candidate once. Do not discard a still-valid frame
         * when a neighbour cannot decode. */
        for (unsigned i=0;i<n && gallery_current(g);i++,at=(at+1)%n) {
            const char *path=g->paths[ids[at]];
            if (!book_wallpaper_ready(a->cache,path)) {
                if (!gallery_select(g,ids[at])) continue;
                book_wallpaper_clear(a->cache);
                a->cache[0]=g->photo;
                memset(&g->photo,0,sizeof g->photo);
            }
            if (i) next.used=0;
            a->pending=next;
            ready=true;
            break;
        }
    }
    gallery_close(g);
    mogo_free(g);
    return ready;
}

static bool bookmark_ready(const bookmark_art_t *b,const char *path) {
    if (!b || !b->image.gray || !b->image.alpha || !path || !*path || strcmp(b->path,path)) return false;
    if (storage_session_valid(STORAGE_SD,b->session))
        return storage_card_io_available() && !storage_file_writers(b->path) &&
               storage_path_revision(b->path)==b->revision;
    return storage_session_preserved(STORAGE_SD,b->session) &&
           !storage_file_writers(path) && storage_path_revision(path)==b->revision;
}
static void bookmark_clear(bookmark_art_t *b) {
    if (!b) return;
    mogo_free(b->image.gray);
    mogo_free(b->image.alpha);
    memset(b,0,sizeof *b);
}
static bool bookmark_prepare(bookmark_art_t *b,const char *path) {
    if (!path || !*path) { bookmark_clear(b); return false; }
    if (bookmark_ready(b,path)) return true;
    bookmark_clear(b);
    uint32_t session=storage_card_session(),rev=0;
    uint8_t *g=NULL,*a=NULL;
    unsigned w=0,h=0;
    if (!gallery_read_alpha(path,session,&g,&a,&w,&h,&rev)) return false;
    snprintf(b->path,sizeof b->path,"%s",path);
    b->session=session; b->revision=rev;
    b->image=(bookmark_image_t){g,a,w,h};
    return true;
}

void wall_art_prepare(wall_art_t *a,const char *root) {
    if (!storage_card_io_available()) return;
    for (unsigned i=0;i<2;i++) {
        unsigned mode=i?a->saved.prefs.shutdown:a->saved.prefs.standby;
        book_wallpaper_t *cache=&a->cache[i];
        const char *path=a->saved.paths[i];
        if (!custom_wall(mode)) { book_wallpaper_clear(cache); continue; }
        if (!i && a->saved.order.interval) {
            if (a->staged && book_wallpaper_ready(cache,cache->path)) continue;
            a->staged=wall_art_rotate(a,root);
            if (a->staged) continue;
        }
        if (!book_wallpaper_ready(cache,path))
            gallery_read(cache,path,storage_card_session());
    }
    if (bookmark_wall(a->saved.prefs.standby) && *a->saved.bookmark_path)
        bookmark_prepare(&a->bookmark,a->saved.bookmark_path);
    else if (!bookmark_wall(a->saved.prefs.standby))
        bookmark_clear(&a->bookmark);
}
bool wall_art_draw(wall_art_t *a,mogo_canvas_t *c,mogo_rect_t area,uint8_t mode) {
    if (bookmark_wall(mode)) {
        const char *path=a->saved.bookmark_path;
        if (!*path) return false;
        if (!bookmark_ready(&a->bookmark,path) && !bookmark_prepare(&a->bookmark,path)) return false;
        return bookmark_cover_draw(a->bookmark.image.gray,a->bookmark.image.alpha,
                                   a->bookmark.image.width,a->bookmark.image.height,
                                   c,area,!fit_wall(mode)) &&
               bookmark_ready(&a->bookmark,path);
    }
    if (!custom_wall(mode)) return false;
    unsigned i=mode>=WALL_OFF_FIT;
    book_wallpaper_t *cache=&a->cache[i];
    const char *path=!i && a->staged?cache->path:a->saved.paths[i];
    return book_wallpaper_ready(cache,path) &&
        gallery_render(&cache->image,c,area,!fit_wall(mode),true) && book_wallpaper_ready(cache,path);
}
void wall_art_presented(wall_art_t *a) {
    if (a->shown || !a->staged || !a->saved.order.interval ||
        !book_wallpaper_ready(a->cache,a->cache->path)) return;
    a->shown=true;
    a->saved.order=a->pending;
    a->saved.order.used++;
    memset(a->saved.paths[0],0,sizeof a->saved.paths[0]);
    strcpy(a->saved.paths[0],a->cache->path);
    a->dirty=true;
}
