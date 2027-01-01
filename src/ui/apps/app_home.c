// SPDX-License-Identifier: GPL-3.0-only
/* X7pro owns the UI thread. Panel power, wake keys, USB and card sessions
 * are managed by the board services. The reader never retains a TF handle. */
#include "mogo_native.h"
#include "tts_setup.h"
#include "app/reader_tts_ui.h"
#include "services/tts_key.h"
#include "frontlight.h"
#include "font_library.h"
#include "font_prefetch.h"
#include <stdatomic.h>
#ifdef MOGO_HOST
#include <pthread.h>
#else
#include "platform/epd_memory.h"
#include "storage_internal.h"
#include "boards/board_service.h"
#endif
#include "../native/tab_trace.h"
#include "../native/touch_trace.h"
#include "ui/mogo_nav.h"
#include <stdio.h>
#include <string.h>
#include "storage.h"
#include "storage_file.h"
#include "services/reading_state.h"
#include "services/reader_bg.h"
#include "app/reader_pattern.h"
#include "app/typography.h"
#include "app/reader_annotations.h"
#include "app/shelf.h"
#include "app/settings_view.h"
#include "app/gallery_view.h"
#include "app/file_hub.h"
#include "app/file_manager.h"
#include "app/reading_sync_screen.h"
#include "services/wall_art.h"
#include "app/dashboard.h"
#include "app/theme_screen.h"
#include "display/theme_draw.h"
#include "display/reader_polish.h"
#include "app/journal_screen.h"
#include "app/book_ticket.h"
#include "app/book_lock_collage.h"
#include "book/book_art.h"
#include "services/book_wallpaper.h"
#include "system_time.h"
#include <errno.h>
#include "mogo_memory.h"
#include "app/reader_controls.h"
#include "app/reader_input.h"
#include "app/reader_chrome.h"
#include "app/reader_engine_view.h"
#include "app/reader_dictionary_view.h"
#include "cover/thumbnail.h"
#include "services/reader_pages.h"
#include "lock_view.h"
#include "reader_engine/re_toc.h"
#include "epd_waveform.h"
#include "book/book_dictionary.h"
#include "book/book_epub.h"
#include "book/book_txt_codec.h"
#include "app/ui_text.h"
#include "ui/ui_home_grid.h"
#include "platform/epd_locale.h"
#include <stdlib.h>
#include <dfs_posix.h>
#include <strings.h>
#include <sys/stat.h>

#define BOOK_ROOT STORAGE_SD_ROOT "/books"
#define PRIVATE_ROOT STORAGE_FLASH_ROOT "/mogo"
#define FORMAT_FILE PRIVATE_ROOT "/reader-format.bin"
#define FORMAT_MAGIC 0x31465458U
#define BG_FILE PRIVATE_ROOT "/reader-bg.bin"
#define BG_MAGIC 0x31474258U
#define NAV_FILE PRIVATE_ROOT "/nav-style.bin"
#define NAV_MAGIC 0x3156414eU
#define DASH_FILE PRIVATE_ROOT "/home-grid.bin"
#define DASH_MAGIC 0x31474858U
#define WALL_FILE PRIVATE_ROOT "/wallpaper.bin"
#define WALL_MAGIC 0x31575058U
#define SHELF_FILE PRIVATE_ROOT "/shelf-style.bin"
#define SHELF_MAGIC 0x31535358U
#define INPUT_FILE PRIVATE_ROOT "/reader-input.bin"
#define INPUT_MAGIC 0x31494D52U
#define CONTROL_FILE PRIVATE_ROOT "/controls.bin"
#define CONTROL_MAGIC 0x3143524dU
#define PROGRESS_MAGIC 0x3150474dU
#define DAYS_FILE PRIVATE_ROOT "/days.bin"
#define DAYS_MAGIC 0x3159444dU
#define RECENT_FILE PRIVATE_ROOT "/recent-v3.bin"
enum { HISTORY=READING_HISTORY, RECENT=READING_RECENT };
typedef reading_recent_t checkpoint_t;
typedef struct {
    checkpoint_t books[RECENT];
    uint32_t size,dark,paper;
} settings_t;
/* A single detached EPUB index and scaled images. No file, live layout,
 * bookmark or authoritative position is retained here. */
typedef struct {
    reading_owner_t owner;
    int64_t modified;
    uint32_t session,revision;
    book_epub_t *index;
    re_img_cache_t images;
    struct pending_art *art;
    char *text;
    size_t length,cursor;
    mogo_position_t hint;
} reopen_t;
typedef enum { DASHBOARD, SHELF, READING, PHOTOS, READ_SYNC } view_t;
enum { SHELF_SETTLE_MS=360, SHELF_PROBE_MS=180 };
typedef struct {
    mogo_canvas_t c;
    bool dirty,scan,paused,failed,available,unsaved,position_pending;
    view_t view;
    uint32_t session,revision,submitted;
    unsigned first,count;
    char folder[STORAGE_PATH_MAX];
    bool files;
    gallery_t photos;
    bool hub;
    file_hub_t files_home;
    uint32_t counts_volume,counts_session;
    bool refresh_counts;
    hub_warm_t hub_warm;
    unsigned hub_zoom;
    bool hub_english;
    file_manager_t fm;
    hub_action_t shortcut;
    sync_screen_t sync;
    bool reload_recent,from_settings,weather_from_appear,showing_dashboard;
    shelf_t shelf;
    shelf_cache_t *shelf_cache;
    bool shelf_probed;
    uint32_t shelf_shown;
    dashboard_t dashboard;
    uint8_t nav_style;
    weather_screen_t weather;
    theme_screen_t themes;
    header_cache_t headers;
    dash_books_t deck;
    dash_excerpt_t last;
    uint32_t dash_at,clock_at;
    int64_t weather_minute;
    home_status_t status;
    wall_art_t art;
    book_wallpaper_t cover;
    bool cover_checked,wall_deferred;
    uint32_t wall_frame;
    uint32_t cover_at;
    size_t cover_free;
    unsigned cover_retries;
    settings_t settings;
    char book_title[STORAGE_PATH_MAX];
    reading_state_t *book,*retry;
    bool progress_failed,opening,backward,remember;
    bool closing,primed_recent;
    reopen_t reopen;
    bool replay_turn,admit_turn,replay_frame,reverse_edge;
    uint8_t consecutive_turns;
    uint32_t turn_started;
    uint32_t last_input,settings_attempt,days_attempt,stats_flushed_at;
    bool excerpt_pending;
    uint64_t session_ms;
    uint32_t session_turns;
    unsigned reader_turns;
    uint32_t last_full_count;
    bool partial_frame,background_pending,night_clean_pending;
    view_t last_view;
    reading_days_t days;
    journal_screen_t journal;
    bool days_dirty,days_error,days_failed;
    mogo_page_source_t src;
    bool language_en;
    mogo_page_result_t page;
    mogo_page_map_t map;
    reader_selection_t selection;
    annotation_ui_t annotation;
    struct {
        bool pending,fallback,show_menu;
        size_t lo,hi;
        uint32_t at;
        mogo_rect_t damage,bounds;
    } drag_selection;
    mogo_rect_t du_restore;
    struct { size_t start,end; } retracted[2];
    highlights_t highlights;
    uint32_t export_attempt;
    bool display_failed;
    uint8_t *prior_frame;
    book_dictionary_result_t entry;
    book_dictionary_kind_t dictionary;
    dict_view_t dict_view;
    bool selecting,show_entry,moved,pressed;
    rc_state_t controls;
    unsigned bar_slot,shown_page;
    home_status_t bar_status;
    uint32_t bar_checked;
    reader_pages_t pages;
    reader_engine_t engine;
    unsigned font_gen;
    typography_t typography;
    reader_format_t format_draft;
    uint32_t format_at;
    rc_panel_t format_panel;
    bool format_pending,format_feedback;
    reader_bg_t reader_bg;
    re_toc_view_t toc;
    view_t opened_from;
    point_t start;
    int action;
} home_t;
static unsigned unshown_turns;
static void cancel_contact(home_t *h);
static void listen_close(home_t *h);
static void listen_draw(home_t *h);
static void listen_turned(home_t *h);
static home_t *active;
static home_t *home(void) { return active; }
enum { FORMAT_IDLE_MS=400 };
static void flush_format(home_t *h);
static const reader_format_t *menu_format(const home_t *h) {
    return h->format_pending?&h->format_draft:&h->typography.current;
}
static void discard_shelf_cache(home_t *h) {
    shelf_cache_clear(&h->shelf_cache);
    h->shelf_probed=false;
}
static void wall_load(wall_art_t *art) {
    wall_record_t *r=&art->saved;
    if (storage_record_load(WALL_FILE,WALL_MAGIC,3,r,sizeof *r) && wall_record_valid(r,STORAGE_SD_ROOT)) return;
    memset(r,0,sizeof *r);
    wall_record_v2_t v2={0};
    if (storage_record_load(WALL_FILE,WALL_MAGIC,2,&v2,sizeof v2)) {
        r->prefs=v2.prefs; r->order=v2.order;
        memcpy(r->paths,v2.paths,sizeof v2.paths);
        if (wall_record_valid(r,STORAGE_SD_ROOT)) return;
    }
    memset(r,0,sizeof *r);
    if (!storage_record_load(WALL_FILE,WALL_MAGIC,1,&r->prefs,sizeof r->prefs) ||
        r->prefs.standby>WALL_CROP || r->prefs.shutdown>WALL_CROP ||
        !wall_record_valid(r,STORAGE_SD_ROOT)) r->prefs=(wallpaper_settings_t){.hint=1};
}
wallpaper_settings_t home_wallpaper_settings(void) {
    return active?active->art.saved.prefs:(wallpaper_settings_t){.hint=1};
}
wall_order_t home_wallpaper_order(void) {
    return active?active->art.saved.order:(wall_order_t){0};
}
static bool save_wall(const wall_record_t *r) {
    if (!wall_record_valid(r,STORAGE_SD_ROOT)) return false;
    storage_lock();
    bool ok=storage_available(STORAGE_FLASH) && storage_mkdirs(PRIVATE_ROOT) &&
            storage_record_save(WALL_FILE,WALL_MAGIC,3,r,sizeof *r);
    storage_unlock();
    return ok;
}
static bool change_wall(wall_record_t *r) {
    wall_art_t *a=&active->art;
    if (!memcmp(&a->saved,r,sizeof *r)) return true;
    if (!save_wall(r)) return false;
    if (memcmp(&a->saved.order,&r->order,sizeof r->order)) a->staged=false;
    a->saved=*r; a->dirty=false; a->attempt=0;
    for (int i=0;i<2;i++)
        if (!custom_wall(i?r->prefs.shutdown:r->prefs.standby)) book_wallpaper_clear(a->cache+i);
    if (!bookmark_wall(r->prefs.standby)) {
        mogo_free(a->bookmark.image.gray);
        mogo_free(a->bookmark.image.alpha);
        memset(&a->bookmark,0,sizeof a->bookmark);
    }
    return true;
}
bool home_wallpaper_apply(wallpaper_settings_t prefs) {
    if (!active) return false;
    wall_record_t next=active->art.saved;
    next.prefs=prefs;
    if (!custom_wall(prefs.standby)) next.order=(wall_order_t){0};
    return change_wall(&next);
}
bool home_wallpaper_set_image(book_wallpaper_t *choice,bool off) {
    if (!active || !choice || !*choice->path || !storage_card_io_available() ||
        !book_wallpaper_ready(choice,choice->path)) return false;
    wall_record_t next=active->art.saved;
    memset(next.paths[off],0,sizeof next.paths[off]);
    strcpy(next.paths[off],choice->path);
    if (off) next.prefs.shutdown=next.prefs.shutdown==WALL_OFF_FIT?WALL_OFF_FIT:WALL_OFF_CROP;
    else {
        next.prefs.standby=next.prefs.standby==WALL_ART_FIT?WALL_ART_FIT:WALL_ART_CROP;
        next.order=(wall_order_t){0};
    }
    if (!change_wall(&next)) return false;
    book_wallpaper_t *cache=active->art.cache+off;
    book_wallpaper_clear(cache);
    *cache=*choice;
    memset(choice,0,sizeof *choice);
    return true;
}
bool home_wallpaper_set_bookmark(const char *path,uint32_t session) {
    if (!active || !path || !*path || !storage_card_io_available() ||
        !gallery_path(STORAGE_SD_ROOT,path)) return false;
    uint8_t *g=NULL,*a=NULL;
    unsigned w=0,h=0;
    uint32_t rev=0;
    if (!gallery_read_alpha(path,session,&g,&a,&w,&h,&rev)) return false;
    wall_record_t next=active->art.saved;
    memset(next.bookmark_path,0,sizeof next.bookmark_path);
    snprintf(next.bookmark_path,sizeof next.bookmark_path,"%s",path);
    next.prefs.standby=next.prefs.standby==WALL_BOOKMARK_CROP?WALL_BOOKMARK_CROP:WALL_BOOKMARK_FIT;
    next.order=(wall_order_t){0};
    if (!change_wall(&next)) { mogo_free(g); mogo_free(a); return false; }
    bookmark_art_t *bm=&active->art.bookmark;
    mogo_free(bm->image.gray);
    mogo_free(bm->image.alpha);
    memset(bm,0,sizeof *bm);
    snprintf(bm->path,sizeof bm->path,"%s",path);
    bm->session=session; bm->revision=rev;
    bm->image=(bookmark_image_t){g,a,w,h};
    return true;
}
const char *home_wallpaper_path(bool off) {
    return active?active->art.saved.paths[off?1:0]:"";
}
const char *home_wallpaper_bookmark_path(void) {
    return active?active->art.saved.bookmark_path:"";
}
uint8_t home_wallpaper_ticket_style(bool off) {
    if (!active) return 0;
    uint8_t s=off?active->art.saved.off_ticket_style:active->art.saved.ticket_style;
    return s<TICKET_STYLE_COUNT?s:0;
}
bool home_wallpaper_set_ticket_style(bool off,uint8_t style) {
    if (!active || style>=TICKET_STYLE_COUNT) return false;
    wall_record_t next=active->art.saved;
    if (off) {
        next.off_ticket_style=style;
        if (!ticket_wall(next.prefs.shutdown)) next.prefs.shutdown=WALL_TICKET_TRANS;
    } else {
        next.ticket_style=style;
        if (!ticket_wall(next.prefs.standby)) next.prefs.standby=WALL_TICKET_TRANS;
        next.order=(wall_order_t){0};
    }
    return change_wall(&next);
}
bool home_wallpaper_set_rotation_ex(uint8_t interval,uint8_t shuffle,bool crop) {
    if (!active || interval>5) return false;
    wall_art_t *a=&active->art;
    wall_record_t next=a->saved;
    wall_order_t *o=&next.order;
    o->interval=interval;
    o->shuffle=interval?(shuffle?1:0):0;
    o->position=o->used=0;
    o->seed=interval?(native_ms()|1):0;
    if (!o->interval) {
        if (!custom_wall(next.prefs.standby)) return true;
        if (!change_wall(&next)) return false;
        wall_art_prepare(a,STORAGE_SD_ROOT);
        return true;
    }
    if (!custom_wall(next.prefs.standby))
        next.prefs.standby=crop?WALL_ART_CROP:WALL_ART_FIT;
    /* Stage before saving. Keep the existing picture and preferences if all
     * candidates fail, a handoff starts or the flash replacement fails. */
    wall_art_t *candidate=mogo_calloc(1,sizeof *candidate);
    if (!candidate) return false;
    candidate->saved=next;
    bool rotated=wall_art_rotate(candidate,STORAGE_SD_ROOT) && storage_card_io_available() &&
        book_wallpaper_ready(candidate->cache,candidate->cache->path);
    if (rotated && !*next.paths[0]) {
        memset(next.paths[0],0,sizeof next.paths[0]);
        snprintf(next.paths[0],sizeof next.paths[0],"%s",candidate->cache->path);
    }
    bool ok=rotated && change_wall(&next);
    if (ok) {
        book_wallpaper_clear(a->cache);
        a->cache[0]=candidate->cache[0];
        a->pending=candidate->pending;
        a->staged=true;
    } else wall_art_release(candidate);
    mogo_free(candidate);
    return ok;
}
bool home_wallpaper_set_rotation(uint8_t interval,uint8_t shuffle) {
    if (!active || !custom_wall(active->art.saved.prefs.standby) || interval>5) return false;
    return home_wallpaper_set_rotation_ex(interval,shuffle,!fit_wall(active->art.saved.prefs.standby));
}
bool home_wallpaper_rotate(bool shuffle) {
    if (!active || !custom_wall(active->art.saved.prefs.standby)) return false;
    wall_order_t o=active->art.saved.order;
    return home_wallpaper_set_rotation(shuffle?o.interval:(uint8_t)((o.interval+1)%6),
                                       shuffle?(uint8_t)(o.shuffle^1):o.shuffle);
}
void home_wallpaper_presented(void) {
    if (active) wall_art_presented(&active->art);
}
void home_wallpaper_unlocked(void) {
    if (!active) return;
    wall_art_t *a=&active->art;
    if (a->shown) { a->shown=a->staged=false; a->attempt=0; }
}
void home_wallpaper_idle(void) {
    if (!active || active->opening || active->display_failed || active->position_pending) return;
    wall_art_t *a=&active->art;
    if (a->shown || (!a->dirty && !custom_wall(a->saved.prefs.standby) &&
                      !custom_wall(a->saved.prefs.shutdown) &&
                      !bookmark_wall(a->saved.prefs.standby))) return;
    if (a->attempt && native_elapsed(a->attempt)<30000) return;
    if (!storage_card_io_available()) return;
    a->attempt=native_ms();
    if (a->dirty && save_wall(&a->saved)) a->dirty=false;
    wall_art_prepare(a,STORAGE_SD_ROOT);
}
static bool wants_book_cover(const wallpaper_settings_t *p) {
    return book_wall(p->standby) || book_wall(p->shutdown) ||
           ticket_wall(p->standby) || ticket_wall(p->shutdown);
}
static const char *wallpaper_book(home_t *h,bool ticket) {
    if (h->view==READING && h->book && *h->book->progress.owner.path)
        return h->book->progress.owner.path;
    if (*h->settings.books->path) return h->settings.books->path;
    return ticket && h->shelf.store.count?h->shelf.store.items[0].path:"";
}
static void prepare_cover(home_t *h,const char *path,bool force) {
    if (!*path || !storage_card_io_available() || storage_file_writers(path)) return;
    bool ready=book_wallpaper_ready(&h->cover,path);
    bool same=!strcmp(path,h->cover.path) && h->cover.session==storage_card_session() &&
              h->cover.revision==storage_path_revision(path);
    if (ready && !h->cover.retryable) return;
    if (!same || !h->cover_checked) h->cover_retries=0;
    size_t free_bytes=mogo_available();
    if (!force && same && h->cover_checked) {
        uint32_t age=native_elapsed(h->cover_at);
        if (!ready && age<30000) return;
        if (ready) {
            /* One idle retry for transient I/O, then only on memory recovery.
             * No recurring archive scans for books with no usable picture. */
            bool recovered=free_bytes>h->cover_free && free_bytes-h->cover_free>=128u*1024u;
            if (age<1500 || (h->cover_retries && !recovered)) return;
            ++h->cover_retries;
        }
    }
    h->cover_free=free_bytes;
    h->cover_at=native_ms();
    h->cover_checked=true;
    book_wallpaper_prepare(&h->cover,path,STORAGE_SD_ROOT);
}
static bool wallpaper_busy(home_t *h) {
    if (native_background_busy() || h->pressed) return true;
    if (h->wall_deferred && native_elapsed(h->wall_frame)<1500) return true;
    h->wall_deferred=false;
    return false;
}
static void warm_wallpaper(home_t *h,bool preview) {
    const wallpaper_settings_t *p=&h->art.saved.prefs;
    const char *path=wallpaper_book(h,preview || ticket_wall(p->standby) || ticket_wall(p->shutdown));
    if ((!preview && !wants_book_cover(p)) || !*path) {
        if (h->cover.image.gray) book_wallpaper_clear(&h->cover);
        h->cover_checked=false;
        return;
    }
    if (h->opening || h->position_pending || h->display_failed) return;
    prepare_cover(h,path,preview);
}
bool home_wallpaper_retry_cover(void) {
    home_t *h=active;
    if (!h || !h->cover.retryable || h->opening || h->position_pending ||
        h->display_failed || wallpaper_busy(h)) return false;
    int old=h->cover.source;
    prepare_cover(h,wallpaper_book(h,true),false);
    return h->cover.image.gray && (int)h->cover.source!=old;
}
void home_wallpaper_preview(bool enter) {
    if (!active) return;
    active->cover_checked=false;
    if (enter) { warm_wallpaper(active,true); wall_art_prepare(&active->art,STORAGE_SD_ROOT); }
    else if (!wants_book_cover(&active->art.saved.prefs))
        book_wallpaper_clear(&active->cover);
}

static void downsample_canvas(const mogo_canvas_t *src,mogo_canvas_t *dst,mogo_rect_t area) {
    for (int y=0;y<area.h;y++) {
        int sy0=y*MOGO_HEIGHT/area.h;
        int sy1=(y+1)*MOGO_HEIGHT/area.h;
        if (sy1<=sy0) sy1=sy0+1;
        int sy_mid=(sy0+sy1)/2;
        if (sy_mid>=MOGO_HEIGHT) sy_mid=MOGO_HEIGHT-1;
        for (int x=0;x<area.w;x++) {
            int sx0=x*MOGO_WIDTH/area.w;
            int sx1=(x+1)*MOGO_WIDTH/area.w;
            if (sx1<=sx0) sx1=sx0+1;
            int sx_mid=(sx0+sx1)/2;
            if (sx_mid>=MOGO_WIDTH) sx_mid=MOGO_WIDTH-1;
            unsigned sum=mogo_gray(src,sx0,sy0)+mogo_gray(src,sx_mid,sy0)+
                         mogo_gray(src,sx0,sy_mid)+mogo_gray(src,sx_mid,sy_mid);
            mogo_pixel(dst,area.x+x,area.y+y,(uint8_t)((sum+2u)/4u));
        }
    }
}

static void draw_sample_reading_page(mogo_canvas_t *c,mogo_rect_t r,bool english) {
    mogo_fill(c,r,15);
    /* Crisp faint book-page texture so transparent ticket & cover previews show layering clearly. */
    int pad_x=r.w/12,pad_y=r.h/14;
    if (pad_x<8) pad_x=8;
    if (pad_y<10) pad_y=10;
    int line_h=r.h/28;
    if (line_h<7) line_h=7;
    int bar_h=line_h/3;
    if (bar_h<2) bar_h=2;
    mogo_fill(c,(mogo_rect_t){r.x+pad_x,r.y+pad_y/2,r.w/3,bar_h},11);
    int y=r.y+pad_y+line_h;
    int max_w=r.w-pad_x*2;
    for (int i=0;y+bar_h<r.y+r.h-pad_y && i<22;i++) {
        int indent=(i%5==0)?pad_x:0;
        int w=max_w-indent-((i%5==4)?max_w/3:((i*37)%19)*max_w/120);
        if (w<max_w/4) w=max_w/4;
        mogo_fill(c,(mogo_rect_t){r.x+pad_x+indent,y,w,bar_h},12);
        y+=line_h+(i%5==4?line_h/2:0);
    }
    (void)english;
}

static uint64_t fnv1a_step(uint64_t h,const void *data,size_t n) {
    const uint8_t *p=data;
    while (n--) h=(h^*p++)*UINT64_C(1099511628211);
    return h;
}
static int32_t civil_day_serial(int y,int m,int d) {
    if (m<=2) { y--; m+=12; }
    int era=(y>=0?y:y-399)/400;
    unsigned yoe=(unsigned)(y-era*400);
    unsigned doy=(153u*(unsigned)(m-3)+2u)/5u+(unsigned)d-1u;
    unsigned doe=yoe*365u+yoe/4u-yoe/100u+doy;
    return era*146097+(int32_t)doe-719468;
}
static void read_device_name(char out[64]) {
    struct { char name[64],signature[64]; uint8_t full; } prof={0};
    if (storage_record_load(PRIVATE_ROOT "/profile.bin",0x31504658u,1,&prof,sizeof prof) &&
        !prof.name[63] && prof.name[0]) {
        snprintf(out,64,"%s",prof.name);
        return;
    }
    snprintf(out,64,"mogo");
}
static void strip_title_from_path(const char *path,char *out,size_t cap) {
    const char *base=strrchr(path,'/');
    base=base?base+1:path;
    const char *dot=strrchr(base,'.');
    size_t n=(dot && dot>base)?(size_t)(dot-base):strlen(base);
    if (n>=cap) n=cap-1;
    memcpy(out,base,n);
    out[n]=0;
}

static void build_ticket_data(home_t *h,book_ticket_data_t *d,bool cover_bg) {
    memset(d,0,sizeof *d);
    d->cover_background=cover_bg;
    d->contrast=100;

    const char *path=wallpaper_book(h,true);
    bool live_reader=h->view==READING && h->book && h->book->progress.owner.path[0];

    if (*path) {
        /* Look up metadata in shelf items first for clean title & author. */
        const book_shelf_entry_t *found=NULL;
        for (int i=0;i<h->shelf.store.count;i++) {
            if (!strcmp(h->shelf.store.items[i].path,path)) {
                found=&h->shelf.store.items[i];
                break;
            }
        }
        if (found && found->name[0]) snprintf(d->title,sizeof d->title,"%s",found->name);
        else strip_title_from_path(path,d->title,sizeof d->title);
        if (found && found->author[0]) snprintf(d->author,sizeof d->author,"%s",found->author);

        if (live_reader) {
            d->has_progress=true;
            d->pct=mogo_book_progress(&h->src,h->book->progress.pos);
            if (d->pct>100u) d->pct=100u;
            d->chapter=(unsigned)h->book->progress.pos.chapter+1u;
        } else if (found && found->has_progress) {
            d->has_progress=true;
            d->pct=found->pct>100u?100u:(unsigned)found->pct;
            d->chapter=(unsigned)found->chapter+1u;
        }
        if (!live_reader && h->settings.books[0].path[0] && !strcmp(path,h->settings.books[0].path)) {
            d->chapter=(unsigned)h->settings.books[0].pos.chapter+1u;
            if (!d->has_progress && h->last.value.excerpt[0] &&
                !strcmp(h->last.value.owner.path,path)) {
                d->has_progress=true;
                d->pct=h->last.value.pct>100u?100u:(unsigned)h->last.value.pct;
            }
        }
        if (h->last.value.excerpt[0] && !strcmp(h->last.value.owner.path,path))
            snprintf(d->excerpt,sizeof d->excerpt,"%s",h->last.value.excerpt);

        if (!book_wallpaper_ready(&h->cover,path))
            prepare_cover(h,path,true);
        if (book_wallpaper_ready(&h->cover,path) && h->cover.image.gray) {
            d->cover_gray=h->cover.image.gray;
            d->cover_w=h->cover.image.width;
            d->cover_h=h->cover.image.height;
        }
    }
    if (!d->title[0]) snprintf(d->title,sizeof d->title,"mogo");

    struct tm tm={0};
    int32_t today_serial=0;
    if (system_time_get_local(&tm)) {
        d->has_date=true;
        d->year=tm.tm_year+1900;
        d->month=tm.tm_mon+1;
        d->mday=tm.tm_mday;
        snprintf(d->date_str,sizeof d->date_str,"%04d.%02d.%02d",d->year,d->month,d->mday);
        snprintf(d->date_compact,sizeof d->date_compact,"%04d-%02d%02d",d->year,d->month,d->mday);
        today_serial=civil_day_serial(d->year,d->month,d->mday);
    }

    const reading_journal_model_t *m=&h->journal.store.model;
    uint64_t total_ms=0;
    uint32_t total_turns=0;
    for (unsigned i=0;i<m->day_count;i++) {
        total_ms+=m->days[i].milliseconds;
        total_turns+=m->days[i].turns;
    }
    d->total_hours=(unsigned long long)(total_ms/3600000ULL);
    d->total_min=(unsigned long long)((total_ms/60000ULL)%60ULL);
    d->total_turns=(unsigned)total_turns;

    if (d->has_date) {
        const reading_stats_day_t *td=reading_stats_find_day(m,today_serial);
        d->has_today=true;
        if (td) {
            d->today_min=(unsigned long long)(td->milliseconds/60000u);
            d->today_turns=(unsigned)td->turns;
        }
        d->has_days=true;
        for (unsigned i=0;i<30;i++) {
            const reading_stats_day_t *day=reading_stats_find_day(m,today_serial-(int32_t)(29u-i));
            d->recent_days[i]=day?(day->milliseconds/1000u):0u;
        }
    }
}

static bool collage_cover_loader(const collage_book_entry_t *book,
                                 uint8_t **out_gray,unsigned *out_w,unsigned *out_h,void *ctx) {
    (void)ctx;
    if (!book || !book->path || !storage_card_io_available()) return false;
    const char *ext=strrchr(book->path,'.');
    if (!ext) return false;
    bool epub=!strcasecmp(ext,".epub");
    bool palm=!strcasecmp(ext,".mobi") || !strcasecmp(ext,".azw3");
    if (!epub && !palm) return false;
    book_art_t art={0};
    storage_lock();
    bool got=epub?epub_art(book->path,&art,512u*1024u):palm_art(book->path,&art,512u*1024u);
    storage_unlock();
    if (!got || !art.data) { mogo_free(art.data); return false; }
    cover_image_t im={0};
    bool ok=cover_portrait(art.data,art.size,&im);
    mogo_free(art.data);
    if (!ok || !im.gray) { mogo_free(im.gray); return false; }
    /* Downscale large decoded covers to ~334px height for fast 15-degree sampling & low RAM. */
    if (im.height>340u) {
        unsigned nh=334u;
        unsigned nw=(unsigned)(((uint64_t)nh*im.width+im.height/2u)/im.height);
        if (!nw) nw=1;
        uint8_t *small=mogo_alloc((size_t)nw*nh);
        if (small) {
            for (unsigned y=0;y<nh;y++) {
                unsigned sy=y*im.height/nh;
                for (unsigned x=0;x<nw;x++) small[y*nw+x]=im.gray[sy*im.width+x*im.width/nw];
            }
            mogo_free(im.gray);
            im.gray=small; im.width=nw; im.height=nh;
        }
    }
    *out_gray=im.gray; *out_w=im.width; *out_h=im.height;
    return true;
}

typedef struct {
    uint32_t magic,version,bytes;
    uint64_t key,checksum;
} collage_cache_hdr_t;
#define COLLAGE_CACHE_FILE STORAGE_SD_ROOT "/.mogo-x7p/collage.bin"
#define COLLAGE_CACHE_MAGIC 0x434f4c31u

static bool draw_collage_face(home_t *h,mogo_canvas_t *canvas,mogo_rect_t area,bool english) {
    if (!h->shelf.store.count && storage_card_io_available()) {
        storage_lock();
        shelf_store_scan(&h->shelf.store,BOOK_ROOT,STORAGE_SD_ROOT "/.mogo-x7p/shelf.bin",h->settings.books);
        storage_unlock();
    }
    /* Select top 15 books ordered by recency descending, then title ascending. */
    int picks[COLLAGE_MAX_BOOKS];
    unsigned used=0;
    for (int i=0;i<h->shelf.store.count;i++) {
        const book_shelf_entry_t *cand=&h->shelf.store.items[i];
        unsigned at=0;
        while (at<used) {
            const book_shelf_entry_t *cur=&h->shelf.store.items[picks[at]];
            int cmp=0;
            if (cur->recent!=cand->recent) cmp=cur->recent>cand->recent?-1:1;
            else cmp=strcmp(cur->name,cand->name);
            if (cmp>0) break;
            at++;
        }
        if (at>=COLLAGE_MAX_BOOKS) continue;
        if (used<COLLAGE_MAX_BOOKS) used++;
        for (unsigned j=used-1;j>at;j--) picks[j]=picks[j-1];
        picks[at]=i;
    }
    collage_book_entry_t entries[COLLAGE_MAX_BOOKS];
    char dev[64];
    read_device_name(dev);
    uint64_t key=UINT64_C(14695981039346656037);
    key=fnv1a_step(key,dev,strlen(dev)+1);
    uint32_t total=(uint32_t)h->shelf.store.count;
    uint8_t lang=english?1:0;
    key=fnv1a_step(key,&total,sizeof total);
    key=fnv1a_step(key,&lang,1);
    for (unsigned i=0;i<used;i++) {
        const book_shelf_entry_t *it=&h->shelf.store.items[picks[i]];
        entries[i]=(collage_book_entry_t){it->path,it->name,it->author,it->recent,it->size};
        key=fnv1a_step(key,it->path,strlen(it->path)+1);
        key=fnv1a_step(key,&it->size,sizeof it->size);
    }

    bool full=area.x==0 && area.y==0 && area.w==MOGO_WIDTH && area.h==MOGO_HEIGHT;
    uint8_t *buf=full?canvas->bits:mogo_alloc(MOGO_PIXELS/2);
    if (!buf) return false;
    mogo_canvas_t scratch;
    mogo_canvas_t *target=full?canvas:&scratch;
    if (!full) {
        if (!mogo_canvas_init(&scratch,buf,MOGO_PIXELS/2)) { mogo_free(buf); return false; }
    }

    bool hit=false;
    if (storage_card_io_available()) {
        storage_lock();
        FILE *f=fopen(COLLAGE_CACHE_FILE,"rb");
        if (f) {
            collage_cache_hdr_t hdr={0};
            if (fread(&hdr,1,sizeof hdr,f)==sizeof hdr &&
                hdr.magic==COLLAGE_CACHE_MAGIC && hdr.version==1 &&
                hdr.bytes==MOGO_PIXELS/2 && hdr.key==key &&
                fread(buf,1,MOGO_PIXELS/2,f)==MOGO_PIXELS/2 &&
                fnv1a_step(UINT64_C(14695981039346656037),buf,MOGO_PIXELS/2)==hdr.checksum)
                hit=true;
            fclose(f);
        }
        storage_unlock();
    }
    if (!hit) {
        unsigned saved_rot=target->rotation;
        target->rotation=0;
        bool ok=book_lock_collage_render(target,entries,used,total,dev,english,collage_cover_loader,NULL);
        target->rotation=saved_rot;
        if (!ok) { if (!full) mogo_free(buf); return false; }
        if (storage_card_io_available()) {
            collage_cache_hdr_t hdr={
                .magic=COLLAGE_CACHE_MAGIC,.version=1,.bytes=MOGO_PIXELS/2,.key=key,
                .checksum=fnv1a_step(UINT64_C(14695981039346656037),buf,MOGO_PIXELS/2)
            };
            storage_lock();
            if (storage_mkdirs(STORAGE_SD_ROOT "/.mogo-x7p")) {
                FILE *f=fopen(COLLAGE_CACHE_FILE ".tmp","wb");
                if (f) {
                    bool wrote=fwrite(&hdr,1,sizeof hdr,f)==sizeof hdr &&
                               fwrite(buf,1,MOGO_PIXELS/2,f)==MOGO_PIXELS/2;
                    if (fclose(f)) wrote=false;
                    if (wrote) { remove(COLLAGE_CACHE_FILE); rename(COLLAGE_CACHE_FILE ".tmp",COLLAGE_CACHE_FILE); }
                    else remove(COLLAGE_CACHE_FILE ".tmp");
                }
            }
            storage_unlock();
        }
    }
    if (full) canvas->dirty=(mogo_rect_t){0,0,MOGO_WIDTH,MOGO_HEIGHT};
    else {
        downsample_canvas(target,canvas,area);
        mogo_free(buf);
    }
    return true;
}

bool home_wallpaper_draw_face(mogo_canvas_t *canvas,mogo_rect_t area,uint8_t mode,
                              bool off,bool preview,uint8_t ticket_style,bool english) {
    home_t *h=active;
    if (!h || !canvas) return false;
    if (custom_wall(mode)) {
        if (preview && storage_card_io_available()) {
            unsigned i=mode>=WALL_OFF_FIT;
            book_wallpaper_t *cache=&h->art.cache[i];
            const char *path=!i && h->art.staged?cache->path:h->art.saved.paths[i];
            if (*path && !book_wallpaper_ready(cache,path))
                gallery_read(cache,path,storage_card_session());
        }
        return wall_art_draw(&h->art,canvas,area,mode);
    }
    if (bookmark_wall(mode)) {
        if (!*h->art.saved.bookmark_path) return false;
        if (preview) draw_sample_reading_page(canvas,area,english);
        return wall_art_draw(&h->art,canvas,area,mode);
    }
    if (collage_wall(mode)) return draw_collage_face(h,canvas,area,english);
    if (ticket_wall(mode)) {
        if (h->opening) return false;
        book_ticket_data_t data;
        build_ticket_data(h,&data,mode==WALL_TICKET_COVER);
        bool full=area.x==0 && area.y==0 && area.w==MOGO_WIDTH && area.h==MOGO_HEIGHT;
        uint8_t *buf=full?NULL:mogo_alloc(MOGO_PIXELS/2);
        if (!full && !buf) return false;
        mogo_canvas_t scratch;
        mogo_canvas_t *target=full?canvas:&scratch;
        if (!full && !mogo_canvas_init(&scratch,buf,MOGO_PIXELS/2)) { mogo_free(buf); return false; }
        unsigned saved_rot=target->rotation;
        target->rotation=0;
        if (mode==WALL_TICKET_COVER)
            book_ticket_cover_bg_draw(target,data.cover_gray,data.cover_w,data.cover_h);
        else if (off)
            mogo_fill(target,(mogo_rect_t){0,0,MOGO_WIDTH,MOGO_HEIGHT},15);
        else if (preview)
            draw_sample_reading_page(target,(mogo_rect_t){0,0,MOGO_WIDTH,MOGO_HEIGHT},english);
        book_ticket_style_draw(target,ticket_style,&data,english);
        target->rotation=saved_rot;
        if (!full) {
            downsample_canvas(target,canvas,area);
            mogo_free(buf);
        } else canvas->dirty=(mogo_rect_t){0,0,MOGO_WIDTH,MOGO_HEIGHT};
        return true;
    }
    if (h->opening || !book_wall(mode)) return false;
    const char *path=wallpaper_book(h,false);
    return book_wallpaper_ready(&h->cover,path) &&
        book_wallpaper_draw(&h->cover.image,canvas,area,mode==WALL_CROP) &&
        book_wallpaper_ready(&h->cover,path);
}

bool home_wallpaper_draw(mogo_canvas_t *canvas,mogo_rect_t area,uint8_t mode) {
    bool off=mode==WALL_OFF_FIT || mode==WALL_OFF_CROP;
    bool preview=area.w!=MOGO_WIDTH || area.h!=MOGO_HEIGHT;
    return home_wallpaper_draw_face(canvas,area,mode,off,preview,
                                    home_wallpaper_ticket_style(off),
                                    active?active->language_en:false);
}
static bool valid_style(shelf_settings_t prefs) {
    return (prefs.style==SH_RAIL || prefs.style==SH_ACRYLIC || prefs.style==SH_LIST ||
            prefs.style==SH_NOTEPAD) && !(prefs.progress&~3) && !(prefs.titles&~3) && !prefs.reserved;
}
shelf_settings_t home_shelf_settings(void) {
    return active?active->shelf.prefs:(shelf_settings_t){.style=SH_ACRYLIC,.progress=3};
}
bool home_shelf_apply(shelf_settings_t prefs) {
    if (!active || !valid_style(prefs)) return false;
    storage_lock();
    bool ok=storage_available(STORAGE_FLASH) && storage_mkdirs(PRIVATE_ROOT) &&
            storage_record_save(SHELF_FILE,SHELF_MAGIC,1,&prefs,sizeof prefs);
    storage_unlock();
    if (ok) {
        shelf_t *s=&active->shelf;
        int first=s->page*shelf_rows(s);
        s->prefs=prefs;
        s->page=first/shelf_rows(s);
        active->scan=true;
    }
    return ok;
}

static void text(home_t *h,int x,int y,int right,const char *s,unsigned size,bool inverse) {
    int px=size?28:24;
    ui_line_px(&h->c,x,y+px*2/3,right-x,54,ui_px(px-2),s,ALIGN_LEFT,
               inverse?15:0,inverse?0:15,UI_VALUE);
}
static void fill(home_t *h,int x,int y,int w,int height,int color) {
    mogo_fill(&h->c,(mogo_rect_t){x,y,w,height},color);
}
static const char *basename_of(const char *path) {
    const char *p=strrchr(path,'/');
    return p?p+1:path;
}
static void save(home_t *h) {
    if (!h->unsaved || h->position_pending || unshown_turns) return;
    h->settings_attempt=native_ms();
    storage_lock();
    if (storage_available(STORAGE_FLASH) && storage_mkdirs(PRIVATE_ROOT) &&
        storage_record_save(RECENT_FILE,PROGRESS_MAGIC,3,&h->settings,sizeof h->settings))
        h->unsaved=false;
    storage_unlock();
}
static int32_t today(void) {
    return system_time_local_day(system_time_get_utc());
}
/* One background journal publish at a time. journal_prepare() encodes the
 * month and index into private byte buffers on the UI thread, so the worker
 * never reads live model arrays and reading can continue while TF I/O runs.
 * Join before changing month/session, opening a book or releasing storage. */
static struct {
    journal_prepared_t *copy;
    uint32_t gen;
    bool ok;
    atomic_bool complete;
#ifdef MOGO_BOOK_TRACE
    unsigned id;
    uint32_t elapsed;
#endif
#ifdef MOGO_HOST
    pthread_t thread;
#else
    bool initialized;
    struct rt_semaphore run;
#endif
} journal_job;

static void write_closed_journal(void) {
#ifdef MOGO_BOOK_TRACE
    uint32_t start=native_ms();
#endif
    storage_lock();
    journal_job.ok=journal_commit_prepared(journal_job.copy);
    storage_unlock();
#ifdef MOGO_BOOK_TRACE
    journal_job.elapsed=native_elapsed(start);
#endif
    atomic_store_explicit(&journal_job.complete,true,memory_order_release);
}

#ifdef MOGO_HOST
static void *journal_task(void *arg) {
    (void)arg;
    write_closed_journal();
    return NULL;
}
#else
static void journal_task(void *arg) {
    (void)arg;
    for (;;) {
        if (rt_sem_take(&journal_job.run,RT_WAITING_FOREVER)==RT_EOK) write_closed_journal();
    }
}
static bool journal_worker_init(void) {
    if (journal_job.initialized) return true;
    if (rt_sem_init(&journal_job.run,"jr_run",0,RT_IPC_FLAG_FIFO)!=RT_EOK) return false;
    rt_thread_t task=epd_thread_create_psram("jr_save",journal_task,NULL,12*1024,23,5);
    if (!task || rt_thread_startup(task)!=RT_EOK) {
        if (task) rt_thread_delete(task);
        rt_sem_detach(&journal_job.run);
        return false;
    }
    return journal_job.initialized=true;
}
#endif

static bool start_journal(home_t *h) {
    journal_store_t *s=&h->journal.store;
    if (journal_job.copy || !s->dirty || !s->active_dirty || !s->loaded || s->tail.month ||
        s->write_failed || s->error || !h->available || mogo_available()<3u*1024*1024)
        return false;
#ifndef MOGO_HOST
    if (storage_release_requested() || board_power_pending() || !journal_worker_init()) return false;
#endif
    journal_prepared_t *copy=mogo_alloc(sizeof *copy);
    if (!copy) return false;
    if (!journal_prepare(s,copy)) {
        mogo_free(copy);
        return false;
    }
    journal_job.copy=copy;
    journal_job.gen=s->generation;
    atomic_store(&journal_job.complete,false);
#ifdef MOGO_BOOK_TRACE
    journal_job.id=book_close_id();
#endif
#ifdef MOGO_HOST
    bool started=!pthread_create(&journal_job.thread,NULL,journal_task,NULL);
#else
    bool started=rt_sem_release(&journal_job.run)==RT_EOK;
#endif
    if (!started) {
        journal_job.copy=NULL;
        journal_prepared_clear(copy);
        mogo_free(copy);
    }
    return started;
}
static void collect_journal(home_t *h,bool wait) {
    journal_prepared_t *copy=journal_job.copy;
    if (!copy || (!wait && !atomic_load_explicit(&journal_job.complete,memory_order_acquire))) return;
#ifdef MOGO_BOOK_TRACE
    uint32_t start=native_ms();
#endif
#ifdef MOGO_HOST
    if (pthread_join(journal_job.thread,NULL)) abort();
#else
    while (!atomic_load_explicit(&journal_job.complete,memory_order_acquire)) rt_thread_mdelay(1);
#endif
    journal_store_t *s=&h->journal.store;
    if (s->session==copy->session && s->loaded) {
        if (journal_job.ok) {
            memcpy(s->refs,copy->refs,sizeof s->refs);
            s->count=copy->count;
            s->index_crc=copy->index_crc;
            s->published=true;
            if (s->generation==journal_job.gen) s->dirty=s->active_dirty=false;
        }
        s->write_failed=!journal_job.ok;
        h->journal.attempted=native_ms();
    }
#ifdef MOGO_BOOK_TRACE
    book_journal_done(journal_job.id,journal_job.elapsed,native_elapsed(start),journal_job.ok);
#endif
    journal_job.copy=NULL;
    journal_prepared_clear(copy);
    mogo_free(copy);
}

static void sync_journal(home_t *h) {
    journal_screen_t *j=&h->journal;
    int32_t day=today();
    uint32_t prior=j->store.model.active.month;
    j->attempted=native_ms();
    if (journal_sync(&j->store,STORAGE_SD_ROOT,h->session,day) && prior!=j->store.model.active.month)
        journal_enter(j,h->dashboard.prefs.chart);
}
static void record_journal(home_t *h,mogo_position_t pos,uint32_t ms,unsigned turns) {
    if (!h->book || !h->available || h->book->session!=h->session) return;
    journal_screen_t *j=&h->journal;
    int32_t day=today();
    reading_days_add(&h->days,day,ms,turns);
    h->days_dirty=true;
    if (day==INT32_MIN) return;
    if (day!=j->store.today.serial && (!j->store.error || native_elapsed(j->attempted)>=15000)) {
        collect_journal(h,true);
        storage_lock();
        sync_journal(h);
        storage_unlock();
    }
    if (day!=j->store.today.serial) return;
    const reading_owner_t *owner=&h->book->progress.owner;
    journal_record(&j->store,owner,h->book_title,mogo_toc_selected(&h->src,pos),ms,turns,
                   mogo_book_progress(&h->src,pos));
}
static void save_journal(home_t *h) {
    if (!h->journal.store.dirty) return;
    h->journal.attempted=native_ms();
    journal_flush(&h->journal.store);
}
static void flush_days(home_t *h) {
    if (!h->days_dirty || h->days_error) return;
    h->days_attempt=native_ms();
    h->days_failed=!storage_record_save(DAYS_FILE,DAYS_MAGIC,1,&h->days,sizeof h->days);
    h->days_dirty=h->days_failed;
}
static void save_statistics(home_t *h) {
    book_start(DAYS);
    flush_days(h);
    book_stop(DAYS);
    book_start(JOURNAL);
    save_journal(h);
    book_stop(JOURNAL);
}
/* Position and bookmarks were saved before drawing. Daily counters still
 * commit here. The independent TF journal may finish after the UI returns. */
static void finish_close(home_t *h) {
    if (!h->closing) return;
    h->closing=false;
    /* The journal may change the card revision after the closing frame.
     * Only refresh a previously visited hub, after the writer has finished. */
    h->refresh_counts=h->counts_volume && h->counts_session==h->session;
    storage_lock();
    book_start(DAYS);
    flush_days(h);
    book_stop(DAYS);
    storage_unlock();
    book_start(JOURNAL);
    if (!start_journal(h)) {
        storage_lock();
        save_journal(h);
        storage_unlock();
    }
    book_stop(JOURNAL);
}
static void checkpoint(home_t *h) {
    if (!h->book || (h->position_pending && h->opening)) return;
    collect_journal(h,true);
    book_start(CHECKPOINT);
    book_start(WAIT);
    storage_lock();
    book_stop(WAIT);
    book_saved(h->book->dirty,0,0);
    book_start(FLUSH);
    bool ok=reading_flush(h->book,native_ms());
    book_stop(FLUSH);
    book_start(SNIPPET);
    if (ok && !h->position_pending) dash_excerpt_flush(&h->last,h->book,STORAGE_SD_ROOT);
    book_stop(SNIPPET);
    if (!h->closing) {
        save_statistics(h);
        h->stats_flushed_at=native_ms();
        if (!h->days_failed) h->days_attempt=h->stats_flushed_at;
    }
    book_saved(0,!ok,h->book->marks_pending);
    storage_unlock();
    book_stop(CHECKPOINT);
    h->excerpt_pending=false;
    bool failed=!ok;
    if (h->progress_failed!=failed) h->dirty=true;
    h->progress_failed=failed;
}
/* Perform at most one persistence step per idle loop pass so user input is
 * never stalled behind four back-to-back flash/TF replacement writes. */
static void checkpoint_idle(home_t *h,uint32_t now) {
    if (!h->book || (h->position_pending && h->opening)) return;
    bool progress_due=!h->book->progress_error &&
        (h->progress_failed ? now-h->book->attempt>=15000 :
         (h->book->pending_turns>=8 || h->book->elapsed_dirty>=30000 ||
          (h->book->marks_pending && now-h->book->marks_attempt>=15000)));
    if (progress_due) {
        storage_lock();
        bool ok=reading_flush(h->book,now);
        storage_unlock();
        bool failed=!ok;
        if (h->progress_failed!=failed) h->dirty=true;
        h->progress_failed=failed;
        if (ok) h->excerpt_pending=true;
        return;
    }
    if (h->excerpt_pending) {
        h->excerpt_pending=false;
        if (!h->position_pending && !h->progress_failed) {
            storage_lock();
            dash_excerpt_flush(&h->last,h->book,STORAGE_SD_ROOT);
            storage_unlock();
            return;
        }
    }
    // Reading makes days dirty on every tick. Use the last NOR attempt
    // independently of the TF journal so a days write cannot starve it.
    // Keep accounting in RAM during TTS. Explicit checkpoints still flush.
    if (h->days_dirty && !h->days_error && !h->days_failed &&
        now-h->days_attempt>=120000u && !tts_busy()) {
        storage_lock();
        flush_days(h);
        storage_unlock();
        return;
    }
    if (now-h->stats_flushed_at<120000u) return;
    journal_store_t *js=&h->journal.store;
    if (js->dirty && !journal_job.copy &&
        (!js->write_failed || native_elapsed(h->journal.attempted)>=15000u)) {
        h->stats_flushed_at=now;
        if (!start_journal(h) && js->tail.month) {
            storage_lock();
            save_journal(h);
            storage_unlock();
        }
    } else if (!js->dirty) {
        h->stats_flushed_at=now;
    }
}
static void discard_reopen(home_t *h) {
    reopen_t *r=&h->reopen;
    epub_release(r->index);
    reader_engine_discard_art(&r->art);
    re_img_cache_reset(&r->images);
    mogo_free(r->text);
    *r=(reopen_t){0};
}
static void remember_index(home_t *h,reading_state_t *s,book_epub_t *index) {
    reopen_t *r=&h->reopen;
    r->index=index;
    r->session=s->session;
    r->owner=s->progress.owner;
    r->modified=s->modified;
    r->revision=storage_path_revision(r->owner.path);
}
static bool can_reopen(const reopen_t *r,const reading_state_t *s) {
    return r->index && s && r->session==s->session && r->modified==s->modified &&
        r->owner.bytes==s->progress.owner.bytes && r->owner.sample==s->progress.owner.sample &&
        !strcmp(r->owner.path,s->progress.owner.path) &&
        r->revision==storage_path_revision(r->owner.path) && !storage_file_writers(r->owner.path);
}
// A failed internal checkpoint stays in memory after leaving the book. Drop
// all card data before queueing so no retry can write to a different card.
static void close_book(home_t *h) {
    listen_close(h);
    unshown_turns=0;
    flush_format(h);
    font_prefetch_cancel();
    if (h->controls.panel==RC_FONTS) fonts_close_list();
    if (h->controls.panel==RC_PAPER) reader_bg_sheet_close(&h->reader_bg);
    h->controls.grid_pick=0;
    reader_pages_clear(&h->pages);
    h->controls.timer=(rc_timer_t){0};
    typography_close(&h->typography);
    discard_shelf_cache(h);
    checkpoint(h);
    book_start(RELEASE);
    an_reset(&h->annotation,&h->selection);
    hl_close(&h->highlights);
    mogo_free(h->prior_frame); h->prior_frame=NULL;
    reading_state_t *s=h->book;
    discard_reopen(h);
    /* Reclaim page copies, boundaries and chapter arenas before deciding
     * whether the much smaller detached index fits. Never retain an open ZIP. */
    bool candidate=h->closing && s && h->src.epub;
    if (candidate && h->engine.valid && !strcmp(h->engine.book_path,s->progress.owner.path)) {
        h->reopen.images=h->engine.images;
        h->engine.images=(re_img_cache_t){0};
    }
    reader_engine_reset(&h->engine);
    if (candidate && mogo_available()<3u*1024*1024)
        re_img_cache_reset(&h->reopen.images);
    if (candidate && mogo_available()>=3u*1024*1024 &&
        storage_session_valid(STORAGE_SD,s->session) && !storage_file_writers(s->progress.owner.path)) {
        remember_index(h,s,h->src.epub);
        h->src.epub=NULL;
    } else discard_reopen(h);
    // Before the opening frame, dirty can only be an already confirmed
    // position adopted from the retry list. Preserve it through card loss.
    if (s && s->dirty && !s->progress_error) {
        reading_cancel_edit(s);
        mogo_free(s->marks);
        s->marks=NULL;
        s->marks_pending=false;
        s->retry_next=h->retry;
        h->retry=s;
    } else reading_state_release(s);
    h->book=NULL;
    h->progress_failed=false;
    dict_view_reset(&h->dict_view);
    h->show_entry=false;
    mogo_source_close(&h->src);
    book_stop(RELEASE);
}
static void retry_checkpoint(home_t *h,bool force) {
    reading_state_t **link=&h->retry;
    while (*link) {
        reading_state_t *s=*link;
        if (!force && native_elapsed(s->attempt)<15000) { link=&s->retry_next; continue; }
        storage_lock();
        bool ok=reading_flush(s,native_ms());
        storage_unlock();
        if (ok) {
            *link=s->retry_next;
            reading_state_release(s);
            h->dirty=true;
        } else link=&s->retry_next;
        if (!force) return;
    }
}
static reading_state_t **pending_book(home_t *h,const reading_state_t *book) {
    reading_state_t **link=&h->retry;
    while (*link && (strcmp((*link)->progress_file,book->progress_file) ||
           memcmp(&(*link)->progress.owner,&book->progress.owner,sizeof(reading_owner_t)))) link=&(*link)->retry_next;
    return link;
}
static int shelf_ptr_cmp(const void *a,const void *b) {
    const book_shelf_entry_t *x=*(book_shelf_entry_t *const *)a,*y=*(book_shelf_entry_t *const *)b;
    return strcmp(x->path,y->path);
}
static int shelf_key_cmp(const void *key,const void *elem) {
    const book_shelf_entry_t *y=*(book_shelf_entry_t *const *)elem;
    return strcmp((const char *)key,y->path);
}
static int journal_pct_for(const home_t *h,const char *path,uint32_t size) {
    const reading_journal_model_t *m=&h->journal.store.model;
    for (unsigned i=0;i<m->book_count;i++) {
        const reading_stats_book_t *b=&m->books[i];
        if (b->last_pct<=100u && (!size || !b->file_size || b->file_size==size) &&
            !strcmp(b->path,path)) return (int)b->last_pct;
    }
    return -1;
}
typedef struct {
    const home_t *h;
    book_shelf_entry_t **sorted;
    int count;
} shelf_progress_ctx_t;
static void apply_progress_record(const reading_progress_t *p,void *opaque) {
    shelf_progress_ctx_t *ctx=opaque;
    book_shelf_entry_t **found=bsearch(p->owner.path,ctx->sorted,(size_t)ctx->count,
                                       sizeof *ctx->sorted,shelf_key_cmp);
    if (!found) return;
    book_shelf_entry_t *item=*found;
    if (p->owner.bytes && item->size!=p->owner.bytes) return;
    if (reading_progress_has_pct(p)) {
        item->has_progress=true;
        item->pct=reading_progress_pct(p);
        return;
    }
    const char *ext=strrchr(item->path,'.');
    if (ext && !strcasecmp(ext,".txt") && item->size && p->pos.offset<=item->size) {
        item->has_progress=true;
        item->pct=(uint8_t)((uint64_t)p->pos.offset*100u/item->size);
        return;
    }
    int jpct=journal_pct_for(ctx->h,item->path,item->size);
    if (jpct>=0) {
        item->has_progress=true;
        item->pct=(uint8_t)jpct;
        return;
    }
    if (p->pos.chapter || p->pos.offset || p->turns || p->read_ms) {
        item->has_progress=true;
        item->pct=(p->pos.chapter || p->pos.offset)?1:0;
    }
}
/* Populate reading progress for all shelf books (all formats and beyond top-4 recent). */
static void apply_shelf_progress(home_t *h) {
    shelf_store_t *s=&h->shelf.store;
    if (!s->items || s->count<=0) return;
    book_shelf_entry_t **sorted=mogo_alloc((size_t)s->count*sizeof *sorted);
    if (!sorted) return;
    for (int i=0;i<s->count;i++) sorted[i]=s->items+i;
    qsort(sorted,(size_t)s->count,sizeof *sorted,shelf_ptr_cmp);
    shelf_progress_ctx_t ctx={h,sorted,s->count};
    reading_progress_scan(PRIVATE_ROOT,apply_progress_record,&ctx);
    for (int i=0;i<RECENT;i++) {
        const char *path=h->settings.books[i].path;
        if (!*path) continue;
        book_shelf_entry_t **found=bsearch(path,sorted,(size_t)s->count,sizeof *sorted,shelf_key_cmp);
        if (!found || (*found)->has_progress) continue;
        book_shelf_entry_t *item=*found;
        int jpct=journal_pct_for(h,item->path,item->size);
        if (jpct>=0) {
            item->has_progress=true;
            item->pct=(uint8_t)jpct;
        } else if (!i && h->last.value.end &&
                   h->last.value.pos.chapter==h->settings.books[0].pos.chapter &&
                   h->last.value.pos.offset==h->settings.books[0].pos.offset) {
            item->has_progress=true;
            item->pct=h->last.value.pct;
        }
    }
    mogo_free(sorted);
}

static bool library(const home_t *h) { return h->view==SHELF && !h->files; }
static void scan(home_t *h) {
    collect_journal(h,true);
    tab_mark(TT_FETCH);
    turn_mark(TT_RESCAN);
    h->scan=false; h->count=0;
    storage_lock();
    tab_mark(TT_LOCK);
    h->session=storage_card_session();
    h->revision=storage_revision();
    h->available=storage_card_io_available();
    if (h->available) {
        sync_journal(h);
        if (h->view==DASHBOARD && h->dashboard.panel==DASH_STATS && h->journal.ui.book_detail_open) {
            journal_store_t *s=&h->journal.store;
            if (!journal_detail(s,s->detail.book.book)) h->journal.ui.book_detail_open=false;
        }
    }
    shelf_cancel(&h->shelf);
    if (h->deck.primed && (!dash_books_current(&h->deck) ||
        (h->view!=DASHBOARD && mogo_available()<3u*1024*1024))) dash_books_release(&h->deck);
    h->dash_at=native_ms();
    tab_mark(TT_READY);
    if (library(h)) {
        if (!shelf_cache_restore_store(&h->shelf,&h->shelf_cache,h->settings.books)) {
            shelf_store_scan(&h->shelf.store,BOOK_ROOT,STORAGE_SD_ROOT "/.mogo-x7p/shelf.bin",h->settings.books);
            apply_shelf_progress(h);
        }
        tab_mark(TT_DATA);
        storage_unlock();
        shelf_filter(&h->shelf);
        shelf_cache_restore(&h->shelf,&h->shelf_cache);
        h->shelf_probed=false;
        tab_mark(TT_FETCHED);
        h->dirty=true;
        return;
    }
    shelf_store_release(&h->shelf.store);
    if (h->view==SHELF && h->files && h->hub) {
        fm_release(&h->fm);
        storage_info_t info={0};
        if (h->available) storage_info(STORAGE_SD,&info);
        tab_mark(TT_DATA);
        h->refresh_counts=false;
        file_hub_t *hub=&h->files_home;
        hub->total=info.total;
        hub->used=info.used;
        hub->mounted=h->available;
        uint32_t vol=h->available?storage_volume_revision(STORAGE_SD):0;
        if (!h->available) {
            memset(hub->counts,0,sizeof hub->counts);
            h->counts_volume=0;
        } else if (!vol || h->counts_session!=h->session || h->counts_volume!=vol) {
            bool complete=file_hub_scan_counts(STORAGE_SD_ROOT,hub->counts);
            h->counts_session=h->session;
            h->counts_volume=complete && vol==storage_volume_revision(STORAGE_SD)?vol:0;
        }
        storage_unlock();
        tab_mark(TT_FETCHED);
        h->dirty=true;
        return;
    }
    if (h->view==SHELF && h->files && !h->hub) {
        fm_scan(&h->fm,h->available,h->language_en);
        strcpy(h->folder,h->fm.dir);
        h->count=h->fm.count;
        storage_unlock();
        tab_mark(TT_FETCHED);
        h->dirty=true;
        return;
    }
    storage_unlock();
    tab_mark(TT_FETCHED);
    h->dirty=true;
}

#define TR(zh,en) (h->language_en ? (en) : (zh))
static bool save_dashboard(const dashboard_record_t *record) {
    storage_lock();
    bool ok=storage_available(STORAGE_FLASH) && storage_mkdirs(PRIVATE_ROOT) &&
            storage_record_save(DASH_FILE,DASH_MAGIC,1,record,sizeof *record);
    storage_unlock();
    return ok;
}
static void draw_status(home_t *h) {
    { uint32_t t0=tab_sub_start(); h->status=native_status_sample(); tab_sub_stop(STATUS,t0); }
    h->clock_at=native_ms();
    home_status_draw(&h->c,h->status);
}
static const char *theme_pack_title(const theme_layer_t *l) {
    for (unsigned i=0;i<l->catalog.pack_count;i++) {
        if (!strcmp(l->choice.code,l->catalog.packs[i].code)) {
            return l->catalog.packs[i].name[0]?l->catalog.packs[i].name:l->catalog.packs[i].code;
        }
    }
    if (l->catalog.pack_count) {
        return l->catalog.packs[0].name[0]?l->catalog.packs[0].name:l->catalog.packs[0].code;
    }
    return "";
}
static void draw_header(home_t *h,mogo_canvas_t *canvas,unsigned tab,int bottom,int spine_x) {
    const theme_layer_t *layer=&h->themes.service.header;
    (void)theme_header_cached(&h->headers,tab,layer->generation,canvas,layer->pixels,bottom,spine_x);
}
static void dashboard(home_t *h) {
    if (h->dashboard.panel==DASH_THEME) {
        theme_draw((painter_t){&h->c,glyph},&h->themes,h->language_en);
        draw_status(h);
        return;
    }
    { uint32_t t0=tab_sub_start(); h->status=native_status_sample(); tab_sub_stop(STATUS,t0); }
    h->clock_at=native_ms();
    if (h->dashboard.panel==DASH_APPEAR) {
        char weather_sum[160],theme_sum[160],nav_sum[160];
        const weather_record_t *wr=&h->weather.service.view.record;
        if (wr->has_city && wr->city.name[0]) {
            if (wr->auto_refresh) snprintf(weather_sum,sizeof weather_sum,"%s · %s",wr->city.name,TR("每6小时","Every 6h"));
            else snprintf(weather_sum,sizeof weather_sum,"%s",wr->city.name);
        } else snprintf(weather_sum,sizeof weather_sum,"%s",TR("未设置","Not set"));
        const theme_layer_t *hl=&h->themes.service.header;
        if (hl->choice.mode==THEME_BG_MODE_OFF) snprintf(theme_sum,sizeof theme_sum,"%s",TR("已关闭","Off"));
        else {
            const char *pname=theme_pack_title(hl);
            if (hl->pixels && pname[0] && hl->name[0]) snprintf(theme_sum,sizeof theme_sum,"%s · %s",pname,hl->name);
            else if (hl->name[0]) snprintf(theme_sum,sizeof theme_sum,"%s",hl->name);
            else if (hl->pixels && pname[0]) snprintf(theme_sum,sizeof theme_sum,"%s",pname);
            else snprintf(theme_sum,sizeof theme_sum,"%s",TR("未下载","Not downloaded"));
        }
        const theme_layer_t *ml=&h->themes.service.menu;
        if (ml->choice.mode!=THEME_BG_MODE_OFF && ml->pixels) {
            const char *pname=theme_pack_title(ml);
            if (pname[0] && ml->name[0]) snprintf(nav_sum,sizeof nav_sum,"%s · %s",pname,ml->name);
            else if (ml->name[0]) snprintf(nav_sum,sizeof nav_sum,"%s",ml->name);
            else snprintf(nav_sum,sizeof nav_sum,"%s",pname[0]?pname:TR("自定义","Custom"));
        } else snprintf(nav_sum,sizeof nav_sum,"%s",nav_bg_name(nav_background_of(h->nav_style),h->language_en));
        dash_appear_view_t av={
            .status=h->status,
            .nav_theme=nav_theme_of(h->nav_style),
            .weather_summary=weather_sum,
            .theme_summary=theme_sum,
            .nav_bg_summary=nav_sum,
            .english=h->language_en,
        };
        dashboard_appear_draw((painter_t){&h->c,glyph},&h->dashboard,&av);
        return;
    }
    int64_t utc=weather_now(&h->weather.service,h->clock_at);
    h->weather_minute=utc/60;
    {
        uint32_t t0=tab_sub_start();
        if (h->dashboard.panel==DASH_WEATHER_PANEL ||
            app_home_grid_find_widget(&h->dashboard.grid,APP_HOME_WIDGET_WEATHER)>=0)
            weather_prepare_art(&h->weather.service,utc);
        else weather_release_art(&h->weather.service.view);
        tab_sub_stop(PRIME,t0);
    }
    if (h->dashboard.panel==DASH_WEATHER_PANEL) {
        weather_screen_draw((painter_t){&h->c,glyph},&h->weather,h->status,utc,h->language_en,WEATHER_KEYS_TOP);
        return;
    }
    if (h->dashboard.panel==DASH_STATS) {
        dash_view_t time={.status=h->status};
        dashboard_draw((painter_t){&h->c,glyph},&h->dashboard,&time);
        journal_draw(&h->c,&h->journal,h->available,h->language_en);
        return;
    }
    journal_store_t *store=&h->journal.store;
    dash_books_t *deck=&h->deck;
    if (h->available) {
        uint32_t t0=tab_sub_start();
        dash_books_prime(deck,&h->dashboard,h->settings.books,&h->last,STORAGE_SD_ROOT);
        tab_sub_stop(PRIME,t0);
    }
    bool current=h->available && dash_books_current(deck);
    bool fresh=current && deck->ready;
    dash_view_t v={
        .weather=&h->weather.service.view,.utc=utc,
        .status=h->status,.available=h->available,.english=h->language_en,
        .model=&store->model,.today=&store->today,.notice=journal_notice(store,h->available,h->language_en),
        .books=fresh?deck:NULL,
        .reading=current?deck->titles:NULL,
        .excerpt=current && deck->excerpt?h->last.value.excerpt:NULL,
    };
    int spine_x=dashboard_draw((painter_t){&h->c,glyph},&h->dashboard,&v);
    if (h->dashboard.panel==DASH_NORMAL) {
        uint32_t t0=tab_sub_start();
        draw_header(h,&h->c,0,UI_HOME_GRID_TOP,spine_x);
        tab_sub_stop(THEME,t0);
    }
}
static void status_repaint(home_t *h) {
    if (!h->dirty) h->partial_frame=true;
    if (!h->prior_frame && mogo_available()>MOGO_PIXELS) h->prior_frame=mogo_alloc(MOGO_PIXELS/2);
    h->dirty=true;
}
static void dashboard_idle(home_t *h) {
    if (h->dashboard.panel==DASH_THEME) return;
    if (native_elapsed(h->clock_at)>=1000) {
        h->clock_at=native_ms();
        if (home_status_changed(h->status,native_status_sample()) ||
            weather_now(&h->weather.service,h->clock_at)/60!=h->weather_minute) h->background_pending=true;
    }
    if (h->dashboard.panel!=DASH_NORMAL || !h->available) return;
    /* Retire stale targets immediately. The idle delay applies only to
     * mini-library work, never to validation of a visible reading card. */
    if (h->deck.primed && !dash_books_current(&h->deck)) {
        dash_books_release(&h->deck);
        h->dirty=true;
        return;
    }
    if (native_elapsed(h->dash_at)<180) return;
    if (!h->deck.ready && dash_books_step(&h->deck,&h->dashboard,h->settings.books,&h->last,
         STORAGE_SD_ROOT,BOOK_ROOT,STORAGE_SD_ROOT "/.mogo-x7p/shelf.bin",native_ms(),
         &h->shelf,&h->shelf_cache)) h->background_pending=true;
    if (h->shelf_cache) h->shelf_probed=true;
}
static bool engine_decode_art(const uint8_t *data,size_t size,uint8_t **gray,unsigned *w,unsigned *h) {
    cover_image_t img={0};
    if (!cover_portrait(data,size,&img) || !img.gray) return false;
    *gray=img.gray; *w=img.width; *h=img.height;
    return true;
}
static void lookup_query(home_t *h,bool char_mode) {
    char path[STORAGE_PATH_MAX],key[READER_SELECTION_BYTES+1];
    const char *full_query=h->selection.query;
    const char *query=full_query;
    if (reader_selection_english_key(query,key)) {
        query=key;
        full_query=key;
        char_mode=false;
        if (h->dictionary==BOOK_DICTIONARY_CHINESE) h->dictionary=BOOK_DICTIONARY_EN_ZH;
    } else {
        h->dictionary=BOOK_DICTIONARY_CHINESE;
    }
    h->entry=(book_dictionary_result_t){.status=BOOK_DICTIONARY_MISSING,.kind=h->dictionary};
    storage_lock();
    bool has_dict=storage_card_io_available() && storage_session_valid(STORAGE_SD,h->session) &&
                  book_dictionary_path(STORAGE_SD_ROOT "/dictionaries",h->dictionary,path,sizeof path);
    if (has_dict && char_mode && h->dictionary==BOOK_DICTIONARY_CHINESE) {
        book_dictionary_result_t *one=mogo_alloc(sizeof *one);
        if (one) {
            uint32_t seen[6]={0};
            unsigned seen_n=0,found_n=0;
            size_t def_used=0,qlen=strlen(full_query);
            book_dictionary_status_t last_err=BOOK_DICTIONARY_NOT_FOUND;
            snprintf(h->entry.query,sizeof h->entry.query,"%s",full_query);
            for (size_t i=0;i<qlen && seen_n<6;) {
                uint32_t cp=0;
                size_t step=book_txt_utf8_one((const unsigned char *)full_query+i,qlen-i,&cp);
                if (!step || step>qlen-i) break;
                i+=step;
                if (cp<=0x20u || step>=8) continue;
                bool dup=false;
                for (unsigned k=0;k<seen_n;k++) if (seen[k]==cp) { dup=true; break; }
                if (dup) continue;
                seen[seen_n++]=cp;
                char single[8];
                memcpy(single,full_query+i-step,step);
                single[step]=0;
                memset(one,0,sizeof *one);
                book_dictionary_status_t st=book_dictionary_lookup(path,single,one,NULL,NULL);
                if (st==BOOK_DICTIONARY_OK) {
                    found_n++;
                    if (def_used && def_used+2<sizeof h->entry.definition) {
                        h->entry.definition[def_used++]='\n';
                        h->entry.definition[def_used++]='\n';
                    }
                    int n=snprintf(h->entry.definition+def_used,sizeof h->entry.definition-def_used,
                                   "【%s】%s%s\n%s",single,one->reading[0]?" ":"",one->reading,one->definition);
                    if (n>0) {
                        size_t add=(size_t)n;
                        if (add>=sizeof h->entry.definition-def_used) def_used=sizeof h->entry.definition-1;
                        else def_used+=add;
                    }
                } else if (st!=BOOK_DICTIONARY_NOT_FOUND) last_err=st;
            }
            h->entry.definition[def_used]=0;
            h->entry.status=found_n?BOOK_DICTIONARY_OK:last_err;
            mogo_free(one);
        }
    } else if (has_dict) {
        book_dictionary_lookup(path,query,&h->entry,NULL,NULL);
    }
    storage_unlock();
    dict_view_ready(&h->dict_view,&h->entry,full_query,h->dictionary,char_mode);
    h->show_entry=h->dict_view.open;
}
static void lookup(home_t *h) { lookup_query(h,false); }
static void draw_entry(home_t *h) {
    dict_view_draw(&h->c,&h->dict_view,&h->entry,h->language_en);
}

static uint32_t page_end(const home_t *h) {
    if (h->engine.valid) return reader_engine_page_end_offset(&h->engine);
    return h->page.more && h->page.next.chapter==h->settings.books->pos.chapter?
           h->page.next.offset:h->src.end;
}
static bool marked(const home_t *h) {
    return reading_marked(h->book,h->settings.books->pos,page_end(h));
}
static unsigned progress(home_t *h) {
    return mogo_chapter_progress(&h->src,h->settings.books->pos);
}
static bool seekable(const home_t *h) {
    return h->src.end>h->src.start+1 && (h->src.resident || h->src.index);
}
// The TOC engine borrows this callback on the single product UI thread.
static uint8_t chapter_level(size_t i) {
    return mogo_toc_level(&home()->src,i);
}
static void jump_preview(home_t *h,rc_view_t *v) {
    unsigned pct=h->controls.percent;
    v->visible=h->toc.visible;
    v->chapters=h->src.chapters;
    v->english=h->language_en;
    if (h->controls.panel==RC_PAGE_JUMP) {
        size_t i;
        unsigned pages=(v->visible+RC_TOC_ROWS-1)/RC_TOC_ROWS;
        if (re_toc_view_window(&h->toc,rc_jump_page(pct,pages)*RC_TOC_ROWS,&i,1,chapter_level))
            v->preview=mogo_toc_label(&h->src,i);
    } else {
        v->target=mogo_preview_percent(&h->src,pct);
        v->preview=mogo_chapter_title(&h->src,v->target);
    }
}
static void reader_overlay(home_t *h) {
    if (h->controls.panel==RC_FONTS || h->controls.panel==RC_WEIGHT) {
        reader_fonts_draw(&h->c,h->controls.first,h->language_en,h->controls.panel==RC_WEIGHT);
        return;
    }
    if (h->controls.panel==RC_TYPOGRAPHY) {
        typography_draw((painter_t){&h->c,glyph},&h->typography,h->settings.dark,h->language_en);
        return;
    }
    const checkpoint_t *r=h->settings.books;
    rc_view_t view={.english=h->language_en,.marked=marked(h),.tts_busy=tts_busy(),
        .dark=h->settings.dark,.seekable=seekable(h),.size=h->settings.size,
        .progress=progress(h),.chapters=h->src.chapters,.chapter=r->pos.chapter,
        .mark_count=reading_mark_count(h->book),.selected_count=h->book->selected_count,
        .marks_error=h->book->marks_error,
        .book_title=h->book_title,.format=menu_format(h),
        .page_cur=h->engine.valid?h->engine.page_index+1:h->shown_page,
        .page_total=h->engine.valid?(re_chapter_pending(&h->engine.chapter)?0:h->engine.page_count):(h->shown_page?h->pages.total:0),
        .can_undo=r->pos.chapter!=h->controls.origin.chapter || r->pos.offset!=h->controls.origin.offset};
    if (h->controls.panel==RC_REFRESH_SETTINGS) view.refresh_count=native_refresh_count();
    view.status=h->typography.current.bars.status;
    view.paper=h->settings.paper;
    view.guide=h->typography.current.line;
    view.bg.offline=h->reader_bg.offline;
    view.bg.show_all=h->reader_bg.show_all;
    view.bg.count=h->reader_bg.count;
    view.bg.page=h->reader_bg.page;
    view.bg.pages=h->reader_bg.count?(h->reader_bg.count+READER_BG_SLOTS-1)/READER_BG_SLOTS:1;
    view.bg.active_name=reader_bg_basename(h->reader_bg.active_path);
    view.bg.notice=h->reader_bg.notice;
    if (h->controls.panel==RC_PAPER && h->reader_bg.open && h->reader_bg.paths) {
        for (unsigned slot=0;slot<READER_BG_SLOTS;slot++) {
            unsigned idx=h->reader_bg.page*READER_BG_SLOTS+slot;
            if (idx>=h->reader_bg.count) break;
            const char *p=h->reader_bg.paths[idx];
            view.bg.items[slot].name=reader_bg_basename(p);
            view.bg.items[slot].active=!strcmp(p,h->reader_bg.active_path);
            if (h->reader_bg.thumbs[slot]) {
                view.bg.items[slot].pixels=h->reader_bg.thumbs[slot];
                view.bg.items[slot].w=READER_BG_THUMB_W;
                view.bg.items[slot].h=READER_BG_THUMB_H;
            }
        }
    }
    if (rc_highlights(h->controls.panel)) {
        highlights_t *hl=&h->highlights;
        view.mark_count=hl_count(hl);
        view.marks_error=hl->error;
        view.selected_count=hl->selected;
        for (unsigned row=0;row<RC_HL_ROWS && h->controls.first+row<view.mark_count;row++) {
            unsigned i=h->controls.first+row;
            const hl_entry_t *e=hl->index->entries+i;
            view.marks[row].chapter=e->chapter;
            view.marks[row].title=e->title;
            view.marks[row].quote=hl_text(hl->index,e->quote);
            view.marks[row].note=hl_text(hl->index,e->note);
            view.marks[row].selected=hl->selection && hl->selection[i];
        }
    }
    if (rc_marks(h->controls.panel)) {
        for (unsigned row=0;row<RC_ROWS && h->controls.first+row<view.mark_count;row++) {
            unsigned index=h->controls.first+row;
            mogo_position_t m=h->book->marks->items[index];
            view.marks[row].chapter=m.chapter;
            view.marks[row].title=mogo_chapter_title(&h->src,m.chapter);
            view.marks[row].selected=reading_selected(h->book,index);
            view.marks[row].current=m.chapter==r->pos.chapter &&
                m.offset>=r->pos.offset && m.offset<page_end(h);
        }
    }
    unsigned selected=mogo_toc_selected(&h->src,r->pos);
    view.title=mogo_toc_label(&h->src,selected);
    if (!view.title) view.title=mogo_chapter_title(&h->src,view.chapter);
    view.book_progress=mogo_book_progress(&h->src,r->pos);
    view.toc_total=h->toc.count;
    if (rc_jumping(h->controls.panel)) jump_preview(h,&view);
    if (h->controls.panel==RC_TOC || rc_jumping(h->controls.panel)) {
        size_t entries[RC_TOC_ROWS];
        view.chapter=selected;
        view.visible=h->toc.visible;
        size_t n=re_toc_view_window(&h->toc,h->controls.first,entries,RC_TOC_ROWS,chapter_level);
        for (size_t i=0;i<n;i++) {
            size_t ch=entries[i];
            view.entries[i].chapter=ch;
            view.entries[i].title=mogo_toc_label(&h->src,ch);
            view.entries[i].level=chapter_level(ch);
            view.entries[i].parent=re_toc_view_has_children(&h->toc,ch,chapter_level);
            view.entries[i].closed=re_toc_view_closed(&h->toc,ch);
        }
    }
    view.font_name=fonts_name(FONT_READER);
    view.weight=fonts_weight();
    rc_paint(&h->c,&h->controls,&view,glyph);
    if (h->controls.panel==RC_TOC || rc_marks(h->controls.panel) ||
        rc_highlights(h->controls.panel) || rc_jumping(h->controls.panel))
        draw_status(h);
}
touch_scope_t home_touch_scope(void) {
    home_t *h=home();
    touch_scope_t s={.tab=-1};
    if (!h || h->paused) { s.blocked=true; return s; }
    s.layer=h->view+1;
    s.session=h->session;
    if (h->view==READING) {
        s.layer|=(unsigned)h->controls.panel<<4;
        if (h->controls.panel==RC_FONTS) s.layout=h->controls.first;
        s.detail=h->annotation.mode | (h->typography.panel<<8) | (h->show_entry<<16) | (h->engine.note_open<<17);
        if (h->typography.panel==TYPE_NAME) s.keys_top=TYPE_KEY_TOP;
        if (h->annotation.mode==AN_EDITOR) s.keys_top=NOTE_TOP;
        s.capture=h->controls.dragging || h->selecting;
        s.blocked=h->controls.input.locked;
    } else if (h->view==DASHBOARD) {
        s.layer|=(unsigned)h->dashboard.panel<<4;
        if (h->dashboard.panel==DASH_NORMAL) s.tab=0;
        if (h->weather.editing) s.keys_top=WEATHER_KEYS_TOP;
        if (h->dashboard.panel==DASH_STATS)
            s.detail=h->journal.ui.tab | (h->journal.ui.book_detail_open<<8);
    } else if (library(h)) {
        s.layer|=(unsigned)h->shelf.panel<<4;
        s.detail=(uint32_t)h->shelf.selecting | ((uint32_t)h->shelf.bulk<<1) | ((uint32_t)h->shelf.cat_picker<<2);
        if (h->shelf.panel==SH_BOOKS && !h->shelf.selecting) s.tab=1;
        s.keys_top=shelf_keyboard_top(&h->shelf);
    } else if (h->view==READ_SYNC) {
        s.detail=h->sync.view.phase | (h->sync.page<<8);
    } else if (h->view==SHELF) {
        if (h->hub) { s.tab=2; s.detail=1; }
        else {
            s.tab=h->fm.view==FM_LIST?2:-1;
            s.detail=2u+(uint32_t)h->fm.view+((uint32_t)h->fm.delete_confirm<<4);
            s.keys_top=fm_keyboard_top(&h->fm);
        }
    }
    else s.detail=h->photos.photo.image.gray!=NULL;
    if (s.keys_top) s.layout=ui_keyboard_layout_id();
    return s;
}
bool home_reader_night_body(void) {
    home_t *h=home();
    return home_reader_active() && !home_tts_controls() && h->settings.dark && h->controls.panel==RC_BODY &&
           !h->show_entry && !h->selection.active && !h->engine.note_open &&
           h->annotation.mode==AN_NONE;
}
static void submit(home_t *h) {
    bool partial=h->partial_frame;
    h->partial_frame=false;
    uint32_t full_before=native_full_refresh_count();
    if (full_before!=h->last_full_count) {
        h->last_full_count=full_before;
        h->reader_turns=0;
    }
    bool turn_frame=h->view==READING && h->book && h->book->turn_pending;
    unsigned full_every=native_refresh_count();
    if (!full_every) h->reader_turns=0;
    bool turn_cleanup=turn_frame && full_every>0 && h->reader_turns+1>=full_every;
    if (turn_cleanup) epd_wave_request_full();
    bool night_clean=h->night_clean_pending && home_reader_night_body();
    h->night_clean_pending=false;
    bool night_turn=turn_frame && !turn_cleanup && home_reader_night_body();
    bool ripple=turn_frame && !home_tts_controls() && !turn_cleanup && !h->settings.dark &&
        h->typography.current.turn_effect && h->controls.panel==RC_BODY &&
        !h->show_entry && h->annotation.mode==AN_NONE;
    turn_submit(ripple,h->settings.dark,h->map.count);
    h->display_failed=!(night_clean?native_present_night_clean(&h->c):
                        night_turn?native_present_night_turn(&h->c):
                        ripple?native_present_reader_turn(&h->c,!h->backward):
                        partial?native_present_partial(&h->c):native_present(&h->c));
    finish_close(h);
    if (h->display_failed) {
        book_end(0,h->unsaved);
        h->admit_turn=false;
        h->dirty=true;
        return;
    }
    if (h->view==DASHBOARD && h->dashboard.panel==DASH_THEME) theme_presented(&h->themes);
    uint32_t full_after=native_full_refresh_count();
    if (full_after!=h->last_full_count) {
        h->last_full_count=full_after;
        h->reader_turns=0;
    } else if (turn_frame && full_every>0) {
        ++h->reader_turns;
    }
    /* Start the quiet interval after a navigation frame, not at touch-down. */
    if (h->wall_deferred && !partial) h->wall_frame=native_ms();
    ++h->submitted;
    if (library(h) && !partial) h->shelf_shown=native_ms();
    if (h->view==READ_SYNC && h->sync.view.phase==SYNC_RUNNING) reading_sync_presented();
    if (h->position_pending) {
        h->controls.timer.armed=false;
        // Only a confirmed frame may update history, counters or persistent data.
        reading_state_t *book=h->book;
        reading_progress_t *p=&book->progress;
        mogo_position_t pos=h->settings.books->pos;
        if (h->backward && p->depth) --p->depth;
        else if (h->remember) {
            if (p->depth==HISTORY) {
                memmove(p->history,p->history+1,(HISTORY-1)*sizeof(*p->history));
                --p->depth;
            }
            p->history[p->depth++]=p->pos;
        }
        bool turn=book->turn_pending;
        if (!turn || pos.chapter!=p->pos.chapter) h->consecutive_turns=0;
        else if (h->consecutive_turns && h->reverse_edge==h->backward) h->consecutive_turns=2;
        else h->consecutive_turns=1;
        h->reverse_edge=turn && h->backward;
        if (turn && h->admit_turn) {
            bool adjacent=h->backward ?
                (p->depth && p->history[p->depth-1].chapter==pos.chapter &&
                 p->history[p->depth-1].offset<pos.offset) :
                (h->page.more && h->page.next.chapter==pos.chapter && h->page.next.offset>pos.offset);
            /* At an edge require one new tap. Inside the chapter a replay
             * can merge same-direction taps, but never replay a swipe. */
            turn_window_t mode=TURN_SINGLE_TAP;
            if (adjacent && pos.chapter==p->pos.chapter)
                mode=h->replay_frame?TURN_TAPS:TURN_BATCH;
            native_turn_window(h->backward?-1:1,h->turn_started,native_ms(),mode);
        }
        h->admit_turn=false;
        if (turn) {
            unsigned turns=unshown_turns?unshown_turns:1;
            unshown_turns=0;
            p->turns=turns>UINT32_MAX-p->turns?UINT32_MAX:p->turns+turns;
            h->session_turns+=turns;
            record_journal(h,pos,0,turns);
            book->pending_turns=turns+book->pending_turns>8?8:turns+book->pending_turns;
            if (p->pos.chapter!=pos.chapter) book->pending_turns=8;
        }
        book->turn_pending=false;
        p->pos=pos;
        unsigned pct=mogo_book_progress(&h->src,pos);
        reading_progress_set_pct(p,pct);
        dash_excerpt_observe(&h->last,pos,page_end(h),pct,
                             h->map.utf8,h->map.len,pos.offset==h->src.start,
                             h->opening,turn && !h->backward);
        book->dirty=true;
        book->frame=native_ms();
        reading_tick(book,book->frame,false,true);
        h->position_pending=false;
        h->remember=h->backward=false;
        bool opened=h->opening;
        if (opened) {
            h->cover_checked=false;
            if (!book_wallpaper_ready(&h->cover,book->progress.owner.path))
                book_wallpaper_clear(&h->cover);
            h->unsaved=true;
            h->opening=false;
            book_start(RECENT);
            save(h);
            book_stop(RECENT);
            if (h->unsaved) h->dirty=true;
        }
        if (!turn) checkpoint(h);
        if (opened && book->marks_pending)
            native_notice(TR("旧书签尚未写入存储卡","Card bookmark import pending"));
    }
    book_end(1,h->unsaved);
}
static mogo_type_t book_type(const home_t *h) {
    const rc_preferences_t *p=&h->controls.prefs;
    const reader_format_t *f=&h->typography.current;
    bool disp=f->title_size!=0;
    return (mogo_type_t){.size=h->settings.size,.margin=p->margin,.spacing=p->spacing,
        .dark=h->settings.dark,.body=chrome_body(&f->bars),
        .font_px=f->font_px,.margin_left=f->margin_left,.margin_right=f->margin_right,
        .margin_top=f->margin_top,.margin_bottom=f->margin_bottom,.line_pct=f->line_pct,
        .para_pct=f->para_pct,.tracking=f->tracking,.indent=f->indent,
        .indent_adjust=f->indent_adjust,.aa=h->settings.dark?READER_AA_OFF:f->aa,
        .title_style=disp?f->title_style:READER_TITLE_ORIGINAL,
        .title_size=disp?f->title_size:READER_TITLE_SIZE_DEFAULT,
        .vertical=disp && f->vertical!=0,
        .book_styles=!disp || f->book_styles!=0,
        .book_fonts=!disp || f->book_fonts!=0,
        .compact_punct=!disp || f->compact_punct!=0,
        .text_ink=!disp || f->text_ink!=0,
        .hide_images=h->settings.dark || (disp && f->hide_images!=0)};
}
static home_status_t reader_status_sample(const home_t *h,bool editor) {
    if (h->typography.current.bars.status && !editor) return native_status_sample();
    return (home_status_t){.face=native_lock_sample(true)};
}
static chrome_data_t bars_data(home_t *h,bool editor) {
    const checkpoint_t *recent=h->settings.books;
    const char *title=mogo_toc_label(&h->src,mogo_toc_selected(&h->src,recent->pos));
    if (!title) title=mogo_chapter_title(&h->src,recent->pos.chapter);
    h->bar_status=reader_status_sample(h,editor);
    h->bar_checked=native_ms();
    unsigned total=0;
    if (h->engine.valid) {
        h->shown_page=h->engine.page_index+1;
        if (!re_chapter_pending(&h->engine.chapter)) total=h->engine.page_count;
    } else {
        h->shown_page=chrome_needs_pages(&h->typography.current.bars,editor)?
            reader_pages_query(&h->pages,h->book,&h->src,recent->pos,book_type(h),reader_glyph,0):0;
        total=h->shown_page?h->pages.total:0;
    }
    return (chrome_data_t){.title=h->book_title,.chapter=title,.page=h->shown_page,
        .total=total,.percent=mogo_book_progress(&h->src,recent->pos),
        .status=h->bar_status,.english=h->language_en,.dark=h->settings.dark};
}
static bool bars_changed(home_t *h,uint32_t now) {
    bool editor=h->controls.panel==RC_CHROME;
    if (!h->engine.valid && chrome_needs_pages(&h->typography.current.bars,editor)) {
        if (h->shown_page) {
            if (h->pages.revision!=storage_path_revision(h->book->progress.owner.path)) return true;
        } else if (reader_pages_query(&h->pages,h->book,&h->src,h->settings.books->pos,book_type(h),reader_glyph,2)) return true;
    }
    if (now-h->bar_checked<5000 || (!h->typography.current.bars.status && !h->typography.current.bars.visible[0] && !h->typography.current.bars.visible[1])) return false;
    h->bar_checked=now;
    home_status_t current=reader_status_sample(h,editor);
    if (home_status_changed(h->bar_status,current) && h->typography.current.bars.status && !editor) return true;
    lock_face_t f=current.face,old=h->bar_status.face;
    bool time=false,power=false,date=false;
    for (int i=0;i<6;i++) if (h->typography.current.bars.visible[i/3]) {
        unsigned a=h->typography.current.bars.items[i];
        time|=a==SLOT_CLOCK;
        date|=a==SLOT_DATE;
        power|=a==SLOT_BATTERY || a==SLOT_ICON || a==SLOT_COMBINED;
    }
    return (time && (old.hour!=f.hour || old.minute!=f.minute || old.valid!=f.valid)) ||
        (power && (old.charge.percent!=f.charge.percent || old.charge.charging!=f.charge.charging)) ||
        (date && (old.valid!=f.valid || old.day!=f.day || old.month!=f.month || old.weekday!=f.weekday));
}
static mogo_rect_t rect_union(mogo_rect_t a,mogo_rect_t b) {
    if (!a.w) return b;
    if (!b.w) return a;
    int x=a.x<b.x?a.x:b.x,y=a.y<b.y?a.y:b.y;
    int right=a.x+a.w>b.x+b.w?a.x+a.w:b.x+b.w;
    int bottom=a.y+a.h>b.y+b.h?a.y+a.h:b.y+b.h;
    return (mogo_rect_t){x,y,right-x,bottom-y};
}
static void paint(home_t *h,bool background) {
    /* The binary preview thresholds gray pixels even where the final selection did not change. */
    mogo_rect_t polish=rect_union(h->drag_selection.damage,h->du_restore);
    h->du_restore=(mogo_rect_t){0};
    if (h->drag_selection.damage.w) native_slider_stop();
    memset(&h->drag_selection,0,sizeof h->drag_selection);
    h->drag_selection.fallback=h->selecting;
    tab_mark(TT_PAINT);
    if (h->view!=h->last_view || h->position_pending || h->opening || h->display_failed)
        h->partial_frame=false;
    /* Navigation can be followed immediately by another tap. Do not
     * postpone wallpaper recovery for an unrelated card remount. */
    if (h->position_pending || h->opening || (h->submitted && h->view!=h->last_view)) {
        h->wall_deferred=true;
        h->wall_frame=native_ms();
    }
    bool leaving_book=h->last_view==READING && h->view!=READING;
    h->last_view=h->view;
    h->language_en=!strcmp(epd_locale_get(),"en_us");
    bool dashboard_visible=h->view==DASHBOARD && h->dashboard.panel==DASH_NORMAL;
    bool dash_full=dashboard_visible && !h->showing_dashboard && home_full_refresh();
    if (h->opening || leaving_book || dash_full) {
        epd_wave_request_full();
        if (dash_full) tab_full_reason(1);
        else tab_full_reason(3);
    }
    h->showing_dashboard=dashboard_visible;
    bool reading=h->view==READING, dark=reading && h->settings.dark;
    checkpoint_t *recent=h->settings.books;
    // Selection, text input and status updates can use spare PSRAM. A failed or
    // externally dirtied frame must be resent without suppressing damage.
    bool editing=h->typography.panel==TYPE_NAME || h->selection.active ||
                 (h->view==DASHBOARD && h->weather.editing) ||
                 (library(h) && shelf_keyboard_top(&h->shelf)>0) ||
                 (h->view==SHELF && h->files && !h->hub && fm_keyboard_top(&h->fm)>0);
    /* The panel already holds the accepted frame for stable keyboard
     * input. Retain the separate snapshot for deferred background redraws,
     * selection handles and all non-keyboard cases. */
    bool key_frame=!background && !h->paused && !h->c.rotation && !h->display_failed &&
                   (editing || h->annotation.mode==AN_EDITOR) && native_keyboard_ready(home_touch_scope());
    if (editing && !key_frame && !h->prior_frame && mogo_available()>MOGO_PIXELS)
        h->prior_frame=mogo_alloc(MOGO_PIXELS/2);
    bool compare=!key_frame && h->prior_frame && !h->display_failed && !h->c.dirty.w && !h->position_pending;
    bool adjust=reading && h->annotation.mode==AN_ADJUST && !h->selecting && h->prior_frame;
    if (compare) memcpy(h->prior_frame,h->c.bits,MOGO_PIXELS/2);
    if (reading && h->annotation.mode==AN_EDITOR) {
        const hl_index_t *index=h->highlights.index;
        an_editor_draw((painter_t){&h->c,glyph},&h->annotation,
                       hl_text(index,index->entries[h->annotation.current].quote),h->language_en);
        if (compare) mogo_changed_area(&h->c,h->prior_frame);
        h->dirty=false;
        if (!h->paused) submit(h);
        return;
    }
    { uint32_t t0=tab_sub_start(); fill(h,0,0,WIDTH,HEIGHT,dark?0:15); tab_sub_stop(CLEAR,t0); }
    if (reading && h->controls.panel==RC_CHROME) {
        chrome_data_t data=bars_data(h,true);
        chrome_editor((painter_t){&h->c,glyph},&menu_format(h)->bars,&data,h->bar_slot);
    } else if (h->view==READ_SYNC) {
        sync_screen_draw(&h->c,&h->sync,h->language_en);
    } else if (h->view==PHOTOS) {
        gallery_draw((painter_t){&h->c,glyph},&h->photos,false,false,h->language_en);
        if (!h->photos.photo.image.gray) home_nav_draw(&h->c,2);
    } else if (reading && (h->controls.panel==RC_TOC || rc_marks(h->controls.panel) || rc_highlights(h->controls.panel) || rc_jumping(h->controls.panel))) {
        reader_overlay(h);
    } else if (reading) {
        mogo_type_t type=book_type(h);
        uint32_t sig=reader_engine_style_sig(&type,&h->typography.current,h->font_gen);
        if (h->book && (!h->engine.valid || h->engine.style_sig!=sig ||
            h->engine.chapter_index!=recent->pos.chapter || strcmp(h->engine.book_path,recent->path))) {
            storage_lock();
            if (storage_card_io_available() && storage_session_valid(STORAGE_SD,h->session) &&
                reading_same_source(h->book)) {
                mogo_position_t pos=recent->pos;
                if (h->engine.valid && h->engine.chapter_index==pos.chapter && !strcmp(h->engine.book_path,recent->path)) {
                    (void)reader_engine_reflow(&h->engine,recent->path,&h->src,&pos,&type,&h->typography.current,h->font_gen);
                } else {
                    (void)reader_engine_load(&h->engine,recent->path,&h->src,&pos,&type,&h->typography.current,h->font_gen,false);
                }
            }
            storage_unlock();
        }
        chrome_data_t data=bars_data(h,false);
        painter_t painter={&h->c,glyph};
        /* Keep the live header, including any ink extending into the body. */
        mogo_canvas_t header=h->c;
        header.dirty=(mogo_rect_t){0};
        chrome_draw_header((painter_t){&header,glyph},&h->typography.current.bars,&data);
        fonts_set_aa(type.aa);
        turn_mark(TT_BODY);
        if (h->opening && !h->c.rotation && sig==h->engine.style_sig)
            reader_engine_prepare_open(&h->engine,&type,&h->typography.current,fonts_weight());
        bool prepared=h->engine.valid && sig==h->engine.style_sig &&
            reader_engine_use_preview(&h->engine,&h->c,header.dirty.y+header.dirty.h,
                                      &h->typography.current,fonts_weight(),&h->map);
        if (prepared || (h->engine.valid && reader_engine_paint(&h->engine,&h->c,&type,&h->typography.current,dark,&h->map))) {
            h->page=(mogo_page_result_t){reader_engine_next_pos(&h->engine,&h->src),reader_engine_has_next(&h->engine)};
        } else {
            h->page=mogo_draw_text_page(&h->c,&h->src,recent->pos,type,reader_glyph,&h->map);
            reading_guides(&h->c,&h->map,&h->typography.current,dark);
        }
        fonts_set_aa(READER_AA_STANDARD);
        turn_mark(TT_CONTENT);
        /* E4P anchors paper to the screen, then draws the footer and track over it. */
        if (!dark) {
            if (*h->reader_bg.active_path && reader_bg_ensure(&h->reader_bg,h->session,h->c.rotation))
                reader_bg_composite(&h->c,&h->reader_bg);
            else if (h->settings.paper) {
                bool landscape=h->c.rotation&1u;
                reader_pattern(&h->c,h->settings.paper,(mogo_rect_t){0,0,
                    landscape?HEIGHT:WIDTH,landscape?WIDTH:HEIGHT});
            }
        }
        turn_mark(TT_PAPER);
        chrome_draw_footer(painter,&h->typography.current.bars,&data);
        bool vertical=h->engine.valid && h->engine.vertical;
        an_draw_marks(painter,&h->annotation,&h->map,&h->highlights,recent->pos.chapter,
                      dark,h->typography.current.line!=0,vertical);
        /* Reuse the comparison buffer for the page under both adjustment handles. */
        if (adjust) {
            if (compare) mogo_changed_area(&h->c,h->prior_frame);
            compare=false;
            memcpy(h->prior_frame,h->c.bits,MOGO_PIXELS/2);
        }
        an_draw_selection(painter,&h->annotation,&h->selection,&h->map,&h->highlights,
                          dark,h->language_en,vertical,(mogo_rect_t){0,0,WIDTH,HEIGHT});
        if (marked(h)) {
            int x=WIDTH-18,y=type.body.top>=22?type.body.top-22:0,ink=dark?15:0;
            fill(h,x,y,14,14,ink);
            for (int i=0;i<6;i++) {
                fill(h,x,y+14+i,6-i,1,ink);
                fill(h,x+8+i,y+14+i,6-i,1,ink);
            }
        }
        if (h->controls.panel==RC_BODY && !h->show_entry && !h->engine.note_open)
            reader_engine_return_paint(&h->engine,&h->c,h->language_en);
        reader_overlay(h);
        if (h->engine.note_open) reader_engine_note_paint(&h->engine,&h->c,h->language_en);
        if (h->show_entry) draw_entry(h);
        listen_draw(h);
    } else if (h->view==DASHBOARD) {
        tab_mark(TT_CONTENT);
        dashboard(h);
        tab_mark(TT_PAINTED);
        if (h->dashboard.panel==DASH_NORMAL) {
            uint32_t t0=tab_sub_start();
            home_nav_draw(&h->c,0);
            tab_sub_stop(NAV,t0);
        }
    } else if (library(h)) {
        if (!h->shelf.selecting && (h->shelf.panel==SH_BOOKS || h->shelf.panel==SH_FOLDERS)) {
            uint32_t t0=tab_sub_start();
            home_nav_draw(&h->c,1);
            tab_sub_stop(NAV,t0);
        }
        tab_mark(TT_BODY);
        if (h->shelf.panel!=SH_CAT_EDIT && h->shelf.panel!=SH_SEARCH)
            shelf_prepare(&h->shelf);
        tab_mark(TT_CONTENT);
        shelf_draw((painter_t){&h->c,glyph},&h->shelf,h->available,h->language_en);
        tab_mark(TT_PAINTED);
        { uint32_t t0=tab_sub_start(); draw_status(h); tab_sub_stop(STATUS,t0); }
        if (!h->shelf.selecting && h->shelf.panel==SH_BOOKS) {
            { uint32_t t0=tab_sub_start(); draw_header(h,&h->c,1,176,0); tab_sub_stop(THEME,t0); }
        }
    } else if (h->files && h->hub) {
        tab_mark(TT_CONTENT);
        file_hub_draw(&h->c,&h->files_home,h->language_en);
        tab_mark(TT_PAINTED);
        { uint32_t t0=tab_sub_start(); draw_status(h); tab_sub_stop(STATUS,t0); }
        { uint32_t t0=tab_sub_start(); draw_header(h,&h->c,2,200,0); tab_sub_stop(THEME,t0); }
        { uint32_t t0=tab_sub_start(); home_nav_draw(&h->c,2); tab_sub_stop(NAV,t0); }
    } else {
        fm_draw((painter_t){&h->c,glyph},&h->fm,h->available,h->language_en);
        draw_status(h);
        home_nav_draw(&h->c,2);
    }
    if (h->failed || h->unsaved || h->progress_failed || h->retry) {
        fill(h,20,905,644,88,0);
        text(h,42,919,640,h->failed?TR("无法读取图书，请检查文件与存储卡","Cannot open this book"):TR("书位尚未保存","Progress not saved"),1,true);
    }
    if (compare) mogo_changed_area(&h->c,h->prior_frame);
    h->c.dirty=rect_union(h->c.dirty,polish);
    /* The queued contact was made on the confirmed frame. Restore exactly
     * that canvas before processing it; a later idle pass retries the paint. */
    bool defer=background && compare && native_background_busy();
    if (defer) {
        memcpy(h->c.bits,h->prior_frame,MOGO_PIXELS/2);
        h->c.dirty=(mogo_rect_t){0};
        h->partial_frame=false;
        h->background_pending=true;
    }
    /* Once comparison is done the old frame can hold one span per cell.
     * The panel consumes the list synchronously, only for this dismissal. */
    _Static_assert(sizeof(mogo_rect_t)*MOGO_GLYPHS<=MOGO_PIXELS/2,"selection spans");
    mogo_rect_t *spans=(mogo_rect_t *)h->prior_frame;
    size_t count=0;
    if (reading && spans && !editing && !h->c.rotation && !h->position_pending &&
        !h->paused && !defer && !h->display_failed && !h->opening) {
        for (unsigned j=0;j<2;j++) {
            size_t i=h->retracted[j].start,end=h->retracted[j].end;
            while (i<end && end<=h->map.count) {
                mogo_rect_t r=an_next_span(&h->map,&i,end,h->engine.valid && h->engine.vertical);
                spans[count++]=r;
                h->c.dirty=rect_union(h->c.dirty,r);
            }
        }
    }
    memset(h->retracted,0,sizeof h->retracted);
    if (h->prior_frame && !editing && !count) { mogo_free(h->prior_frame); h->prior_frame=NULL; }
    h->dirty=false;
    mogo_rect_t retry=h->c.dirty;
    if (count) epd_reader_polish_stage(spans,count);
    if (!h->paused && !defer) submit(h);
    if (count) {
        if (epd_reader_polish_stage(NULL,0) && !h->display_failed) {
            /* No equivalent white transition in this temperature zone.
             * Reuse the same spans on an unchanged partial frame. */
            h->c.dirty=retry;
            h->partial_frame=true;
            epd_reader_polish_stage(spans,count);
            submit(h);
            epd_reader_polish_stage(NULL,0);
        }
        mogo_free(h->prior_frame);
        h->prior_frame=NULL;
    }
}

// Distinguish a normal position and a book-wide percent from a TOC row.
#define POSITION_TARGET UINT32_MAX
#define PERCENT_TARGET (UINT32_MAX-1)
#define PREVIOUS_TAIL (UINT32_MAX-2)
#define NEXT_HEAD (UINT32_MAX-3)
static bool load_target(home_t *h,const char *path,mogo_position_t pos,bool opening,unsigned row) {
    if (opening) reader_engine_discard_art(&h->reopen.art);
    storage_lock();
    turn_mark(TT_LOCK);
    bool cached=row==POSITION_TARGET && !opening && h->src.resident && pos.chapter==h->settings.books[0].pos.chapter &&
                pos.offset<h->src.len;
    bool ok=storage_card_io_available() && storage_session_valid(STORAGE_SD,h->session);
    if (ok && !opening) ok=reading_same_source(h->book);
    turn_mark(TT_READY);
    bool crossing=row==NEXT_HEAD || row==PREVIOUS_TAIL;
    if (ok && !opening && !crossing && !cached && h->src.epub && h->src.resident) {
        uint32_t chapter,offset;
        unsigned local;
        bool known=false;
        if (row==PERCENT_TARGET && h->controls.percent<=100) {
            chapter=epub_find_percent(h->src.epub,h->controls.percent,&local);
            known=chapter==h->settings.books[0].pos.chapter && mogo_seek_percent(&h->src,path,local,&offset);
        } else if (row!=POSITION_TARGET && row!=PERCENT_TARGET) {
            known=epub_target(h->src.epub,row,&chapter,&offset);
        }
        if (known && chapter==h->settings.books[0].pos.chapter && offset<h->src.len) {
            pos=(mogo_position_t){chapter,offset};
            cached=true;
        }
    }
    bool exchanged=false;
    if (ok && !opening && crossing) {
        mogo_type_t type=book_type(h);
        exchanged=reader_engine_cross(&h->engine,path,&h->src,&pos,&type,&h->typography.current,
                                     h->font_gen,row==PREVIOUS_TAIL);
    }
    if (ok && !cached && !exchanged) {
        /* A successful boundary exchange does not open a cold source. */
        if (mogo_available()<(opening?4u:3u)*1024*1024)
            theme_header_clear(&h->headers);
        if (opening) {
            mogo_page_source_t fresh={0};
            if (h->book) checkpoint(h);
            book_start(STATE);
            reading_state_t *next=reading_state_open(path,PRIVATE_ROOT,STORAGE_SD_ROOT,h->session);
            book_stop(STATE);
            reading_state_t **pending=next?pending_book(h,next):NULL;
            if (pending && *pending) {
                next->progress=(*pending)->progress;
                next->dirty=true;
            }
            if (next) pos=next->progress.pos;
            reopen_t *r=&h->reopen;
            bool reuse=can_reopen(r,next);
            uint32_t fingerprint=0;
            if (reuse) {
                /* read_epub reopens the archive, checks the entire directory
                 * fingerprint and extracts the requested chapter afresh. */
                fresh.epub=r->index;
                fingerprint=epub_fingerprint(r->index);
                r->index=NULL;
            } else discard_reopen(h);
            h->primed_recent=true;
            book_start(SOURCE);
            ok=next && mogo_read_source(&fresh,path,&pos)==MOGO_OK && reading_same_source(next);
            if (!ok && next && (next->progress.pos.chapter || next->progress.pos.offset)) {
                // Keep an invalid or unavailable target intact for later recovery.
                book_retry();
                pos=(mogo_position_t){0};
                ok=mogo_read_source(&fresh,path,&pos)==MOGO_OK && reading_same_source(next);
                next->progress_error=true;
            }
            book_stop(SOURCE);
            if (ok) {
                if (next->has_progress && next->progress.pos.offset!=pos.offset) next->progress_error=true;
                if (pending && *pending && !next->progress_error) {
                    reading_state_t *saved=*pending;
                    *pending=saved->retry_next;
                    reading_state_release(saved);
                }
                reader_engine_clear_images(&h->engine);
                if (reuse && r->images.used && fresh.epub && fingerprint==epub_fingerprint(fresh.epub) &&
                    strlen(path)<sizeof h->engine.book_path && !h->engine.valid) {
                    h->engine.images=r->images;
                    r->images=(re_img_cache_t){0};
                    strcpy(h->engine.book_path,path);
                }
                book_start(BIND);
                reading_bind(next,&fresh);
                book_stop(BIND);
                if (next->modified_book && !next->has_progress)
                    native_notice(TR("文件已更换，原书位已保留","Book changed. Previous position kept."));
                else if (next->marks_error)
                    native_notice(TR("无法读取书签，原记录已保留","Cannot read bookmarks. Original kept."));
                reading_state_release(h->book);
                h->book=next;
                book_start(EXCERPT);
                dash_excerpt_load(&h->last,&next->progress.owner,next->session,STORAGE_SD_ROOT);
                book_stop(EXCERPT);
                an_reset(&h->annotation,&h->selection);
                book_start(HIGHLIGHTS);
                hl_open(&h->highlights,next,STORAGE_SD_ROOT);
                book_stop(HIGHLIGHTS);
                h->export_attempt=native_ms();
                if (h->highlights.error) native_notice(TR("无法读取划线，原记录已保留","Cannot read highlights. Original kept."));
                else if (h->highlights.pending) native_notice(TR("摘录尚未同步，请检查存储卡","Text export pending. Check card."));
                h->progress_failed=false;
                mogo_source_close(&h->src);
                h->src=fresh;
            } else {
                reading_state_release(next);
                mogo_source_close(&fresh);
            }
            discard_reopen(h);
        } else if (row==PERCENT_TARGET) ok=mogo_read_percent(&h->src,path,&pos,h->controls.percent)==MOGO_OK;
        else if (row!=POSITION_TARGET && !crossing) ok=mogo_read_entry(&h->src,path,&pos,row)==MOGO_OK;
        else ok=mogo_read_source(&h->src,path,&pos)==MOGO_OK;
    }
    if (ok && !exchanged) {
        mogo_type_t type=book_type(h);
        book_start(ENGINE);
        bool reused=cached && reader_engine_seek_cached(&h->engine,path,&h->src,pos,&type,&h->typography.current,h->font_gen);
        if (!reused && !reader_engine_load(&h->engine,path,&h->src,&pos,&type,&h->typography.current,h->font_gen,row==PREVIOUS_TAIL))
            reader_engine_reset(&h->engine);
        book_stop(ENGINE);
    }
    storage_unlock();
    h->dirty=true;
    if (!ok) { h->failed=true; return false; }
    checkpoint_t *r=h->settings.books;
    unsigned count=mogo_toc_count(&h->src);
    if (opening || h->toc.count!=count) re_toc_view_reset(&h->toc,count);
    if (opening) {
        h->opened_from=h->view;
        h->controls.panel=RC_BODY;
        rc_cancel_drag(&h->controls);
        char copy[STORAGE_PATH_MAX];
        strcpy(copy,path);
        unsigned i=0;
        while (i<RECENT-1 && strcmp(r[i].path,copy)) ++i;
        h->session_ms=h->session_turns=0;
        h->reader_turns=0;
        h->last_full_count=native_full_refresh_count();
        h->opening=true;
        memmove(r+1,r,i*sizeof(*r));
        *r=(checkpoint_t){0};
        strcpy(r->path,copy);
        strcpy(h->book_title,basename_of(copy));
        char *dot=strrchr(h->book_title,'.');
        if (dot && dot!=h->book_title) *dot=0;
        h->view=READING;
    }
    r->pos=pos;
    h->position_pending=true;
    return true;
}

static bool load(home_t *h,const char *path,mogo_position_t pos,bool opening) {
    if (opening) {
        h->refresh_counts=false;
        book_begin(1,h->view==DASHBOARD?0:h->files?2:1,0);
        book_font_index(fonts_index_percent());
        collect_journal(h,true);
    }
    discard_shelf_cache(h);
    if (opening) {
        if (mogo_available()>=3u*1024*1024) dash_books_drop_mini(&h->deck,-1);
        else dash_books_release(&h->deck);
    }
    bool ok=load_target(h,path,pos,opening,POSITION_TARGET);
    if (opening && (!ok || mogo_available()<3u*1024*1024)) theme_header_clear(&h->headers);
    if (ok && opening) {
        h->stats_flushed_at=native_ms();
        if (!h->days_failed) h->days_attempt=h->stats_flushed_at;
        h->excerpt_pending=false;
    }
    if (opening) book_loaded(ok,h->src.epub?1:h->engine.is_palm?2:0,
                             h->book && h->book->has_progress,h->engine.valid);
    return ok;
}
static void jump_to(home_t *h,mogo_position_t pos,unsigned row) {
    checkpoint_t *r=h->settings.books;
    mogo_position_t old=r->pos;
    if (row==POSITION_TARGET && old.chapter==pos.chapter && old.offset==pos.offset) return;
    if (!load_target(h,r->path,pos,false,row)) return;
    if (old.chapter==r->pos.chapter && old.offset==r->pos.offset) return;
    h->remember=true;
}
static void jump(home_t *h,mogo_position_t pos) { jump_to(h,pos,POSITION_TARGET); }
static void turn(home_t *h,bool next) {
    if (library(h)) {
        shelf_turn(&h->shelf,next?1:-1);
    } else if (h->view==SHELF && h->files && !h->hub) {
        fm_turn(&h->fm,next?1:-1);
    } else if (h->view==READING) {
        uint32_t started=native_ms();
        bool replay=h->replay_turn;
        if (h->reverse_edge==next) font_prefetch_cancel();
        turn_begin(next,replay,h->src.epub?1:h->engine.is_palm?2:0);
        h->replay_turn=false;
        checkpoint_t *active=h->settings.books;
        reading_progress_t *p=&h->book->progress;
        if (h->engine.valid) {
            mogo_type_t type=book_type(h);
            mogo_position_t dest=active->pos;
            bool moved=false;
#ifdef MOGO_READER_TOUCH_TRACE
            if (next ? h->engine.page_index+1>=h->engine.page_count && h->engine.chapter_index+1>=h->src.chapters :
                       !h->engine.page_index && !h->engine.chapter_index && !p->depth)
                reader_event("book_edge",next,0,0);
#endif
            if (next) {
                if (h->engine.page_index+1<h->engine.page_count) {
                    storage_lock();
                    turn_mark(TT_LOCK);
                    moved=storage_card_io_available() && storage_session_valid(STORAGE_SD,h->session) &&
                          reading_same_source(h->book) &&
                          reader_engine_step_page(&h->engine,active->path,&h->src,1,&type,&h->typography.current,&dest);
                    storage_unlock();
                    if (moved) { active->pos=dest; h->position_pending=true; h->remember=true; h->dirty=true; }
                } else if (h->engine.chapter_index+1<h->src.chapters) {
                    jump_to(h,mogo_chapter_start(&h->src,h->engine.chapter_index+1),NEXT_HEAD);
                }
            } else {
                if (h->engine.page_index>0) {
                    storage_lock();
                    turn_mark(TT_LOCK);
                    moved=storage_card_io_available() && storage_session_valid(STORAGE_SD,h->session) &&
                          reading_same_source(h->book) &&
                          reader_engine_step_page(&h->engine,active->path,&h->src,-1,&type,&h->typography.current,&dest);
                    storage_unlock();
                    if (moved) { active->pos=dest; h->position_pending=true; h->backward=true; h->dirty=true; }
                } else if (h->engine.chapter_index>0) {
                    mogo_position_t prev_ch=mogo_chapter_start(&h->src,h->engine.chapter_index-1);
                    /* Bind the last page directly, without decoding an unrelated cover. */
                    discard_shelf_cache(h);
                    if (load_target(h,active->path,prev_ch,false,PREVIOUS_TAIL)) h->backward=true;
                } else if (p->depth && load(h,active->path,p->history[p->depth-1],false)) {
                    h->backward=true;
                }
            }
        } else {
            if (next?!h->page.more:!p->depth) reader_event("book_edge",next,0,0);
            if (next && h->page.more) jump(h,h->page.next);
            else if (!next && p->depth && load(h,active->path,p->history[p->depth-1],false)) h->backward=true;
        }
        turn_target(h->position_pending,active->pos.chapter!=p->pos.chapter);
        if (h->position_pending) {
            h->book->turn_pending=true;
            h->turn_started=started;
            h->replay_frame=replay;
            h->admit_turn=h->controls.panel==RC_BODY && !h->controls.input.locked &&
                !h->controls.timer.active && !h->selection.active && !h->show_entry && !h->engine.note_open;
            listen_turned(h);
        }
    }
}

#include "reader_tts.inc"

enum { PREV=-1, NEXT=-2, BACK=-3, ANNOTATE=-4, SEEK=-5, HOME=-6, DETAILS=-7, CONTROL=-100 };
static bool persist(home_t *h,rc_preferences_t prefs) {
    storage_lock();
    bool ok=rc_valid(&prefs) && storage_available(STORAGE_FLASH) && storage_mkdirs(PRIVATE_ROOT) &&
        storage_record_save(CONTROL_FILE,CONTROL_MAGIC,1,&prefs,sizeof prefs);
    storage_unlock();
    if (ok) h->controls.prefs=prefs;
    else native_notice(TR("设置未保存","Settings not saved"));
    return ok;
}
static bool save_input(home_t *h,rc_input_t next) {
    if (!rc_input_valid(&next)) {
        native_notice(TR("请先给侧键绑定触摸开关","Bind Touch lock to a side key first"));
        return false;
    }
    bool with_tts=memchr(next.keys,RC_TTS,sizeof next.keys)!=NULL;
    if (!storage_record_save(with_tts?PRIVATE_ROOT "/reader-input-v2.bin":INPUT_FILE,
                             INPUT_MAGIC,with_tts?2:1,&next,sizeof next)) {
        native_notice(TR("设置未保存","Settings not saved"));
        return false;
    }
    if (!with_tts && memchr(h->controls.input.keys,RC_TTS,sizeof next.keys))
        unlink(PRIVATE_ROOT "/reader-input-v2.bin");
    h->controls.input=next;
    h->controls.timer.armed=false;
    return true;
}
static void toggle_touch(home_t *h) {
    rc_input_t next=h->controls.input;
    next.locked^=1;
    if (!save_input(h,next)) return;
    h->controls.panel=RC_BODY;
    h->show_entry=false;
    h->selecting=false;
    h->action=0;
    h->dirty=true;
    an_reset(&h->annotation,&h->selection);
    native_notice(next.locked?TR("触摸已关闭，用绑定的侧键恢复","Touch off. Use bound key to restore"):
                              TR("触摸已开启","Touch enabled"));
}
static void night_toggle(home_t *h) {
    h->settings.dark^=1;
    epd_wave_request_full();
    h->dirty=true;
}
static void leave_reader(home_t *h,view_t destination) {
    if (h->position_pending) return;
    h->closing=h->view==READING && h->book;
    if (h->closing)
        book_begin(0,destination==DASHBOARD?0:h->files?2:1,h->src.epub?1:h->engine.is_palm?2:0);
    close_book(h);
    h->view=destination;
    h->show_entry=h->selecting=h->pressed=false;
    h->controls.panel=RC_BODY;
    rc_cancel_drag(&h->controls);
    h->scan=true;
}
static void seek_to(home_t *h,unsigned percent) {
    checkpoint_t *r=h->settings.books;
    uint32_t offset;
    storage_lock();
    bool ok=storage_card_io_available() && storage_session_valid(STORAGE_SD,h->session) &&
        mogo_seek_percent(&h->src,r->path,percent,&offset);
    storage_unlock();
    if (ok) {
        jump(h,(mogo_position_t){r->pos.chapter,offset});
        // Multiple percentages can map to the same UTF-8/16 character boundary.
        if (!h->failed) h->controls.settled=percent;
    }
    else h->failed=true;
}
static void toggle_mark(home_t *h) {
    checkpoint_t *r=h->settings.books;
    storage_lock();
    bool ok=reading_toggle(h->book,r->pos,page_end(h));
    storage_unlock();
    if (!ok) native_notice(TR("书签未保存，请检查存储卡","Bookmark not saved. Check the card."));
}
static void adopt_format(home_t *h,const reader_format_t *format) {
    h->typography.current=*format;
    if (!h->typography.current.font_px) reader_format_fill_extended(&h->typography.current);
    if (!h->typography.current.title_size) reader_format_fill_display(&h->typography.current);
    h->settings.size=h->typography.current.size;
    h->settings.paper=h->typography.current.paper;
    h->controls.prefs.margin=h->typography.current.margin;
    h->controls.prefs.spacing=h->typography.current.spacing;
}
/* This single record wins over the old recent/controls mirrors on boot. */
static bool commit_format(const reader_format_t *format) {
    home_t *h=home();
    reader_format_t next=*format;
    if (!next.font_px) reader_format_fill_extended(&next);
    if (!next.title_size) reader_format_fill_display(&next);
    next.size=next.font_px<=32?0:next.font_px>=44?2:1;
    if (!reader_format_valid(&next) || !storage_record_save(FORMAT_FILE,FORMAT_MAGIC,4,&next,sizeof(next))) {
        native_notice(TR("排版未保存","Layout not saved"));
        return false;
    }
    bool mirror=h->settings.size!=next.size || h->settings.paper!=next.paper;
    adopt_format(h,&next);
    reader_pages_clear(&h->pages);
    if (mirror) { h->unsaved=true; save(h); }
    return true;
}
/* Only the open sheet sees the draft. Pagination, prepaint and book
 * positions keep using the committed format until the reader is idle. */
static bool queue_format(home_t *h,const reader_format_t *next) {
    if (!reader_format_valid(next)) return false;
    h->format_draft=*next;
    h->format_pending=memcmp(next,&h->typography.current,sizeof *next)!=0;
    h->format_panel=h->controls.panel;
    h->format_feedback=true;
    return true;
}
static void flush_format(home_t *h) {
    if (!h->format_pending) return;
    h->format_pending=false;
    /* On save failure commit_format reports the error and leaves the
     * prior format intact. Redraw to discard the rejected preview. */
    commit_format(&h->format_draft);
    h->dirty=true;
}
static bool save_bg_path(home_t *h,const char *path) {
    char stored[STORAGE_PATH_MAX]={0};
    if (path && *path) {
        if (strlen(path)>=sizeof stored) return false;
        strcpy(stored,path);
    }
    storage_lock();
    bool ok=storage_available(STORAGE_FLASH) && storage_mkdirs(PRIVATE_ROOT) &&
            storage_record_save(BG_FILE,BG_MAGIC,1,stored,sizeof stored);
    storage_unlock();
    if (!ok) native_notice(TR("背景未保存","Background not saved"));
    return ok;
}
static bool apply_slider(home_t *h,unsigned slider,int value) {
    reader_format_t next=*menu_format(h);
    if (!next.font_px) reader_format_fill_extended(&next);
    switch (slider) {
    case 0:
        if (value<READER_PX_MIN) value=READER_PX_MIN;
        if (value>READER_PX_MAX) value=READER_PX_MAX;
        next.font_px=(uint8_t)value;
        break;
    case 1:
        if (value<0) value=0;
        if (value>READER_MARGIN_X_MAX) value=READER_MARGIN_X_MAX;
        next.margin_left=(uint8_t)(value/READER_MARGIN_STEP*READER_MARGIN_STEP);
        break;
    case 2:
        if (value<0) value=0;
        if (value>READER_MARGIN_X_MAX) value=READER_MARGIN_X_MAX;
        next.margin_right=(uint8_t)(value/READER_MARGIN_STEP*READER_MARGIN_STEP);
        break;
    case 3:
        if (value<0) value=0;
        if (value>READER_MARGIN_Y_MAX) value=READER_MARGIN_Y_MAX;
        next.margin_top=(uint8_t)(value/READER_MARGIN_STEP*READER_MARGIN_STEP);
        break;
    case 4:
        if (value<0) value=0;
        if (value>READER_MARGIN_Y_MAX) value=READER_MARGIN_Y_MAX;
        next.margin_bottom=(uint8_t)(value/READER_MARGIN_STEP*READER_MARGIN_STEP);
        break;
    case 5:
        if (value<READER_LINE_PCT_MIN) value=READER_LINE_PCT_MIN;
        if (value>READER_LINE_PCT_MAX) value=READER_LINE_PCT_MAX;
        next.line_pct=(uint8_t)(READER_LINE_PCT_MIN+(value-READER_LINE_PCT_MIN)/READER_LINE_PCT_STEP*READER_LINE_PCT_STEP);
        break;
    case 6: {
        int idx=reader_para_index((unsigned)value);
        if (idx<0) idx=0;
        next.para_pct=reader_para_pct((unsigned)idx);
        break;
    }
    case 7:
        if (value<READER_TRACK_MIN) value=READER_TRACK_MIN;
        if (value>READER_TRACK_MAX) value=READER_TRACK_MAX;
        next.tracking=(int8_t)value;
        break;
    default: return false;
    }
    return queue_format(h,&next);
}
static void step_slider(home_t *h,unsigned slider,int delta) {
    const reader_format_t *f=menu_format(h);
    switch (slider) {
    case 0: apply_slider(h,0,(int)f->font_px+delta); break;
    case 1: apply_slider(h,1,(int)f->margin_left+delta*READER_MARGIN_STEP); break;
    case 2: apply_slider(h,2,(int)f->margin_right+delta*READER_MARGIN_STEP); break;
    case 3: apply_slider(h,3,(int)f->margin_top+delta*READER_MARGIN_STEP); break;
    case 4: apply_slider(h,4,(int)f->margin_bottom+delta*READER_MARGIN_STEP); break;
    case 5: apply_slider(h,5,(int)f->line_pct+delta*READER_LINE_PCT_STEP); break;
    case 6: {
        int idx=reader_para_index(f->para_pct);
        if (idx<0) idx=0;
        idx+=delta;
        if (idx<0) idx=0;
        if (idx>=READER_PARA_STOPS) idx=READER_PARA_STOPS-1;
        apply_slider(h,6,reader_para_pct((unsigned)idx));
        break;
    }
    case 7: apply_slider(h,7,(int)f->tracking+delta); break;
    default: break;
    }
}
static bool restore_preset(const preset_slot_t *slot) {
    home_t *h=home();
    reader_format_t previous=h->typography.current;
    bool changed=memcmp(&previous,&slot->format,sizeof previous)!=0;
    if (changed && !commit_format(&slot->format)) return false;
    font_result_t result=fonts_restore(&slot->face);
    if (result==FONT_GONE || result==FONT_BAD) {
        reader_face_t fallback={.present=1,.weight=slot->face.weight};
        result=fonts_restore(&fallback);
        if (result==FONT_OK) native_notice(TR("预设字体不可用，已用内建字体","Using built-in font"));
    }
    if (result!=FONT_OK) {
        if (changed) commit_format(&previous);
        native_notice(fonts_error(result,h->language_en));
        return false;
    }
    home_fonts_changed();
    return true;
}
unsigned home_paper(void) { return home()->settings.paper; }
bool home_set_paper(unsigned paper) {
    if (paper>PAPER_DOTS) return false;
    home_t *h=home();
    reader_format_t next=h->typography.current;
    next.paper=paper;
    if (!commit_format(&next)) return false;
    if (*h->reader_bg.active_path && save_bg_path(h,"")) reader_bg_clear_active(&h->reader_bg);
    return true;
}
const char *home_paper_bg_name(void) {
    home_t *h=home();
    return reader_bg_basename(h->reader_bg.active_path);
}
void home_paper_bg_open(void) {
    home_t *h=home();
    reader_bg_sheet_open(&h->reader_bg,STORAGE_SD_ROOT);
    if (*h->reader_bg.active_path && !h->reader_bg.offline)
        (void)reader_bg_ensure(&h->reader_bg,h->reader_bg.session,0);
}
void home_paper_bg_close(void) {
    home_t *h=home();
    reader_bg_sheet_close(&h->reader_bg);
    if (h->view!=READING) reader_bg_release_full(&h->reader_bg);
}
bool home_paper_bg_toggle_scope(void) {
    return reader_bg_sheet_toggle_scope(&home()->reader_bg,STORAGE_SD_ROOT);
}
bool home_paper_bg_page(int delta) {
    return reader_bg_sheet_page(&home()->reader_bg,delta);
}
static bool paper_preview_cancelled(void *ctx) {
    (void)ctx;
#ifndef MOGO_HOST
    if (storage_release_requested() || board_power_pending()) return true;
#endif
    return native_input_pending();
}
int home_paper_bg_warm(void) {
    return reader_bg_sheet_warm(&home()->reader_bg,paper_preview_cancelled);
}
bool home_paper_bg_select(unsigned slot,bool english) {
    home_t *h=home();
    char chosen[STORAGE_PATH_MAX];
    if (!reader_bg_select(&h->reader_bg,slot,0,english,chosen,sizeof chosen)) return false;
    if (!save_bg_path(h,chosen)) {
        reader_bg_clear_active(&h->reader_bg);
        return false;
    }
    return true;
}
void home_paper_bg_view(pref_paper_bg_t *out) {
    if (!out) return;
    memset(out,0,sizeof *out);
    home_t *h=home();
    reader_bg_t *bg=&h->reader_bg;
    out->offline=bg->offline;
    out->show_all=bg->show_all;
    out->count=bg->count;
    out->page=bg->page;
    out->pages=bg->count?(bg->count+READER_BG_SLOTS-1)/READER_BG_SLOTS:1;
    out->active_name=reader_bg_basename(bg->active_path);
    out->notice=bg->notice;
    if (*bg->active_path && bg->full && bg->full_rotation==0) out->full=bg->full;
    if (bg->open && bg->paths) {
        for (unsigned slot=0;slot<READER_BG_SLOTS;slot++) {
            unsigned idx=bg->page*READER_BG_SLOTS+slot;
            if (idx>=bg->count) break;
            const char *p=bg->paths[idx];
            out->items[slot].name=reader_bg_basename(p);
            out->items[slot].active=!strcmp(p,bg->active_path);
            if (bg->thumbs[slot]) {
                out->items[slot].pixels=bg->thumbs[slot];
                out->items[slot].w=READER_BG_THUMB_W;
                out->items[slot].h=READER_BG_THUMB_H;
            }
        }
    }
}
static void save_bars(home_t *h,chrome_config_t next) {
    if (!chrome_valid(&next) || !memcmp(&next,&h->typography.current.bars,sizeof next)) return;
    reader_format_t format=h->typography.current;
    format.bars=next;
    commit_format(&format);
}
static void row_action(home_t *h,unsigned row) {
    rc_state_t *s=&h->controls;
    rc_preferences_t prefs=s->prefs;
    checkpoint_t *r=h->settings.books;
    if (s->panel==RC_GRID) {
        if (row<9) s->grid_pick=(uint8_t)(row+1);
    } else if (s->panel==RC_HL) {
        unsigned i=s->first+row;
        if (i>=hl_count(&h->highlights)) return;
        const hl_entry_t *e=h->highlights.index->entries+i;
        jump(h,(mogo_position_t){e->chapter,e->start});
        if (!h->failed) s->panel=RC_BODY;
    } else if (s->panel==RC_TOC || s->panel==RC_MARKS) {
        unsigned i=s->first+row;
        if (s->panel==RC_TOC) {
            size_t chapter;
            if (!re_toc_view_window(&h->toc,i,&chapter,1,chapter_level)) return;
            uint32_t part,offset;
            if (h->src.epub && !epub_target(h->src.epub,chapter,&part,&offset)) {
                re_toc_view_toggle(&h->toc,chapter,chapter_level);
                return;
            }
            jump_to(h,r->pos,chapter);
        }
        else if (s->panel==RC_MARKS && i<reading_mark_count(h->book)) jump(h,h->book->marks->items[i]);
        else return;
        if (!h->failed) s->panel=RC_BODY;
    } else if (s->panel==RC_LAYOUT) {
        typography_t *t=&h->typography;
        if (row==0) {
            fonts_scan();
            unsigned per=reader_fonts_per_page();
            unsigned index=fonts_selected(FONT_READER);
            s->first=index<fonts_count()?index/per:0;
            s->panel=RC_FONTS;
        } else if (row==1) {
            s->panel=RC_WEIGHT;
        } else if (row==2) {
            s->title_scroll=0;
            s->panel=RC_TITLE_STYLE;
        } else if (row==3) {
            s->panel=RC_SPACING;
        } else if (row==4) {
            s->panel=RC_BOOK_DISPLAY;
        } else if (row==5) {
            t->panel=TYPE_GUIDE;
            s->panel=RC_TYPOGRAPHY;
        } else if (row==6 && !h->settings.dark) {
            reader_format_t next=*menu_format(h);
            next.aa=(uint8_t)((next.aa+1)%3);
            queue_format(h,&next);
        }
    } else if (s->panel==RC_TITLE_STYLE) {
        if (row<READER_TITLE_COUNT) {
            reader_format_t next=*menu_format(h);
            if (!next.title_size) reader_format_fill_display(&next);
            next.title_style=(uint8_t)row;
            queue_format(h,&next);
        }
    } else if (s->panel==RC_BOOK_DISPLAY) {
        reader_format_t next=*menu_format(h);
        if (!next.title_size) reader_format_fill_display(&next);
        if (row==0) next.book_styles^=1;
        else if (row==1) next.book_fonts^=1;
        else if (row==2) next.compact_punct^=1;
        else if (row==3) next.text_ink^=1;
        else if (row==4 && !h->settings.dark) next.hide_images^=1;
        else return;
        queue_format(h,&next);
    } else if (s->panel==RC_SETTINGS || s->panel==RC_PAGE_SETTINGS || s->panel==RC_REFRESH_SETTINGS) {
        const rc_panel_t tabs[]={RC_SETTINGS,RC_PAGE_SETTINGS,RC_REFRESH_SETTINGS};
        if (row<3) s->panel=tabs[row];
        else if (s->panel==RC_SETTINGS) {
            if (row==3) s->panel=RC_TURN;
            else if (row==4) { s->binding=0; s->panel=RC_KEYS; }
            else if (row==5) toggle_touch(h);
            else if (row==6) s->panel=RC_AUTO;
            else if (row==7) listen_open(h);
        } else if (s->panel==RC_PAGE_SETTINGS && row==3) {
            chrome_config_t next=h->typography.current.bars;
            next.status^=1;
            save_bars(h,next);
        } else if (s->panel==RC_PAGE_SETTINGS && row==4) {
            h->bar_slot=0;
            s->panel=RC_CHROME;
        } else if (s->panel==RC_PAGE_SETTINGS && row==5) {
            reader_format_t next=h->typography.current;
            if (!next.title_size) reader_format_fill_display(&next);
            next.vertical^=1;
            commit_format(&next);
        } else if (s->panel==RC_PAGE_SETTINGS && row==6 && !h->settings.dark) {
            reader_bg_sheet_open(&h->reader_bg,STORAGE_SD_ROOT);
            s->panel=RC_PAPER;
        } else if (s->panel==RC_PAGE_SETTINGS && row==7) {
            night_toggle(h);
        } else if (s->panel==RC_REFRESH_SETTINGS && row==3) {
            if (native_refresh_cycle()) h->reader_turns=0;
            else native_notice(TR("设置未保存","Settings not saved"));
        } else if (s->panel==RC_REFRESH_SETTINGS && row==4 && !h->settings.dark) {
            reader_format_t next=h->typography.current;
            next.turn_effect^=1;
            commit_format(&next);
        }
    } else if (s->panel==RC_TURN && row<=RC_SWIPE_ONLY) {
        prefs.mode=row;
        if (row==RC_CUSTOM) { s->draft=prefs; s->grid_pick=0; s->panel=RC_GRID; }
        else persist(h,prefs);
    } else if (s->panel==RC_AUTO) {
        if (!row) {
            if (!s->timer.active) listen_close(h);
            s->timer=(rc_timer_t){.active=!s->timer.active,.interacted=native_ms()};
        }
        else if (rc_interval(row-1)) {
            rc_input_t next=s->input;
            next.seconds=rc_interval(row-1);
            save_input(h,next);
        }
    } else if (s->panel==RC_KEYS && row<4) {
        if (row<2) s->binding=3*row;
        else {
            s->binding=3*(s->binding/3)+(row==2?RC_SINGLE:RC_HOLD);
            s->panel=RC_BIND;
        }
    } else if (s->panel==RC_BIND && row<14) {
        rc_input_t next=s->input;
        unsigned a=rc_binding_choice(row);
        next.keys[s->binding/3][s->binding%3]=a;
        if (save_input(h,next)) s->panel=RC_KEYS;
    } else if (s->panel==RC_PAPER && row<=PAPER_DOTS) {
        reader_format_t next=h->typography.current;
        next.paper=row;
        if (commit_format(&next)) {
            if (*h->reader_bg.active_path && save_bg_path(h,"")) reader_bg_clear_active(&h->reader_bg);
            static const char *const zh[]={"已切换为纯白","已切换为方格","已切换为点阵"};
            static const char *const en[]={"Switched to White","Switched to Grid","Switched to Dots"};
            snprintf(h->reader_bg.notice,sizeof h->reader_bg.notice,"%s",h->language_en?en[row]:zh[row]);
        }
    }
}
void home_fonts_changed(void) {
    home_t *h=home();
    if (!h) return;
    h->font_gen++;
    h->hub_warm=(hub_warm_t){0};
    discard_shelf_cache(h);
    reader_pages_clear(&h->pages);
    if (h->view==READING) {
        if (h->controls.panel==RC_FONTS) h->controls.first=0;
        h->dirty=true;
    }
}
static void control(home_t *h,rc_action_t action) {
    rc_state_t *s=&h->controls;
    if (s->panel==RC_WEIGHT || s->panel==RC_FONTS) {
        if (action==RC_CLOSE) {
            if (s->panel==RC_FONTS) fonts_close_list();
            s->panel=RC_LAYOUT;
        } else if (s->panel==RC_WEIGHT) {
            int weight=fonts_weight();
            if (action==RC_PLUS) ++weight;
            else if (action==RC_MINUS) --weight;
            else if (action==RC_ROW) weight=0;
            else return;
            if (abs(weight)<=FONT_WEIGHT_LIMIT && !fonts_set_weight(weight))
                native_notice(TR("字重未保存","Weight not saved"));
        } else {
            unsigned per=reader_fonts_per_page();
            if (action==RC_PAGE_UP && s->first) --s->first;
            else if (action==RC_PAGE_DOWN && (s->first+1)*per<fonts_count()) ++s->first;
            else if (action>=RC_ROW && action<RC_ROW+per) {
                unsigned index=s->first*per+action-RC_ROW;
                if (index>=fonts_count()) return;
                font_result_t result=fonts_choose(FONT_READER,index,false);
                if (result!=FONT_OK) {
                    native_notice(fonts_error(result,h->language_en));
                    return;
                }
                fonts_close_list();
                s->panel=RC_LAYOUT;
                home_fonts_changed();
            }
        }
        return;
    }
    if (s->panel==RC_CHROME) {
        int a=(int)action-RC_CHROME_ACTION;
        if (action==RC_CLOSE || a==CH_BACK) s->panel=RC_PAGE_SETTINGS;
        else if (a>=CH_SELECT && a<CH_SET) h->bar_slot=a-CH_SELECT;
        else {
            reader_format_t next=*menu_format(h);
            if (chrome_update(&next.bars,a,h->bar_slot)) queue_format(h,&next);
        }
        return;
    }
    checkpoint_t *r=h->settings.books;
    if (rc_jumping(s->panel)) {
        if (action==RC_CLOSE || action==RC_CANCEL) s->panel=RC_TOC;
        else if (action==RC_MINUS && s->percent) --s->percent;
        else if (action==RC_PLUS && s->percent<100) ++s->percent;
        else if (action==RC_SAVE) {
            if (s->panel==RC_PAGE_JUMP) {
                unsigned pages=(h->toc.visible+RC_TOC_ROWS-1)/RC_TOC_ROWS;
                s->first=rc_jump_page(s->percent,pages)*RC_TOC_ROWS;
                s->panel=RC_TOC;
            } else {
                jump_to(h,r->pos,PERCENT_TARGET);
                if (!h->failed) s->panel=RC_BODY;
            }
        }
        return;
    }
    highlights_t *hl=&h->highlights;
    if (s->panel==RC_HL_CONFIRM) {
        if (action==RC_CANCEL || action==RC_CLOSE) s->panel=RC_HL_EDIT;
        if (action==RC_SAVE) {
            storage_lock();
            bool ok=hl_remove_selected(hl,h->book);
            storage_unlock();
            if (ok) {
                s->panel=RC_HL; s->first=0;
                if (hl->pending) native_notice(TR("划线已删除，摘录待同步","Deleted. Export pending."));
            } else native_notice(TR("删除失败，划线已保留","Delete failed. Highlights kept."));
        }
        return;
    }
    if (s->panel==RC_HL_EDIT) {
        if (action==RC_CLOSE || action==RC_EDIT) {
            hl_end_select(hl);
            s->panel=RC_HL;
            s->first=s->first/RC_HL_ROWS*RC_HL_ROWS;
        } else if (action==RC_SELECT_ALL) hl_select(hl,s->first,RC_HL_EDIT_ROWS);
        else if (action==RC_DELETE && hl->selected) s->panel=RC_HL_CONFIRM;
        else if (action>=RC_ROW && action<RC_ROW+RC_HL_EDIT_ROWS) hl_select(hl,s->first+action-RC_ROW,1);
        if (action!=RC_PAGE_UP && action!=RC_PAGE_DOWN) return;
    }
    if (s->panel==RC_HL && action==RC_EDIT) {
        if (hl_begin_select(hl)) {
            s->first=s->first/RC_HL_EDIT_ROWS*RC_HL_EDIT_ROWS;
            s->panel=RC_HL_EDIT;
        }
        return;
    }
    if (s->panel==RC_MARK_CONFIRM) {
        if (action==RC_CANCEL || action==RC_CLOSE) s->panel=RC_MARK_EDIT;
        if (action==RC_SAVE) {
            storage_lock();
            bool ok=reading_delete(h->book);
            storage_unlock();
            if (ok) { s->panel=RC_MARKS; s->first=0; }
            else native_notice(TR("删除失败，书签已保留","Delete failed. Bookmarks kept."));
        }
        return;
    }
    if (s->panel==RC_MARK_EDIT) {
        if (action==RC_CLOSE || action==RC_EDIT) {
            reading_cancel_edit(h->book);
            s->panel=RC_MARKS;
            s->first=s->first/RC_ROWS*RC_ROWS;
        } else if (action==RC_SELECT_ALL) reading_select(h->book,s->first,RC_EDIT_ROWS);
        else if (action==RC_DELETE && h->book->selected_count) s->panel=RC_MARK_CONFIRM;
        else if (action>=RC_ROW && action<RC_ROW+RC_EDIT_ROWS) reading_select(h->book,s->first+action-RC_ROW,1);
        if (action!=RC_PAGE_UP && action!=RC_PAGE_DOWN) return;
    }
    if (s->panel==RC_MARKS && action==RC_EDIT) {
        if (reading_edit(h->book)) {
            s->first=s->first/RC_EDIT_ROWS*RC_EDIT_ROWS;
            s->panel=RC_MARK_EDIT;
        }
        return;
    }
    if (action>=RC_SLIDER_TRACK && action<RC_SLIDER_TRACK+8) {
        apply_slider(h,(unsigned)(action-RC_SLIDER_TRACK),s->slider_val);
        return;
    }
    if (action>=RC_SLIDER_PLUS && action<RC_SLIDER_PLUS+8) {
        step_slider(h,(unsigned)(action-RC_SLIDER_PLUS),1);
        return;
    }
    if (action>=RC_SLIDER_MINUS && action<RC_SLIDER_MINUS+8) {
        step_slider(h,(unsigned)(action-RC_SLIDER_MINUS),-1);
        return;
    }
    if (action>=RC_INDENT && action<RC_INDENT+4) {
        reader_format_t next=*menu_format(h);
        next.indent=(uint8_t)(action-RC_INDENT);
        queue_format(h,&next);
        return;
    }
    if (action>=RC_GRID_PICK && action<RC_GRID_PICK+10) {
        if (s->panel==RC_GRID && s->grid_pick) {
            rc_set_cell(&s->draft,s->grid_pick-1,(unsigned)(action-RC_GRID_PICK));
            s->grid_pick=0;
        }
        return;
    }
    if (action>=RC_BG_ITEM && action<RC_BG_ITEM+READER_BG_SLOTS) {
        if (s->panel==RC_PAPER) {
            char chosen[STORAGE_PATH_MAX];
            if (reader_bg_select(&h->reader_bg,(unsigned)(action-RC_BG_ITEM),h->c.rotation,h->language_en,chosen,sizeof chosen)) {
                if (!save_bg_path(h,chosen)) reader_bg_clear_active(&h->reader_bg);
            }
        }
        return;
    }
    if (action>=RC_FOLD) {
        if (s->panel!=RC_TOC) return;
        size_t chapter;
        unsigned row=action-RC_FOLD;
        if (re_toc_view_window(&h->toc,s->first+row,&chapter,1,chapter_level) &&
            !re_toc_view_toggle(&h->toc,chapter,chapter_level)) row_action(h,row);
        return;
    }
    if (action>=RC_ROW) { row_action(h,action-RC_ROW); return; }
    switch (action) {
    case RC_PRESETS: {
        typography_t *t=&h->typography;
        t->panel=TYPE_SLOTS;
        fonts_snapshot(&t->face);
        presets_open(&t->store,STORAGE_SD_ROOT,h->session);
        s->panel=RC_TYPOGRAPHY;
        break;
    }
    case RC_BG_SCOPE:
        if (s->panel==RC_PAPER) reader_bg_sheet_toggle_scope(&h->reader_bg,STORAGE_SD_ROOT);
        break;
    case RC_BG_PREV:
        if (s->panel==RC_PAPER) reader_bg_sheet_page(&h->reader_bg,-1);
        break;
    case RC_BG_NEXT:
        if (s->panel==RC_PAPER) reader_bg_sheet_page(&h->reader_bg,1);
        break;
    case RC_INDENT_MINUS: case RC_INDENT_RESET: case RC_INDENT_PLUS: {
        reader_format_t next=*menu_format(h);
        if (action==RC_INDENT_RESET) next.indent_adjust=0;
        else if (action==RC_INDENT_MINUS && next.indent_adjust>READER_INDENT_ADJ_MIN) --next.indent_adjust;
        else if (action==RC_INDENT_PLUS && next.indent_adjust<READER_INDENT_ADJ_MAX) ++next.indent_adjust;
        queue_format(h,&next);
        break;
    }
    case RC_TITLE_MINUS: case RC_TITLE_RESET: case RC_TITLE_PLUS: {
        reader_format_t next=*menu_format(h);
        if (!next.title_size) reader_format_fill_display(&next);
        if (action==RC_TITLE_RESET) next.title_size=READER_TITLE_SIZE_DEFAULT;
        else if (action==RC_TITLE_MINUS && next.title_size>READER_TITLE_SIZE_MIN) next.title_size-=READER_TITLE_SIZE_STEP;
        else if (action==RC_TITLE_PLUS && next.title_size<READER_TITLE_SIZE_MAX) next.title_size+=READER_TITLE_SIZE_STEP;
        queue_format(h,&next);
        break;
    }
    case RC_SHOW: s->panel=RC_TOOLS; break;
    case RC_CONTENTS: {
        unsigned row=mogo_toc_selected(&h->src,r->pos);
        s->panel=RC_TOC;
        if (row>=h->toc.count) { s->first=0; break; }
        re_toc_view_reveal(&h->toc,row,chapter_level);
        s->first=re_toc_view_row(&h->toc,row,chapter_level)/RC_TOC_ROWS*RC_TOC_ROWS;
        break;
    }
    case RC_LIST_HL:
        if (s->panel!=RC_HL) { s->panel=RC_HL; s->first=0; }
        break;
    case RC_LIST_MARKS:
        if (s->panel==RC_MARKS) break;
        s->panel=RC_MARKS; s->first=0;
        break;
    case RC_DISMISS:
        if (s->panel==RC_PAPER) reader_bg_sheet_close(&h->reader_bg);
        s->grid_pick=0;
        s->panel=RC_BODY;
        break;
    case RC_SELECT_BOOK:
        s->panel=RC_BOOK_JUMP;
        s->percent=mogo_book_progress(&h->src,r->pos);
        break;
    case RC_SELECT_PAGE: {
        unsigned pages=(h->toc.visible+RC_TOC_ROWS-1)/RC_TOC_ROWS;
        if (pages>1) {
            s->panel=RC_PAGE_JUMP;
            s->percent=(s->first/RC_TOC_ROWS+1)*100/pages;
        }
        break;
    }
    case RC_BOOKMARK: toggle_mark(h); break;
    case RC_TYPE: s->panel=RC_LAYOUT; break;
    case RC_CONFIG: s->panel=RC_SETTINGS; break;
    case RC_TTS: if (listen_ui.active) listen_toggle(h); else listen_open(h); break;
    case RC_EXIT: leave_reader(h,h->opened_from); break;
    case RC_LIGHT:
        if (!native_light_toggle()) native_notice(TR("前光不可用","Frontlight unavailable"));
        break;
    case RC_NIGHT: night_toggle(h); break;
    case RC_REFRESH:
        if (home_reader_night_body()) h->night_clean_pending=true;
        else epd_wave_request_full();
        break;
    case RC_RETURN: leave_reader(h,DASHBOARD); break;
    case RC_PREVIOUS: case RC_NEXT: turn(h,action==RC_NEXT); break;
    case RC_CLOSE:
        if (s->panel==RC_GRID && s->grid_pick) s->grid_pick=0;
        else if (s->panel==RC_SPACING || s->panel==RC_TITLE_STYLE || s->panel==RC_BOOK_DISPLAY) s->panel=RC_LAYOUT;
        else if (s->panel==RC_PAPER) {
            reader_bg_sheet_close(&h->reader_bg);
            s->panel=RC_PAGE_SETTINGS;
        } else if (s->panel==RC_GRID) s->panel=RC_TURN;
        else if (s->panel==RC_BIND) s->panel=RC_KEYS;
        else if (s->panel==RC_KEYS || s->panel==RC_TURN || s->panel==RC_AUTO) s->panel=RC_SETTINGS;
        else if (s->panel==RC_TOOLS) s->panel=RC_BODY;
        else s->panel=RC_TOOLS;
        break;
    case RC_EXPAND:
        if (seekable(h)) {
            s->origin=r->pos;
            s->settled=s->origin_percent=progress(h);
            s->panel=RC_SEEK;
        } else native_notice(TR("当前内容仅支持翻页","Page turns only"));
        break;
    case RC_COLLAPSE: s->panel=RC_TOOLS; break;
    case RC_ORIGIN:
        jump(h,s->origin);
        if (!h->failed) s->settled=progress(h);
        break;
    case RC_MINUS: if (s->settled) seek_to(h,s->settled-1); break;
    case RC_PLUS: if (s->settled<100) seek_to(h,s->settled+1); break;
    case RC_PREV_CH:
        if (r->pos.chapter) jump(h,mogo_chapter_start(&h->src,r->pos.chapter-1));
        break;
    case RC_NEXT_CH:
        if (r->pos.chapter+1<h->src.chapters) jump(h,mogo_chapter_start(&h->src,r->pos.chapter+1));
        break;
    case RC_PAGE_UP: case RC_PAGE_DOWN: case RC_TEN_UP: case RC_TEN_DOWN: {
        if (s->panel==RC_TITLE_STYLE) {
            if (action==RC_PAGE_UP && s->title_scroll) --s->title_scroll;
            else if (action==RC_PAGE_DOWN && s->title_scroll<4) ++s->title_scroll;
            break;
        }
        bool toc=s->panel==RC_TOC;
        unsigned rows=rc_rows(s->panel);
        unsigned count=toc?h->toc.visible:rc_highlights(s->panel)?hl_count(hl):reading_mark_count(h->book);
        unsigned last=count?(count-1)/rows*rows:0;
        unsigned step=rows*((action==RC_TEN_UP || action==RC_TEN_DOWN)?10:1);
        if (action==RC_PAGE_UP || action==RC_TEN_UP) s->first=s->first>step?s->first-step:0;
        else s->first=s->first+step<last?s->first+step:last;
        break;
    }
    case RC_SAVE: if (persist(h,s->draft)) { s->grid_pick=0; s->panel=RC_TURN; } break;
    case RC_CANCEL: s->grid_pick=0; s->panel=RC_TURN; break;
    default: break;
    }
}
static bool begin_selection(home_t *h,point_t p) {
    h->annotation.preview_start=h->annotation.preview_end=0;
    const mogo_page_map_t *m=&h->map;
    unsigned chapter=h->settings.books->pos.chapter;
    uint32_t hit;
    if (!reader_selection_hit_byte(m->cells,m->count,p.x,p.y,&hit)) return false;
    for (size_t j=0;j<m->count;j++) if (m->cells[j].start==hit) {
        for (unsigned i=0;i<hl_count(&h->highlights);i++) {
            const hl_entry_t *e=h->highlights.index->entries+i;
            if (e->chapter==chapter && m->source[j].start>=e->start && m->source[j].start<e->end)
                return an_select(&h->annotation,&h->selection,m,&h->highlights,i,h->submitted);
        }
        break;
    }
    return reader_selection_begin(&h->selection,m->utf8,m->len,m->cells,m->count,0,h->submitted,p.x,p.y);
}
static void annotation_action(home_t *h,an_action_t command) {
    annotation_ui_t *a=&h->annotation;
    reader_selection_t *sel=&h->selection;
    highlights_t *hl=&h->highlights;
    if (command==AN_DISMISS) {
        if (sel->active && a->preview_end && a->mode!=AN_EDITOR) {
            size_t lo=sel->anchor<sel->focus?sel->anchor:sel->focus;
            size_t end=sel->anchor+sel->focus-lo+1;
            h->retracted[0].start=a->preview_start;
            h->retracted[0].end=lo<a->preview_end?lo:a->preview_end;
            h->retracted[1].start=end>a->preview_start?end:a->preview_start;
            h->retracted[1].end=a->preview_end;
        }
        an_reset(a,sel);
        return;
    }
    if (command==AN_LOOKUP && sel->dict_eligible) {
        a->mode=AN_NONE;
        lookup(h);
        return;
    }
    if (command==AN_NOTE && a->current<hl_count(hl)) {
        an_edit(a,hl_text(hl->index,hl->index->entries[a->current].note));
        return;
    }
    if (command==AN_REDO) { a->mode=AN_ADJUST; a->count=0; return; }
    if (command==AN_SAVE && ui_keyboard_pending()) {
        native_notice(TR("请先选择词语，再保存","Choose a candidate before saving."));
        return;
    }
    unsigned saved=0;
    bool ok=false,adjusting=a->mode==AN_ADJUST;
    storage_lock();
    if (command==AN_DELETE) ok=hl_remove(hl,h->book,a->current);
    if (command==AN_SAVE) ok=hl_note(hl,h->book,a->current,a->draft);
    if (command==AN_ADD && sel->active && sel->anchor<h->map.count && sel->focus<h->map.count) {
        size_t lo=sel->anchor<sel->focus?sel->anchor:sel->focus;
        size_t hi=sel->anchor+sel->focus-lo;
        ok=hl_change(hl,h->book,&h->src,h->settings.books->pos.chapter,
                     h->map.source[lo].start,h->map.source[hi].end,adjusting?(int)a->current:-1,&saved);
    }
    storage_unlock();
    if (!ok) {
        native_notice(TR("保存失败，请检查选区和存储卡","Check selection and card. Save failed."));
        if (adjusting) an_reset(a,sel);
        return;
    }
    if (hl->pending) {
        h->export_attempt=native_ms();
        native_notice(TR("划线已保存，摘录待同步","Saved. Text export pending."));
    }
    if (command==AN_ADD && an_select(a,sel,&h->map,hl,saved,h->submitted)) {
        a->mode=adjusting?AN_EXISTING:AN_SAVED;
    } else an_reset(a,sel);
}

static bool set_nav_style(unsigned next) {
    home_t *h=home();
    uint8_t style=next;
    if (!h || next>=NAV_STYLES) return false;
    /* v1 used 0..14. A disabled built-in keeps its last tile in the high
     * nibble. Legacy records still decode verbatim. */
    uint8_t stored=style;
    if (!nav_background_of(style)) stored|=h->themes.last_bg<<4;
    if (style!=h->nav_style && !storage_record_save(NAV_FILE,NAV_MAGIC,1,&stored,sizeof stored)) return false;
    h->nav_style=style;
    h->themes.style=style;
    return true;
}
static void dashboard_action(home_t *h,int action) {
    dashboard_t *d=&h->dashboard;
    dash_books_t *b=&h->deck;
    int x=action%WIDTH,y=action/WIDTH;
    if (d->panel==DASH_THEME) {
        int swipe=action==PREV?-1:action==NEXT?1:0;
        if (theme_action(&h->themes,action==BACK,swipe,x,y)) {
            d->panel=h->themes.home?DASH_NORMAL:DASH_APPEAR;
            if (h->themes.home) { h->from_settings=false; d->selected=-1; }
        }
        theme_tick(&h->themes,today());
        return;
    }
    if (d->panel==DASH_APPEAR) {
        if (action==BACK) { d->panel=DASH_NORMAL; d->selected=-1; d->failed=false; return; }
        if (action<=0) return;
        unsigned val=0,start_val=0,nav_theme=nav_theme_of(h->nav_style);
        dash_appear_hit_t hit=dashboard_appear_hit(d,nav_theme,x,y,&val);
        if (hit==APPEAR_NONE || hit!=dashboard_appear_hit(d,nav_theme,h->start.x,h->start.y,&start_val) || val!=start_val)
            return;
        d->failed=false;
        switch (hit) {
        case APPEAR_EDIT_LAYOUT: dashboard_edit(d,0,0); break;
        case APPEAR_BORDER:
        case APPEAR_READING:
        case APPEAR_CHART:
        case APPEAR_STREAK: {
            dashboard_record_t next=d->prefs;
            if (hit==APPEAR_BORDER) next.border=(uint8_t)val;
            else if (hit==APPEAR_READING) next.reading=(uint8_t)val;
            else if (hit==APPEAR_CHART) next.chart=(uint8_t)val;
            else next.hide_streak=(uint8_t)!next.hide_streak;
            if (memcmp(&next,&d->prefs,sizeof next)) {
                if (!save_dashboard(&next)) d->failed=true;
                else d->prefs=next;
            }
            break;
        }
        case APPEAR_WEATHER:
            h->weather.cities=false;
            h->weather_from_appear=true;
            d->panel=DASH_WEATHER_PANEL;
            break;
        case APPEAR_THEME:
            theme_enter(&h->themes,false);
            d->panel=DASH_THEME;
            break;
        case APPEAR_NAV_THEME: {
            uint8_t style=(uint8_t)nav_with_theme(h->nav_style,val);
            d->failed=!set_nav_style(style);
            break;
        }
        case APPEAR_NAV_BG:
            h->themes.style=h->nav_style;
            h->themes.set_style=set_nav_style;
            theme_enter(&h->themes,true);
            d->panel=DASH_THEME;
            break;
        case APPEAR_BACK:
            d->panel=DASH_NORMAL;
            d->selected=-1;
            break;
        case APPEAR_HOME:
            h->from_settings=false;
            d->panel=DASH_NORMAL;
            d->selected=-1;
            break;
        default: break;
        }
        return;
    }
    if (d->panel==DASH_WEATHER_PANEL) {
        int swipe=action==PREV?-1:action==NEXT?1:0;
        weather_screen_result_t res=weather_screen_input(&h->weather,action==BACK,swipe,
                                                         x,y,h->start.x,h->start.y,native_ms(),WEATHER_KEYS_TOP);
        if (res==WX_SCREEN_HOME) {
            h->from_settings=false;
            h->weather_from_appear=false;
            d->panel=DASH_NORMAL;
            d->selected=-1;
        } else if (res==WX_SCREEN_BACK) {
            d->panel=h->weather_from_appear?DASH_APPEAR:DASH_NORMAL;
            h->weather_from_appear=false;
        }
        return;
    }
    if (d->panel==DASH_STATS) {
        collect_journal(h,true);
        storage_lock();
        int swipe=action==PREV?-1:action==NEXT?1:0;
        journal_command_t cmd=journal_input(&h->journal,h->available,action==BACK,swipe,x,y,h->start.x,h->start.y);
        if (cmd==JOURNAL_EXIT) {
            d->panel=DASH_NORMAL;
            reading_stats_book_detail_clear(&h->journal.store.detail);
        } else if (cmd==JOURNAL_OPEN) {
            const char *path=journal_path(&h->journal.store);
            if (path) {
                if (mogo_available()>=3u*1024*1024) dash_books_drop_mini(b,-1);
                else dash_books_release(b);
                load(h,path,(mogo_position_t){0},true);
            } else h->failed=true;
        }
        storage_unlock();
        return;
    }
    if (action==BACK) { dashboard_back(d); return; }
    if (action==DETAILS) { dashboard_edit(d,h->start.x,h->start.y); return; }
    if (d->panel!=DASH_NORMAL) {
        if (action<=0) return;
        dashboard_record_t old=d->prefs;
        if (dashboard_change(d,h->start.x,h->start.y,save_dashboard) &&
            (old.recent!=d->prefs.recent || memcmp(old.layout,d->prefs.layout,sizeof old.layout))) {
            app_home_grid_t prev;
            app_home_grid_decode(old.layout,&prev);
            if (old.recent!=d->prefs.recent ||
                (app_home_grid_find_widget(&prev,APP_HOME_WIDGET_READING)<0)!=
                (app_home_grid_find_widget(&d->grid,APP_HOME_WIDGET_READING)<0) ||
                (app_home_grid_find_widget(&prev,APP_HOME_WIDGET_MINI_LIBRARY)<0)!=
                (app_home_grid_find_widget(&d->grid,APP_HOME_WIDGET_MINI_LIBRARY)<0))
                dash_books_release(b);
        }
        if (d->panel==DASH_THEME) theme_enter(&h->themes,false);
        return;
    }
    if (b->primed && !dash_books_current(b)) { dash_books_release(b); return; }
    if (action==PREV || action==NEXT) {
        int i=app_home_grid_find_widget(&d->grid,APP_HOME_WIDGET_MINI_LIBRARY);
        if (d->panel!=DASH_NORMAL || i<0 || !b->ready || b->count<2) return;
        app_home_grid_item_t t=d->grid.items[i];
        unsigned c,r;
        if (t.w==2 && t.h==2 && ui_home_grid_hit_cell(h->start.x,h->start.y,&c,&r) &&
            app_home_grid_item_at_cell(&d->grid,c,r)==i)
            b->selected=(b->selected+b->count+(action==NEXT?1:-1))%b->count;
        return;
    }
    unsigned index,start;
    dash_action_t a=dashboard_hit(d,b->ready?b:NULL,x,y,&index);
    if (a!=dashboard_hit(d,b->ready?b:NULL,h->start.x,h->start.y,&start) || start!=index) return;
    d->failed=false;
    switch (a) {
    case DASH_CUSTOMIZE: dashboard_edit(d,x,y); break;
    case DASH_PREFERENCES: native_open(N_SETTINGS); break;
    case DASH_WEATHER:
        if (weather_card_action(&h->weather,(weather_action_t)index,native_ms())) d->panel=DASH_WEATHER_PANEL;
        break;
    case DASH_JOURNAL:
        d->panel=DASH_STATS;
        journal_enter(&h->journal,d->prefs.chart);
        break;
    case DASH_CHART: dashboard_change(d,a,index,save_dashboard); break;
    case DASH_MODE:
        if (dashboard_change(d,a,index,save_dashboard)) dash_books_release(b);
        break;
    case DASH_SHUFFLE: dash_books_release(b); break;
    case DASH_SELECT: if (index<b->count) b->selected=index; break;
    case DASH_BOOK:
    case DASH_READ: {
        checkpoint_t *recent=h->settings.books;
        const char *source=a==DASH_READ?recent->path:b->titles[index+1].book.path;
        if (*source && h->available && (a!=DASH_READ || !b->ready || *b->titles[0].book.path)) {
            char path[STORAGE_PATH_MAX];
            strcpy(path,source);
            mogo_position_t pos={0};
            for (int k=0;k<RECENT;k++) if (!strcmp(recent[k].path,path)) pos=recent[k].pos;
            if (mogo_available()>=3u*1024*1024) dash_books_drop_mini(b,a==DASH_BOOK?(int)index:-1);
            else dash_books_release(b);
            load(h,path,pos,true);
            break;
        }
    }
        /* fall through */
    case DASH_OPEN_SHELF:
        h->files=false; strcpy(h->folder,BOOK_ROOT); h->view=SHELF; h->scan=true;
        break;
    default: break;
    }
}

static void relocate_book_metadata(const char *old_path,const char *new_path,void *ctx) {
    home_t *h=ctx;
    if (!h || !old_path || !*old_path) return;
    bool recent_changed=false;
    if (new_path && *new_path) {
        (void)reading_relocate_path(old_path,new_path,PRIVATE_ROOT,STORAGE_SD_ROOT,h->session);
        for (int i=0;i<RECENT;i++) {
            if (!strcmp(h->settings.books[i].path,old_path)) {
                snprintf(h->settings.books[i].path,sizeof h->settings.books[i].path,"%s",new_path);
                recent_changed=true;
            }
        }
    } else {
        (void)reading_clear_progress(old_path,PRIVATE_ROOT,STORAGE_SD_ROOT,h->session);
        for (int i=0;i<RECENT;i++) {
            if (!strcmp(h->settings.books[i].path,old_path)) {
                memmove(h->settings.books+i,h->settings.books+i+1,(size_t)(RECENT-1-i)*sizeof(checkpoint_t));
                memset(h->settings.books+RECENT-1,0,sizeof(checkpoint_t));
                recent_changed=true;
                --i;
            }
        }
    }
    if (recent_changed) {
        h->unsaved=true;
        h->cover_checked=false;
        book_wallpaper_clear(&h->cover);
    }
}

static bool rebase_path_buf(char *buf,size_t cap,const char *old_prefix,const char *new_prefix) {
    const char *suffix=file_tree_path_suffix(buf,old_prefix);
    if (!suffix) return false;
    if (!new_prefix || !*new_prefix) { buf[0]=0; return true; }
    char next[STORAGE_PATH_MAX];
    int n=snprintf(next,sizeof next,"%s%s",new_prefix,suffix);
    if (n<=0 || (size_t)n>=cap) return false;
    memcpy(buf,next,(size_t)n+1);
    return true;
}

static void relocate_tree_books(home_t *h,const char *old_path,const char *new_path,unsigned depth) {
    if (depth>8) return;
    struct stat st;
    if (stat(new_path,&st)) return;
    if (S_ISREG(st.st_mode)) {
        if (file_tree_is_book_path(old_path)) relocate_book_metadata(old_path,new_path,h);
        return;
    }
    if (!S_ISDIR(st.st_mode)) return;
    DIR *d=opendir(new_path);
    if (!d) return;
    char *buf=mogo_alloc(STORAGE_PATH_MAX*2);
    if (!buf) { closedir(d); return; }
    char *oc=buf,*nc=buf+STORAGE_PATH_MAX;
    struct dirent *e;
    while ((e=readdir(d))) {
        if (!strcmp(e->d_name,".") || !strcmp(e->d_name,"..")) continue;
        if (snprintf(oc,STORAGE_PATH_MAX,"%s/%s",old_path,e->d_name)>=STORAGE_PATH_MAX ||
            snprintf(nc,STORAGE_PATH_MAX,"%s/%s",new_path,e->d_name)>=STORAGE_PATH_MAX) continue;
        relocate_tree_books(h,oc,nc,depth+1);
    }
    mogo_free(buf);
    closedir(d);
}

static bool relocate_file_metadata(home_t *h,const char *old_path,const char *new_path) {
    bool ok=true;
    if (file_tree_same_or_below(old_path,BOOK_ROOT) ||
        (new_path && file_tree_same_or_below(new_path,BOOK_ROOT))) {
        if (!shelf_store_relocate_index(STORAGE_SD_ROOT "/.mogo-x7p/shelf.bin",BOOK_ROOT,
                                        h->session,old_path,new_path)) ok=false;
    }
    if (new_path && *new_path) relocate_tree_books(h,old_path,new_path,0);
    wall_record_t next_wall=h->art.saved;
    bool wall_changed=false;
    for (int i=0;i<2;i++)
        if (rebase_path_buf(next_wall.paths[i],sizeof next_wall.paths[i],old_path,new_path))
            wall_changed=true;
    if (rebase_path_buf(next_wall.bookmark_path,sizeof next_wall.bookmark_path,old_path,new_path))
        wall_changed=true;
    if (wall_changed) {
        h->art.saved=next_wall;
        (void)storage_record_save(WALL_FILE,WALL_MAGIC,3,&next_wall,sizeof next_wall);
    }
    char bg[STORAGE_PATH_MAX];
    snprintf(bg,sizeof bg,"%s",h->reader_bg.active_path);
    if (rebase_path_buf(bg,sizeof bg,old_path,new_path)) {
        (void)storage_record_save(BG_FILE,BG_MAGIC,1,bg,sizeof bg);
        reader_bg_release_cache(&h->reader_bg);
        snprintf(h->reader_bg.active_path,sizeof h->reader_bg.active_path,"%s",bg);
    }
    discard_shelf_cache(h);
    dash_books_release(&h->deck);
    return ok;
}

static void on_fm_deleted(const char *path,bool is_dir,void *ctx) {
    home_t *h=ctx;
    if (is_dir) return;
    if (file_tree_is_book_path(path)) {
        relocate_book_metadata(path,NULL,h);
        (void)shelf_store_relocate_index(STORAGE_SD_ROOT "/.mogo-x7p/shelf.bin",BOOK_ROOT,h->session,path,NULL);
    }
    wall_record_t next_wall=h->art.saved;
    bool wall_changed=false;
    for (int i=0;i<2;i++)
        if (rebase_path_buf(next_wall.paths[i],sizeof next_wall.paths[i],path,NULL)) wall_changed=true;
    if (rebase_path_buf(next_wall.bookmark_path,sizeof next_wall.bookmark_path,path,NULL)) wall_changed=true;
    if (wall_changed) {
        h->art.saved=next_wall;
        (void)storage_record_save(WALL_FILE,WALL_MAGIC,3,&next_wall,sizeof next_wall);
    }
    char bg[STORAGE_PATH_MAX];
    snprintf(bg,sizeof bg,"%s",h->reader_bg.active_path);
    if (rebase_path_buf(bg,sizeof bg,path,NULL)) {
        (void)storage_record_save(BG_FILE,BG_MAGIC,1,bg,sizeof bg);
        reader_bg_clear_active(&h->reader_bg);
    }
}

static void rescan_shelf_in_place(home_t *h) {
    storage_lock();
    shelf_store_scan(&h->shelf.store,BOOK_ROOT,STORAGE_SD_ROOT "/.mogo-x7p/shelf.bin",h->settings.books);
    apply_shelf_progress(h);
    storage_unlock();
    shelf_filter(&h->shelf);
    if (h->unsaved) save(h);
}

static void open_transfer_or_folder(home_t *h,int x,int y) {
    hub_action_t choice=file_hub_hit(x,y);
    if (choice!=file_hub_hit(h->start.x,h->start.y)) return;
    if (choice==HUB_USB) native_open(N_USB);
    else if (choice==HUB_WIFI) native_open(N_WIFI_TRANSFER);
    else if (choice==HUB_AP) native_open(N_HOTSPOT);
    else if (choice==HUB_SYNC) {
        retry_checkpoint(h,true);
        if (h->retry || h->book || reading_sync_busy()) {
            native_notice(TR("请等待读写完成","Wait for storage to finish"));
            return;
        }
        h->view=READ_SYNC;
        h->sync=(sync_screen_t){.card=h->session};
    } else if (file_hub_directory(choice)) {
        fm_open(&h->fm,STORAGE_SD_ROOT,choice);
        strcpy(h->folder,h->fm.dir);
        h->shortcut=choice; h->hub=false;
        h->first=0; h->scan=true;
    }
}
static void on_action(home_t *h,int action) {
    h->failed=false; h->dirty=true;
    if (h->view==READ_SYNC) {
        if (action!=HOME) {
            sync_action_t result=sync_screen_input(&h->sync,action==BACK,action==NEXT?1:action==PREV?-1:0,
                h->start.x,h->start.y,action%WIDTH,action/WIDTH);
            if (result==SYNC_WIFI_SETTINGS) native_open(N_WIFI);
            if (result==SYNC_AP_SETTINGS) native_open(N_TRANSFER);
            if (result!=SYNC_EXIT) return;
        }
        sync_screen_close(&h->sync);
        h->view=SHELF; h->scan=true;
        if (action!=HOME) return;
    }
    if (h->view==PHOTOS) {
        gallery_result_t result=action==HOME?PHOTO_EXIT:
            gallery_input(&h->photos,false,action%WIDTH,action/WIDTH,action==NEXT?1:action==PREV?-1:0,action==BACK);
        if (result==PHOTO_STAY) {
            if (h->photos.photo.image.gray) epd_wave_request_full();
            return;
        }
        gallery_close(&h->photos);
        h->view=SHELF; h->scan=true;
        if (result==PHOTO_EXIT && action!=HOME) return;
    }
    if (action==HOME) {
        if (h->dashboard.panel==DASH_THEME) theme_leave(&h->themes);
        if (h->dashboard.panel==DASH_WEATHER_PANEL) weather_screen_close(&h->weather);
        h->dashboard.panel=DASH_NORMAL;
        h->dashboard.selected=-1;
        h->weather_from_appear=false;
        h->from_settings=false;
        leave_reader(h,DASHBOARD);
        return;
    }
    if (h->view==DASHBOARD && (h->dashboard.panel!=DASH_NORMAL || action/WIDTH<UI_NAV_TOUCH_TOP)) {
        dashboard_action(h,action);
        if (h->from_settings && h->dashboard.panel==DASH_NORMAL) {
            native_open(N_SETTINGS);
            h->from_settings=false;
        }
        return;
    }
    if (h->view==READING && h->controls.panel==RC_TYPOGRAPHY) {
        if (typography_input(&h->typography,h->settings.dark,action%WIDTH,action/WIDTH,
                             h->start.x,h->start.y,action<0,native_ms(),commit_format,restore_preset))
            h->controls.panel=RC_LAYOUT;
        return;
    }
    if (action==ANNOTATE) { annotation_action(h,AN_ADD); return; }
    if (h->annotation.mode!=AN_NONE) {
        if (action<0) {
            if (action==BACK || h->annotation.mode!=AN_EDITOR) annotation_action(h,AN_DISMISS);
            return;
        }
        int x=action%WIDTH,y=action/WIDTH;
        if (h->annotation.mode==AN_EDITOR) {
            an_action_t a=an_editor_tap(&h->annotation,x,y,native_ms(),glyph);
            if (a!=AN_NOTE) annotation_action(h,a);
        } else if (an_hit(&h->annotation,x,y)==an_hit(&h->annotation,h->start.x,h->start.y))
            annotation_action(h,an_hit(&h->annotation,x,y));
        return;
    }
    if (h->engine.note_open) {
        if (action<0) {
            reader_engine_note_close(&h->engine);
            return;
        }
        int x=action%WIDTH,y=action/WIDTH;
        reader_note_action_t na=reader_engine_note_hit(&h->engine,x,y);
        if (na==RE_NOTE_ACT_DISMISS) reader_engine_note_close(&h->engine);
        else if (na==RE_NOTE_ACT_PREV) reader_engine_note_step(&h->engine,-1);
        else if (na==RE_NOTE_ACT_NEXT) reader_engine_note_step(&h->engine,1);
        else if (na==RE_NOTE_ACT_JUMP) {
            checkpoint_t *r=h->settings.books;
            mogo_type_t type=book_type(h);
            mogo_position_t dest=r->pos;
            storage_lock();
            bool ok=storage_card_io_available() && storage_session_valid(STORAGE_SD,h->session) &&
                    reading_same_source(h->book) &&
                    reader_engine_note_jump(&h->engine,r->path,&h->src,&type,&h->typography.current,&dest);
            storage_unlock();
            if (ok) { r->pos=dest; h->position_pending=true; h->remember=true; }
        }
        return;
    }
    if (h->show_entry) {
        if (action<0) {
            dict_view_reset(&h->dict_view);
            h->show_entry=false;
            annotation_action(h,AN_DISMISS);
            return;
        }
        dict_action_t da=dict_view_hit(&h->dict_view,action%WIDTH,action/WIDTH);
        if (da==DICT_ACT_PREV || da==DICT_ACT_NEXT) {
            dict_view_step(&h->dict_view,&h->entry,da);
        } else if (da==DICT_ACT_EN_ZH || da==DICT_ACT_EN_EN) {
            h->dictionary=da==DICT_ACT_EN_EN?BOOK_DICTIONARY_EN_EN:BOOK_DICTIONARY_EN_ZH;
            lookup_query(h,false);
        } else if (da==DICT_ACT_CHAR) {
            lookup_query(h,!h->dict_view.char_mode);
        } else if (da==DICT_ACT_CLOSE) {
            dict_view_reset(&h->dict_view);
            h->show_entry=false;
            annotation_action(h,AN_DISMISS);
        }
        return;
    }
    if (h->view==SHELF && h->files) {
        if (action==BACK) {
            if (h->hub) { h->view=DASHBOARD; return; }
        } else if (h->hub && action/WIDTH<UI_NAV_TOUCH_TOP) {
            if (action>0) open_transfer_or_folder(h,action%WIDTH,action/WIDTH);
            return;
        }
    }
    if (action==PREV || action==NEXT) { turn(h,action==NEXT); return; }
    int x=action%WIDTH,y=action/WIDTH;
    checkpoint_t *r=h->settings.books;
    if (h->view==READING) {
        if (action==BACK && h->controls.panel!=RC_BODY) control(h,RC_CLOSE);
        else if (action==BACK) leave_reader(h,h->opened_from);
        else if (action==SEEK && h->controls.panel==RC_SEEK) seek_to(h,h->controls.percent);
        else if (action<=CONTROL) control(h,CONTROL-action);
    } else if (library(h) && (action<0 || y<UI_NAV_TOUCH_TOP ||
                                 h->shelf.selecting || h->shelf.panel!=SH_BOOKS)) {
        shelf_t *s=&h->shelf;
        if (action==DETAILS) { x=h->start.x; y=h->start.y; }
        if (action>0 && shelf_hit(s,x,y)!=shelf_hit(s,h->start.x,h->start.y)) return;
        shelf_action_t result=action==BACK?shelf_back(s):shelf_tap(s,x,y,action==DETAILS,native_ms());
        if (result==SH_OPEN) {
            char path[STORAGE_PATH_MAX];
            strcpy(path,s->store.items[s->index].path);
            // Return catalog PSRAM before allocating the document and its indexes.
            shelf_store_release(&s->store);
            mogo_position_t pos={0};
            for (int i=0;i<RECENT;i++) if (!strcmp(path,r[i].path)) pos=r[i].pos;
            if (!load(h,path,pos,true)) h->scan=true;
        } else if (result==SH_WRITE) {
            storage_lock();
            bool ok=shelf_store_change(&s->store,s->flag,s->value);
            storage_unlock();
            shelf_written(s,ok);
        } else if (result==SH_CLEAR_PROGRESS) {
            storage_lock();
            for (int i=0;i<s->store.count;i++) {
                book_shelf_entry_t *e=s->store.items+i;
                if (!e->selected) continue;
                relocate_book_metadata(e->path,NULL,h);
                e->has_progress=false; e->pct=0; e->recent=0; e->selected=false;
            }
            storage_unlock();
            discard_shelf_cache(h);
            dash_books_release(&h->deck);
            if (h->unsaved) save(h);
            shelf_written(s,true);
        } else if (result==SH_DELETE_BOOKS) {
            unsigned deleted=0;
            storage_lock();
            file_tree_err_t err=shelf_store_delete_selected(&s->store,&deleted,relocate_book_metadata,h);
            storage_unlock();
            discard_shelf_cache(h);
            dash_books_release(&h->deck);
            rescan_shelf_in_place(h);
            s->panel=SH_BOOKS;
            s->failed=err!=FT_OK;
        } else if (result==SH_CAT_CREATE) {
            unsigned moved=0;
            storage_lock();
            file_tree_err_t err=shelf_store_create_category(&s->store,s->cat_draft);
            if (err==FT_OK && s->cat_picker) {
                char dest[STORAGE_PATH_MAX];
                snprintf(dest,sizeof dest,"%s/%s",BOOK_ROOT,s->cat_draft);
                err=shelf_store_move_selected(&s->store,dest,NULL,&moved,relocate_book_metadata,h);
            }
            storage_unlock();
            if (err==FT_OK) {
                discard_shelf_cache(h);
                dash_books_release(&h->deck);
                rescan_shelf_in_place(h);
            }
            shelf_cat_finish(s,result,err,moved,h->language_en);
        } else if (result==SH_CAT_RENAME) {
            char old_cat[STORAGE_PATH_MAX];
            snprintf(old_cat,sizeof old_cat,"%s/%s",BOOK_ROOT,s->cat_source);
            storage_lock();
            file_tree_err_t err=shelf_store_rename_category(&s->store,s->cat_source,s->cat_draft,
                                                            relocate_book_metadata,h);
            storage_unlock();
            if (err==FT_OK) {
                if (!strcmp(s->category,old_cat))
                    snprintf(s->category,sizeof s->category,"%s/%s",BOOK_ROOT,s->cat_draft);
                discard_shelf_cache(h);
                dash_books_release(&h->deck);
                rescan_shelf_in_place(h);
            }
            shelf_cat_finish(s,result,err,0,h->language_en);
        } else if (result==SH_CAT_MOVE || result==SH_CAT_UNCLASSIFY) {
            char dest[STORAGE_PATH_MAX],only[STORAGE_PATH_MAX];
            if (result==SH_CAT_UNCLASSIFY || !s->cat_dest[0]) strcpy(dest,BOOK_ROOT);
            else snprintf(dest,sizeof dest,"%s/%s",BOOK_ROOT,s->cat_dest);
            if (result==SH_CAT_UNCLASSIFY) snprintf(only,sizeof only,"%s/%s",BOOK_ROOT,s->cat_source);
            unsigned moved=0;
            storage_lock();
            file_tree_err_t err=shelf_store_move_selected(&s->store,dest,
                result==SH_CAT_UNCLASSIFY?only:NULL,&moved,relocate_book_metadata,h);
            storage_unlock();
            if (err==FT_OK) {
                discard_shelf_cache(h);
                dash_books_release(&h->deck);
                rescan_shelf_in_place(h);
            }
            shelf_cat_finish(s,result,err,moved,h->language_en);
        } else if (result==SH_CAT_REORDER) {
            storage_lock();
            bool ok=shelf_store_reorder_folder(&s->store,s->cat_source,s->cat_order_delta);
            storage_unlock();
            shelf_cat_finish(s,result,ok?FT_OK:FT_ERR_IO,0,h->language_en);
        } else if (result==SH_CAT_PREP_DELETE) {
            storage_lock();
            shelf_plan_delete_category(&s->store,s->cat_source,&s->cat_plan);
            storage_unlock();
            shelf_cat_finish(s,result,FT_OK,0,h->language_en);
        } else if (result==SH_CAT_EXEC_DELETE) {
            storage_lock();
            file_tree_err_t err=shelf_plan_execute(&s->store,&s->cat_plan,relocate_book_metadata,h);
            storage_unlock();
            if (err==FT_OK) {
                discard_shelf_cache(h);
                dash_books_release(&h->deck);
                rescan_shelf_in_place(h);
            }
            shelf_cat_finish(s,result,err,s->cat_plan.completed,h->language_en);
        } else if (result==SH_OPEN_FILE_MGR) {
            char target_path[STORAGE_PATH_MAX];
            strcpy(target_path,s->store.items[s->index].path);
            shelf_store_release(&s->store);
            h->files=true; h->hub=false;
            storage_lock();
            fm_open_focus(&h->fm,STORAGE_SD_ROOT,target_path,true);
            storage_unlock();
            strcpy(h->folder,h->fm.dir);
            h->scan=true;
        } else if (result==SH_EXIT) {
            h->view=DASHBOARD;
            shelf_store_release(&s->store);
        } else if (result==SH_RESCAN) {
            discard_shelf_cache(h);
            h->scan=true;
        }
    } else if (h->view==SHELF && h->files && !h->hub) {
        if (action>0 && y>=UI_NAV_TOUCH_TOP && h->fm.view!=FM_RENAME && h->fm.view!=FM_ACTIONS) {
            home_select_tab(nav_tab(h->start.x,h->start.y,x,y));
            return;
        }
        if (action==DETAILS) { x=h->start.x; y=h->start.y; }
        if (action>0 && fm_hit(&h->fm,x,y)!=fm_hit(&h->fm,h->start.x,h->start.y)) return;
        fm_action_t fa=action==BACK?fm_back(&h->fm):
            fm_tap(&h->fm,x,y,action==DETAILS,native_ms(),h->language_en);
        if (fa==FM_EXIT_HUB) {
            h->hub=true; strcpy(h->folder,STORAGE_SD_ROOT); h->scan=true;
        } else if (fa==FM_RESCAN) {
            h->scan=true;
        } else if (fa==FM_OPEN_BOOK) {
            char path[STORAGE_PATH_MAX];
            strcpy(path,h->fm.selected.path);
            mogo_position_t pos={0};
            for (unsigned i=0;i<RECENT;i++) if (!strcmp(path,r[i].path)) pos=r[i].pos;
            load(h,path,pos,true);
        } else if (fa==FM_OPEN_IMAGE) {
            gallery_open(&h->photos,STORAGE_SD_ROOT,h->fm.selected.path,GALLERY_FOLDER);
            h->view=PHOTOS;
            if (h->photos.photo.image.gray) epd_wave_request_full();
        } else if (fa==FM_SET_FONT) {
            fonts_scan();
            bool applied=false;
            unsigned n=fonts_count();
            for (unsigned i=1;i<n;i++) {
                if (!strcasecmp(fonts_item(i),h->fm.selected.name)) {
                    if (fonts_choose(FONT_SYSTEM,i,false)==FONT_OK) {
                        home_fonts_changed();
                        applied=true;
                    }
                    break;
                }
            }
            fonts_close_list();
            snprintf(h->fm.message,sizeof h->fm.message,"%s",
                     applied?TR("已设为系统字体","Set as system font"):
                     TR("字体需放入 /fonts 目录且为有效 TTF","Place valid TTF in /fonts to apply"));
        } else if (fa==FM_COPY) {
            const char *dot=h->fm.selected.is_dir?NULL:strrchr(h->fm.selected.name,'.');
            size_t stem_len=dot && dot!=h->fm.selected.name?(size_t)(dot-h->fm.selected.name):strlen(h->fm.selected.name);
            char stem[160],cand[256],dest[STORAGE_PATH_MAX];
            if (stem_len>=sizeof stem) stem_len=sizeof stem-1;
            memcpy(stem,h->fm.selected.name,stem_len); stem[stem_len]=0;
            const char *ext=dot && dot!=h->fm.selected.name?dot:"";
            const char *slash=strrchr(h->fm.selected.path,'/');
            size_t dlen=slash?(size_t)(slash-h->fm.selected.path):0;
            file_tree_err_t err=FT_ERR_SIZE;
            storage_lock();
            storage_info_t info={0};
            uint64_t free_bytes=0;
            if (h->available && storage_info(STORAGE_SD,&info) && info.total>=info.used)
                free_bytes=info.total-info.used;
            for (int num=1;num<100 && dlen;num++) {
                int used=num==1?snprintf(cand,sizeof cand,TR("%s 副本%s","%s copy%s"),stem,ext):
                    snprintf(cand,sizeof cand,TR("%s 副本 %d%s","%s copy %d%s"),stem,num,ext);
                if (used<=0 || (size_t)used>=sizeof cand) break;
                if (dlen+1+(size_t)used>=sizeof dest) break;
                memcpy(dest,h->fm.selected.path,dlen); dest[dlen]='/'; strcpy(dest+dlen+1,cand);
                struct stat st;
                errno=0;
                if (stat(dest,&st)!=0 && (errno==ENOENT || errno==-ENOENT)) {
                    err=file_tree_copy(h->fm.selected.path,dest,free_bytes);
                    break;
                }
            }
            storage_unlock();
            if (err==FT_OK) { discard_shelf_cache(h); dash_books_release(&h->deck); }
            fm_finish_copy(&h->fm,err,cand,h->language_en);
        } else if (fa==FM_RENAME_COMMIT || fa==FM_MOVE_COMMIT) {
            char old_path[STORAGE_PATH_MAX];
            strcpy(old_path,h->fm.selected.path);
            storage_lock();
            file_tree_err_t err=file_tree_move(old_path,h->fm.target_path);
            bool meta_ok=err==FT_OK?relocate_file_metadata(h,old_path,h->fm.target_path):true;
            storage_unlock();
            if (h->unsaved) save(h);
            if (fa==FM_RENAME_COMMIT) fm_finish_rename(&h->fm,err,meta_ok,h->language_en);
            else { fm_finish_move(&h->fm,err,meta_ok,h->language_en); if (err==FT_OK) h->scan=true; }
        } else if (fa==FM_DELETE_COMMIT) {
            storage_lock();
            file_tree_err_t err=file_tree_delete(h->fm.selected.path,on_fm_deleted,h);
            storage_unlock();
            if (h->unsaved) save(h);
            discard_shelf_cache(h);
            dash_books_release(&h->deck);
            fm_finish_delete(&h->fm,err,h->language_en);
            h->scan=true;
        }
    } else if (y>=UI_NAV_TOUCH_TOP) {
        home_select_tab(nav_tab(h->start.x,h->start.y,x,y));
    }
}

static void cancel_contact(home_t *h) {
    if (h->controls.dragging || h->drag_selection.damage.w) native_slider_stop();
    if (h->controls.dragging || (h->view==DASHBOARD && h->pressed)) h->dirty=true;
    if (h->selecting) { an_reset(&h->annotation,&h->selection); h->dirty=true; }
    if ((h->annotation.mode==AN_EDITOR || shelf_keyboard_top(&h->shelf)>0 ||
         (h->view==SHELF && h->files && !h->hub && fm_keyboard_top(&h->fm)>0) ||
         h->weather.editing || h->typography.panel==TYPE_NAME) && ui_keyboard_release()) h->dirty=true;
    rc_cancel_drag(&h->controls);
    h->pressed=h->selecting=false;
}
void home_key(bool previous,bool back) {
    home_t *h=home();
    if (!h || h->paused || h->position_pending) return;
    cancel_contact(h);
    if (home_tts_controls()) {
        /* Bluetooth remotes still send explicit page and back commands. */
        if (back || listen_ui.sheet) listen_back(h);
        else turn(h,!previous);
        return;
    }
    if (back) h->action=BACK;
    else if (h->view==READING && !h->show_entry && h->controls.panel!=RC_BODY) {
        if (h->controls.panel==RC_FONTS || h->controls.panel==RC_TOC || h->controls.panel==RC_MARKS || h->controls.panel==RC_MARK_EDIT ||
            h->controls.panel==RC_HL || h->controls.panel==RC_HL_EDIT)
            h->action=CONTROL-(previous?RC_PAGE_UP:RC_PAGE_DOWN);
        else h->action=BACK;
    } else {
        if (h->view==READING && h->controls.prefs.reverse_keys) previous=!previous;
        h->action=previous?PREV:NEXT;
    }
}
bool home_reader_active(void) {
    home_t *h=home();
    return h && !h->paused && h->view==READING && h->book;
}
/* Only the synchronous draw_rect interval lends the sealed layout and font
 * state to another task. The UI joins before changing either, even on failure.
 * The worker can stage the next chapter during an open or turn. It never
 * changes the selected page, progress, live canvas or display state. */
static struct {
    home_t *owner;
    reader_engine_t *engine;
    mogo_type_t type;
    const reader_format_t *format;
    int weight;
    bool backward,opening;
    uint32_t started;
    size_t before_scan;
#ifdef MOGO_TURN_TRACE
    edge_frame_t memory;
#endif
    unsigned io_ms;
    atomic_bool stop;
    unsigned steps;
#ifdef MOGO_HOST
    pthread_t thread;
#else
    bool ready;
    struct rt_semaphore run,done;
#endif
} prepaint;

static bool neighbor_unavailable(const home_t *h) {
#ifndef MOGO_HOST
    if (storage_release_requested() || board_power_pending()) return true;
#endif
    return !storage_card_io_available() || !storage_session_valid(STORAGE_SD,h->session);
}
static bool neighbor_interrupted(void *ctx) {
    return native_input_pending() || neighbor_unavailable(ctx);
}
static bool scan_stopped(void *ctx) {
    /* Queued taps cannot run until draw_rect returns. Do not throw away
     * useful work when a fast reader queues another turn during scanning. */
    return atomic_load_explicit(&prepaint.stop,memory_order_acquire) || neighbor_unavailable(ctx);
}
static void warm_edge(home_t *h,const mogo_type_t *type,bool reverse,bool (*stop)(void *)) {
    reader_engine_t *e=&h->engine;
    if (!e->is_epub || !h->book || !h->src.epub || (!reverse && re_chapter_pending(&e->chapter))) return;
#ifdef MOGO_TURN_TRACE
    e->probe=(edge_probe_t){0};
#endif
    if (stop(h)) { EDGE_NOTE(e,EDGE_STOP); return; }
    if (reverse ? !e->chapter_index : e->chapter_index+1>=e->chapter_count) {
        EDGE_NOTE(e,EDGE_END);
        return;
    }
    uint32_t target=reverse ? e->chapter_index-1 : e->chapter_index+1;
    reader_engine_select_edge(e,target);
#ifdef MOGO_TURN_TRACE
    e->probe.other=(unsigned)e->other.chapter.storage.committed;
    e->probe.returning=e->other.returning;
#endif
    if (!reader_engine_edge_needs_io(e)) {
        EDGE_NOTE(e,e->edge.chapter.data ? EDGE_READY : EDGE_RETRY_PAGE);
        return;
    }
#ifdef MOGO_HOST
    storage_lock();
#else
    if (!storage_lock_for(0)) { EDGE_NOTE(e,EDGE_LOCK); return; }
#endif
    if (stop(h)) EDGE_NOTE(e,EDGE_STOP);
    else if (!reading_same_source(h->book)) EDGE_NOTE(e,EDGE_SOURCE);
    else {
        EDGE_NOTE(e,EDGE_INVALID);
        reader_engine_warm_neighbor(e,&h->src,target,type,&h->typography.current,stop,h);
    }
    storage_unlock();
}

/* Leave time for returning the shared font state. A completed layout
 * survives cancellation, even if text mapping or artwork must wait. */
static bool edge_deadline(void *ctx) {
    return scan_stopped(ctx) || native_elapsed(prepaint.started) >= (prepaint.opening ? 300u : 480u);
}
/* At a landing page the next tap can cross back immediately. The opposite
 * boundary is a whole chapter away. Preserve the actual turn direction for
 * same-chapter painting, including the all-important second page. */
static bool boundary_backward(const reader_engine_t *e,bool backward) {
    if (!e->is_epub || e->page_count<3) return backward;
    if (!e->page_index && e->chapter_index) return true;
    if (e->page_index+1==e->page_count && e->chapter_index+1<e->chapter_count) return false;
    return backward;
}
static void scan_edge(bool reverse) {
    uint32_t start=native_ms();
    warm_edge(prepaint.owner,&prepaint.type,reverse,edge_deadline);
    prepaint.io_ms+=native_elapsed(start);
}

/* Select the direction before any drawing, even when the adjacent page
 * consumes the whole scan. Keep the return chapter in the opposite slot. */
static bool plan_scan_edge(reader_engine_t *e,bool backward,bool opening) {
    if (!e->is_epub || e->page_index>=e->page_count ||
        (backward ? !e->chapter_index : e->chapter_index+1>=e->chapter_count)) return false;
    reader_engine_select_edge(e,backward ? e->chapter_index-1 : e->chapter_index+1);
    if (!e->warm_zip) return false;
    if (opening) return true;
    /* Give the last scan to the boundary preview if possible. Only an
     * unbuilt layout may take time away from the last same-chapter page. */
    uint32_t left=backward ? e->page_index : e->page_count-1-e->page_index;
    return left<=1 && !e->edge.chapter.data && reader_engine_edge_needs_io(e);
}

typedef struct {
    home_t *home;
    uint32_t started;
    bool scan;
} reader_slice_t;

static bool reader_slice_stop(void *ctx) {
    reader_slice_t *slice=ctx;
    if (slice->scan) {
        /* On restore an illustration behind us should not take the whole
         * opening scan away from text in the expected direction. */
        reader_engine_t *e=prepaint.engine;
        bool opposite=(e->art_target<e->page_index)!=prepaint.backward;
        return scan_stopped(slice->home) || (prepaint.opening && opposite &&
               native_elapsed(slice->started)>=300);
    }
    return neighbor_interrupted(slice->home) || native_elapsed(slice->started)>=12;
}

/* Only extraction touches the card. Yield between PNG row groups even
 * when the input queue is being filled during an ongoing display scan. */
static bool warm_local_art(home_t *h,bool backward,bool scan,uint32_t started) {
    reader_engine_t *e=&h->engine;
    if (!reader_engine_art_pending(e,backward)) return false;
    reader_slice_t slice={h,started,scan};
    if (reader_slice_stop(&slice)) return true;
    if (!e->adjacent_art || reader_engine_art_reading(e)) {
#ifdef MOGO_HOST
        storage_lock();
#else
        if (!storage_lock_for(0)) return false;
#endif
        if (!reader_slice_stop(&slice) && reading_same_source(h->book))
            reader_engine_read_art(e,&h->src,reader_slice_stop,&slice);
        storage_unlock();
        if (reader_engine_art_reading(e)) return true;
    }
    bool started_decode=e->adjacent_art!=NULL;
    while (e->adjacent_art && !reader_slice_stop(&slice))
        reader_engine_step_art(&e->adjacent_art,&e->images);
    return started_decode;
}

static void prepaint_page(void) {
    uint8_t aa=fonts_aa();
    fonts_set_aa(prepaint.type.aa);
    reader_engine_t *e=prepaint.engine;
    bool reverse=boundary_backward(e,prepaint.backward);
    bool first=!scan_stopped(prepaint.owner) &&
        plan_scan_edge(e,reverse,prepaint.opening) && (prepaint.opening || reverse==prepaint.backward);
    if (prepaint.opening && !scan_stopped(prepaint.owner))
        warm_local_art(prepaint.owner,prepaint.backward,true,prepaint.started);
    if (first && !e->adjacent_art && !scan_stopped(prepaint.owner)) scan_edge(reverse);
    while (!scan_stopped(prepaint.owner)) {
        ++prepaint.steps;
        if (!reader_engine_warm_adjacent(e,&prepaint.type,prepaint.format,
                                         prepaint.weight,prepaint.backward,prepaint.before_scan)) break;
    }
    if (!prepaint.opening && !scan_stopped(prepaint.owner))
        warm_local_art(prepaint.owner,prepaint.backward,true,prepaint.started);
    if (re_chapter_pending(&e->chapter) && !scan_stopped(prepaint.owner))
        reader_engine_paginate(e,&prepaint.type,prepaint.format,12,scan_stopped,prepaint.owner);
    if (!first && !prepaint.opening && !e->adjacent_art && !scan_stopped(prepaint.owner)) scan_edge(reverse);
    while (!scan_stopped(prepaint.owner)) {
        ++prepaint.steps;
        if (!reader_engine_warm_boundary(e,&prepaint.type,prepaint.format,prepaint.weight)) break;
    }
    fonts_set_aa(aa);
}

#ifdef MOGO_HOST
static void *prepaint_task(void *arg) {
    (void)arg;
    prepaint_page();
    atomic_store(&prepaint.stop,true);
    return NULL;
}
#else
static void prepaint_task(void *arg) {
    (void)arg;
    for (;;) {
        if (rt_sem_take(&prepaint.run,RT_WAITING_FOREVER)!=RT_EOK) continue;
        prepaint_page();
        rt_sem_release(&prepaint.done);
    }
}

static bool prepaint_init(void) {
    if (prepaint.ready) return true;
    if (mogo_available()<3u*1024*1024 || rt_sem_init(&prepaint.run,"pg_run",0,RT_IPC_FLAG_FIFO)!=RT_EOK)
        return false;
    if (rt_sem_init(&prepaint.done,"pg_done",0,RT_IPC_FLAG_FIFO)!=RT_EOK) {
        rt_sem_detach(&prepaint.run);
        return false;
    }
    rt_thread_t task=epd_thread_create_psram("pg_draw",prepaint_task,NULL,40*1024,23,5);
    if (!task || rt_thread_startup(task)!=RT_EOK) {
        if (task) rt_thread_delete(task);
        rt_sem_detach(&prepaint.done);
        rt_sem_detach(&prepaint.run);
        return false;
    }
    return prepaint.ready=true;
}
#endif

/* UI thread, before lending the engine to the scan worker. */
static void reserve_reader_space(home_t *h) {
    if (!reader_engine_reserve_space(&h->engine)) theme_header_clear(&h->headers);
    /* Page and boundary previews can normally use everything above the
     * engine's 2 MiB reserve. Do not throw away the index on every preview. */
    if (mogo_available()<2u*1024*1024) {
        fonts_reclaim_masks(2u*1024*1024);
        if (mogo_available()<2u*1024*1024) fonts_trim_index();
    }
}

bool home_reader_scan_begin(mogo_canvas_t *canvas) {
    home_t *h=home();
    if (!home_reader_active() || canvas!=&h->c || h->c.rotation || !h->position_pending ||
        (!h->book->turn_pending && !h->engine.is_epub) ||
        (h->controls.panel!=RC_BODY && !(h->engine.is_epub && !h->book->turn_pending &&
            (h->controls.panel==RC_SEEK || h->controls.panel==RC_TOOLS))) || h->annotation.mode!=AN_NONE ||
        h->selection.active || h->engine.note_open || h->show_entry || !h->engine.valid ||
        (!h->engine.is_epub && (h->backward ? !h->engine.page_index :
                                 h->engine.page_index+1>=h->engine.page_count)) ||
        !h->available || h->failed || h->display_failed ||
        !storage_card_io_available() || !storage_session_valid(STORAGE_SD,h->session)) return false;
    mogo_type_t type=book_type(h);
    if (h->engine.style_sig!=reader_engine_style_sig(&type,&h->typography.current,h->font_gen)) return false;
    reserve_reader_space(h);
#ifndef MOGO_HOST
    if (storage_release_requested() || !prepaint_init()) return false;
#endif
    prepaint.owner=h;
    prepaint.opening=h->opening;
    prepaint.started=native_ms();
    prepaint.io_ms=0;
    prepaint.before_scan=mogo_available();
#ifdef MOGO_TURN_TRACE
    /* Idle belongs to the interval preceding this presentation. The UI
     * owns the probe again only after the worker has signalled completion. */
    prepaint.memory=(edge_frame_t){ .before=(unsigned)prepaint.before_scan,
        .current=(unsigned)h->engine.chapter.storage.committed,.idle=h->engine.probe };
    h->engine.probe=(edge_probe_t){0};
#endif
    prepaint.type=type;
    prepaint.format=&h->typography.current;
    prepaint.engine=&h->engine;
    prepaint.weight=fonts_weight();
    prepaint.backward=h->backward;
    prepaint.steps=0;
    atomic_store_explicit(&prepaint.stop,false,memory_order_release);
#ifdef MOGO_HOST
    return !pthread_create(&prepaint.thread,NULL,prepaint_task,NULL);
#else
    return rt_sem_release(&prepaint.run)==RT_EOK;
#endif
}

void home_reader_scan_end(void) {
#ifdef MOGO_TURN_TRACE
    uint32_t start=native_ms();
#endif
    atomic_store_explicit(&prepaint.stop,true,memory_order_release);
#ifdef MOGO_HOST
    if (pthread_join(prepaint.thread,NULL)) abort();
#else
    while (rt_sem_take(&prepaint.done,RT_WAITING_FOREVER)!=RT_EOK) {}
#endif
    turn_worker(prepaint.steps,native_elapsed(start),prepaint.io_ms,reader_engine_edge_stage(prepaint.engine));
#ifdef MOGO_TURN_TRACE
    prepaint.memory.after=(unsigned)mogo_available();
    prepaint.memory.scan=prepaint.engine->probe;
    prepaint.engine->probe=(edge_probe_t){0};
    turn_memory(&prepaint.memory);
#endif
    prepaint.owner=NULL;
    prepaint.engine=NULL;
    prepaint.format=NULL;
}

/* One read-only attempt after the dashboard settles. Any interruption
 * abandons partial metadata. A foreground open always rechecks progress. */
static void prime_recent(home_t *h) {
    const char *path=h->settings.books->path;
    const char *ext=strrchr(path,'.');
    h->primed_recent=true;
    if (!ext || strcasecmp(ext,".epub") || !reading_valid_path(path,STORAGE_SD_ROOT) ||
        storage_file_writers(path)) return;
    reading_state_t *s=reading_state_open(path,PRIVATE_ROOT,STORAGE_SD_ROOT,h->session);
    re_zip_archive_t *z=NULL;
    book_epub_t *index=NULL;
    if (s && !s->progress_error && !neighbor_interrupted(h) &&
        re_zip_open_idle(path,&z,neighbor_interrupted,h)==MOGO_OK &&
        epub_package(z,&index)==MOGO_OK && !re_zip_interrupted(z) && reading_same_source(s)) {
        reopen_t *r=&h->reopen;
        remember_index(h,s,index);
        r->hint=s->progress.pos;
        if (r->hint.chapter<epub_spine_count(index))
            (void)mogo_epub_text(index,z,r->hint.chapter,64u*1024u,&r->text,&r->length);
    }
    re_zip_close(z);
    reading_state_release(s);
}
static bool warm_recent(home_t *h) {
    reopen_t *r=&h->reopen;
    if ((h->primed_recent && !r->text && !r->art) || h->paused || !h->available || h->book ||
        h->dashboard.panel!=DASH_NORMAL || h->scan || h->dirty || h->failed || h->pressed ||
        h->display_failed || h->action || !h->submitted || native_elapsed(h->dash_at)<1200 ||
        !native_reader_clear() || neighbor_interrupted(h) || mogo_available()<(r->art?2u:4u)*1024*1024) return false;
    if (!h->primed_recent) {
#ifdef MOGO_HOST
        storage_lock();
#else
        if (!storage_lock_for(0)) return false;
#endif
        if (!r->index && !neighbor_interrupted(h)) prime_recent(h);
        storage_unlock();
        return r->text!=NULL;
    }
    if (r->session!=h->session || r->revision!=storage_path_revision(r->owner.path) ||
        strcmp(h->settings.books->path,r->owner.path)) {
        discard_reopen(h);
        return false;
    }
    if (r->art) {
        if (storage_file_writers(r->owner.path)) {
            reader_engine_discard_art(&r->art);
            return false;
        }
        uint32_t began=native_ms();
        for (unsigned i=0;i<8 && r->art && !neighbor_interrupted(h);i++) {
            reader_engine_step_art(&r->art,&r->images);
            if (native_elapsed(began)>=10) break;
        }
        return r->art!=NULL;
    }
    mogo_type_t type=book_type(h);
    unsigned px=type.font_px?type.font_px:reader_legacy_px(type.size);
    uint32_t start=native_ms();
    if (r->cursor<r->length) {
        for (unsigned i=0;i<64 && r->cursor<r->length;i++) {
            if (neighbor_interrupted(h) || native_elapsed(start)>=12) return true;
            uint32_t cp;
            r->cursor+=book_txt_utf8_one((const unsigned char *)r->text+r->cursor,r->length-r->cursor,&cp);
            ui_glyph_metrics_t metrics;
            if (cp>32) ui_text_glyph_styled(NULL,0,0,cp,px,0,15,true,0,0,&metrics);
        }
        return true;
    }
    if (!type.hide_images && !storage_file_writers(r->owner.path)) {
#ifdef MOGO_HOST
        storage_lock();
#else
        if (!storage_lock_for(0)) return false;
#endif
        mogo_page_source_t src={.epub=r->index,.bytes=r->text,.len=r->length,.resident=true};
        reader_engine_prime_art(&h->engine,r->owner.path,&src,r->hint,&type,&h->typography.current,
                                neighbor_interrupted,h);
        r->art=h->engine.edge.art;
        h->engine.edge.art=NULL;
        r->images=h->engine.images;
        h->engine.images=(re_img_cache_t){0};
        reader_engine_reset(&h->engine);
        storage_unlock();
    }
    mogo_free(r->text);
    r->text=NULL;
    return r->art!=NULL;
}

typedef struct { home_t *h; uint32_t start; } idle_probe_t;
static bool stop_shelf_probe(void *opaque) {
    idle_probe_t *probe=opaque;
    return native_background_busy() || neighbor_unavailable(probe->h) ||
        native_elapsed(probe->start)>=SHELF_PROBE_MS || mogo_available()<4u*1024*1024;
}

/* No mini-library scan to borrow. Probe once per settled dashboard and
 * discard the directory before yielding. Foreground scan still validates
 * membership, progress, and each cover against the live card. */
static bool probe_shelf(home_t *h) {
    if (h->shelf_cache || h->shelf_probed || native_elapsed(h->dash_at)<900) return false;
    h->shelf_probed=true;
    if (h->shelf.prefs.style==SH_NOTEPAD || h->shelf.panel!=SH_BOOKS ||
        h->shelf.selecting || h->shelf.bulk ||
        app_home_grid_find_widget(&h->dashboard.grid,APP_HOME_WIDGET_MINI_LIBRARY)>=0) return false;
    idle_probe_t probe={h,native_ms()};
    shelf_store_t snapshot={0};
    shelf_store_probe(&snapshot,BOOK_ROOT,STORAGE_SD_ROOT "/.mogo-x7p/shelf.bin",
                      h->settings.books,stop_shelf_probe,&probe);
    if (!snapshot.incomplete && !snapshot.damaged && !stop_shelf_probe(&probe))
        shelf_cache_seed(&h->shelf_cache,&h->shelf,&snapshot);
    shelf_store_release(&snapshot);
    return true;
}

static bool stop_count_probe(void *ctx) {
    const idle_probe_t *probe=ctx;
    return native_background_busy() || neighbor_unavailable(probe->h) ||
        native_elapsed(probe->start)>=150;
}

/* Called under the storage lock after the close journal has been collected.
 * Never expose a partially counted hub or bless old counts after a write. */
static bool warm_file_counts(home_t *h) {
    if (!h->refresh_counts || journal_job.copy || h->background_pending ||
        native_background_busy() || neighbor_unavailable(h)) return false;
    uint32_t vol=storage_volume_revision(STORAGE_SD);
    h->refresh_counts=false;
    if (!vol || h->session!=h->counts_session || vol==h->counts_volume) return false;
    int counts[HUB_SHORTCUT_COUNT];
    idle_probe_t probe={h,native_ms()};
    if (file_hub_probe_counts(STORAGE_SD_ROOT,counts,stop_count_probe,&probe) &&
        !stop_count_probe(&probe) && vol==storage_volume_revision(STORAGE_SD)) {
        memcpy(h->files_home.counts,counts,sizeof counts);
        h->counts_volume=vol;
    }
    return true;
}

/* UI-thread only. Yield at command boundaries, even during a long page.
 * No live canvas, book position, selection or display request is changed. */
static bool warm_tabs(home_t *h) {
    if (h->view!=DASHBOARD || h->dashboard.panel!=DASH_NORMAL || !h->deck.ready ||
        h->background_pending || native_elapsed(h->dash_at)<500 || native_background_busy() ||
        neighbor_unavailable(h) || mogo_available()<4u*1024*1024) return false;
    if (probe_shelf(h)) return true;
    if (shelf_cache_prime(h->shelf_cache,STORAGE_SD_ROOT)) {
        return true;
    }
    if (warm_file_counts(h)) return true;
    if (h->hub_zoom!=ui_zoom() || h->hub_english!=h->language_en) {
        h->hub_warm=(hub_warm_t){0};
        h->hub_zoom=ui_zoom();
        h->hub_english=h->language_en;
    }
    uint32_t start=native_ms();
    for (int i=0;i<4 && native_elapsed(start)<5;i++) {
        if (native_background_busy() || neighbor_unavailable(h) ||
            !file_hub_warm_glyph(&h->hub_warm,h->language_en)) return false;
    }
    return true;
}
bool home_warm_reader(void) {
    home_t *h=home();
    if (journal_job.copy) return false;
    if (h && (h->view==DASHBOARD || h->view==SHELF)) {
        if (h->view==DASHBOARD) {
            uint32_t t0=tab_stall_start();
            bool rmore=warm_recent(h);
            tab_stall_stop(WARM_RECENT,t0);
            if (rmore) return true;
        }
        if (h->paused || !h->available || h->book || h->scan || h->dirty || h->failed ||
            h->pressed || h->display_failed || h->action || !h->submitted ||
            !native_reader_clear() || neighbor_interrupted(h)) return false;
#ifdef MOGO_HOST
        storage_lock();
#else
        if (!storage_lock_for(0)) return false;
#endif
        uint32_t ft0=tab_stall_start();
        /* Start the reader tables before optional cover allocations. Once
         * glyphs are available, let the short dashboard jobs go first. */
        bool start_index=!fonts_index_percent() && !native_background_busy() && !neighbor_unavailable(h);
        bool more=start_index && fonts_warm_index();
        if (!more) more=library(h) && h->shelf.panel==SH_BOOKS && !h->shelf.selecting ?
            warm_file_counts(h):warm_tabs(h);
        if (!more && !start_index && !native_background_busy() && !neighbor_unavailable(h))
            more=fonts_warm_index();
        storage_unlock();
#ifdef MOGO_ACPU_FONT
        if (!more && !native_background_busy() && !neighbor_interrupted(h)) {
            mogo_type_t type=book_type(h);
            more=font_prefetch_idle(type.font_px?type.font_px:reader_legacy_px(type.size));
        }
#endif
        tab_stall_stop(WARM_FONT,ft0);
        return more;
    }
    bool seek_panel=h && (h->controls.panel==RC_SEEK || h->controls.panel==RC_TOOLS) &&
        (h->engine.seek_pair || re_chapter_pending(&h->engine.chapter));
    if (!home_reader_active() || !native_reader_clear() || h->dirty || h->pressed ||
        h->action || h->position_pending || h->engine.note_open || h->selection.active ||
        (!seek_panel && h->controls.panel!=RC_BODY) || h->annotation.mode!=AN_NONE || h->show_entry ||
        h->c.rotation || !h->available || h->display_failed || h->failed || !h->engine.valid ||
        !storage_card_io_available() || !storage_session_valid(STORAGE_SD,h->session)) return false;
    mogo_type_t type=book_type(h);
    if (h->engine.style_sig!=reader_engine_style_sig(&type,&h->typography.current,h->font_gen)) return false;
    uint32_t start=native_ms();
    int weight=fonts_weight();
    uint8_t saved_aa=fonts_aa();
    bool more;
    fonts_set_aa(type.aa);
    unsigned budget=32;
    more=false;
    if (!seek_panel || h->engine.seek_pair) {
        do {
            more=reader_engine_warm_adjacent(&h->engine,&type,&h->typography.current,weight,h->reverse_edge,0);
        } while (more && --budget && native_elapsed(start)<12 && !native_input_pending());
    }
    /* A completed jump still gets both landing previews first. */
    if (!more && h->engine.seek_pair && !h->reverse_edge) {
        while (budget && native_elapsed(start)<12 && !neighbor_interrupted(h)) {
            more=reader_engine_warm_seek_back(&h->engine,&type,&h->typography.current,weight);
            if (!more) break;
            --budget;
        }
    }
    if (seek_panel) {
        /* Use only the loaded chapter. Never open the book or draw under
         * the controls. Check for touch and the deadline at page seals. */
        if (!more && re_chapter_pending(&h->engine.chapter) && mogo_available()>2u*1024u*1024u) {
            reader_slice_t slice={h,start,false};
            more=reader_engine_paginate(&h->engine,&type,&h->typography.current,2,reader_slice_stop,&slice)
                 && re_chapter_pending(&h->engine.chapter);
        }
        fonts_set_aa(saved_aa);
        return more;
    }
    if (!more && !native_input_pending() && native_elapsed(start)<12)
        more=warm_local_art(h,h->reverse_edge,false,start);
    if (!more && h->consecutive_turns>=2 && !native_background_busy()) {
        while (budget && native_elapsed(start)<12 && !neighbor_interrupted(h)) {
            more=reader_engine_warm_lookahead(&h->engine,&type,&h->typography.current,weight,h->reverse_edge);
            if (!more) break;
            --budget;
        }
    }
    if (!more && re_chapter_pending(&h->engine.chapter) && native_elapsed(start)<12 &&
        !neighbor_interrupted(h) && mogo_available()>2u*1024u*1024u) {
        more=reader_engine_paginate(&h->engine,&type,&h->typography.current,4,neighbor_interrupted,h);
    }
    if (!more && !h->engine.adjacent_art && !native_input_pending()) {
        warm_edge(h,&type,boundary_backward(&h->engine,h->reverse_edge),neighbor_interrupted);
        while (budget && !neighbor_interrupted(h)) {
            more=reader_engine_warm_boundary(&h->engine,&type,&h->typography.current,weight);
            if (!more || native_elapsed(start)>=12) break;
            --budget;
        }
    }
    fonts_set_aa(saved_aa);
    /* Opening a book during index warmup used to suspend it for the entire
     * session. Only spend a spare iteration after page and edge work. */
    if (!more && native_elapsed(start)<12 && !native_background_busy() && !neighbor_unavailable(h)) {
#ifdef MOGO_HOST
        storage_lock();
#else
        if (!storage_lock_for(0)) return false;
#endif
        if (!neighbor_interrupted(h)) more=fonts_resume_index();
        storage_unlock();
    }
    return more;
}
bool home_reader_locked(void) {
    return home_reader_active() && !home_tts_controls() && home()->controls.input.locked;
}
bool home_reader_hold(int key) {
    return key>=2 && key<=3 && home_reader_active() &&
        (home_tts_controls() || home()->controls.input.keys[key-2][RC_HOLD]!=RC_NONE);
}
void home_reader_interrupt(void) {
    if (home()) {
        home()->controls.timer.armed=false;
        home()->controls.timer.interacted=native_ms();
    }
}
bool home_reader_timing(void) {
    return home_reader_active() && home()->controls.timer.armed;
}
uint32_t home_reader_wait(void) {
    home_t *h=home();
    if (!home_reader_timing() || !native_reader_clear() || native_background_busy() ||
        h->dirty || h->display_failed || h->failed || h->pressed || h->action ||
        h->position_pending || h->controls.panel!=RC_BODY || !h->available ||
        h->engine.note_open || h->selection.active || h->show_entry || h->annotation.mode!=AN_NONE)
        return 0;
    rc_timer_t *timer=&h->controls.timer;
    uint32_t now=native_ms(),idle=now-timer->interacted;
    if (idle>=RC_UNATTENDED_MS || now-timer->last>1000) return 1;
    uint32_t delay=rc_turn_delay(timer,h->controls.input.seconds,now);
    if (delay>RC_UNATTENDED_MS-idle) delay=RC_UNATTENDED_MS-idle;
    /* reading_tick discards gaps over five seconds. Leave headroom for
     * wakeup and service work, and never extend an earlier deadline. */
    return !delay?1:delay>4000?4000:delay;
}
void home_reader_waited(uint32_t elapsed) {
    /* Only the actual, bounded power wait is expected silence. Keep
     * rc_due's stall detection for all UI and service work around it. */
    if (home_reader_timing()) home()->controls.timer.last+=elapsed;
}
bool home_reader_gesture(int key,unsigned gesture,uint32_t released) {
    if (!home_reader_active() || key<2 || key>3 || (gesture!=RC_SINGLE && gesture!=RC_HOLD)) return false;
    home_t *h=home();
    rc_state_t *s=&h->controls;
    if (home_tts_controls()) { listen_key(h,key,gesture,released); return true; }
    rc_action_t a=s->input.keys[key-2][gesture];
    home_reader_interrupt();
    if (h->position_pending || h->action) return true;
    cancel_contact(h);
    if (a==RC_TOUCH) { toggle_touch(h); return true; }
    if (a==RC_CAPTURE) { native_capture(); return true; }
    if (a==RC_NONE || h->display_failed) return true;
    if (a==RC_BACK || h->show_entry || h->annotation.mode!=AN_NONE) h->action=BACK;
    else if (a==RC_LIGHT) {
        if (!native_light_toggle()) native_notice(TR("前光不可用","Frontlight unavailable"));
    } else if (a==RC_RETURN) leave_reader(h,DASHBOARD);
    else if (s->panel!=RC_BODY) {
        if ((a==RC_NEXT || a==RC_PREVIOUS) && (s->panel==RC_TOC || s->panel==RC_MARKS ||
            s->panel==RC_MARK_EDIT || s->panel==RC_HL || s->panel==RC_HL_EDIT))
            h->action=CONTROL-(a==RC_NEXT?RC_PAGE_DOWN:RC_PAGE_UP);
        else h->action=BACK;
    } else if (a==RC_PREVIOUS || a==RC_NEXT) h->action=a==RC_NEXT?NEXT:PREV;
    else if (a==RC_CHAPTER_UP || a==RC_CHAPTER_DOWN) h->action=CONTROL-(a==RC_CHAPTER_UP?RC_PREV_CH:RC_NEXT_CH);
    else h->action=CONTROL-(int)a;
    return true;
}
static rc_action_t reader_hit(home_t *h,point_t p) {
    if (h->controls.panel==RC_FONTS || h->controls.panel==RC_WEIGHT)
        return reader_fonts_hit(p.x,p.y,h->controls.panel==RC_WEIGHT);
    if (h->controls.panel==RC_CHROME) {
        int a=chrome_hit(p.x,p.y);
        return a==CH_NONE?RC_NONE:(rc_action_t)(RC_CHROME_ACTION+a);
    }
    if (h->controls.panel!=RC_BODY) {
        rc_action_t a=rc_hit_state(&h->controls,p.x,p.y);
        if (h->controls.panel==RC_TOC && a>=RC_ROW && a<RC_ROW+RC_TOC_ROWS) {
            unsigned row=a-RC_ROW;
            size_t entry;
            if (!re_toc_view_window(&h->toc,h->controls.first+row,&entry,1,chapter_level)) return RC_NONE;
            if (p.x<100+rc_indent(chapter_level(entry)) &&
                re_toc_view_has_children(&h->toc,entry,chapter_level)) return RC_FOLD+row;
        }
        return a;
    }
    mogo_body_t body=chrome_body(&h->typography.current.bars);
    if (h->controls.prefs.mode==RC_CUSTOM) {
        if (p.y<body.top && !h->typography.current.bars.visible[0]) p.y=body.top;
        if (p.y>=body.bottom && (!h->typography.current.bars.visible[1] || p.y<body.bottom+9)) p.y=body.bottom-1;
    }
    return rc_body_tap(&h->controls.prefs,body,p.x,p.y);
}
static bool replay_body(home_t *h) {
    return home_reader_active() && !listen_ui.active && !home_reader_locked() && !h->display_failed && !h->failed &&
        !h->position_pending && !h->action && !h->show_entry && !h->selection.active && !h->engine.note_open &&
        h->controls.panel==RC_BODY && !h->controls.timer.active && h->annotation.mode==AN_NONE;
}
int home_turn_intent(point_t first,point_t last,bool moved) {
    home_t *h=home();
    if (!replay_body(h) || first.y<32) return 0;
    rc_action_t action=moved?rc_body_swipe(chrome_body(&h->typography.current.bars),
                                           first.x,first.y,last.x,last.y):reader_hit(h,first);
    if (!moved && action!=reader_hit(h,last)) return 0;
    if (!moved && h->engine.valid) {
        mogo_type_t type=book_type(h);
        if (reader_engine_return_hit(&h->engine,first.x,first.y) ||
            reader_engine_return_hit(&h->engine,last.x,last.y) ||
            reader_engine_link_hit(&h->engine,&type,first.x,first.y) ||
            reader_engine_link_hit(&h->engine,&type,last.x,last.y)) return 0;
    }
    return action==RC_NEXT?1:action==RC_PREVIOUS?-1:0;
}
bool home_replay_turn(int direction) {
    home_t *h=home();
    if (!replay_body(h) || (direction!=1 && direction!=-1)) return false;
    reading_progress_t *p=&h->book->progress;
    if (h->engine.valid) {
        if (direction>0 ? !reader_engine_has_next(&h->engine) : !reader_engine_has_prev(&h->engine)) return false;
    } else if (direction>0 ? !h->page.more : !p->depth) return false;
    h->action=direction>0?NEXT:PREV;
    h->replay_turn=true;
    return true;
}
bool home_gesture_capture(point_t p) {
    home_t *h=home();
    if (!h || h->paused || h->position_pending || h->action || h->display_failed || home_reader_locked())
        return false;
    if (h->view!=READING || h->show_entry) return false;
    annotation_ui_t *a=&h->annotation;
    if (a->mode==AN_ADJUST && h->selection.active) {
        const book_layout_glyph_t *left=&h->map.cells[h->selection.anchor];
        const book_layout_glyph_t *right=&h->map.cells[h->selection.focus];
        if ((abs(p.x-left->x)<=45 && abs(p.y-left->y)<=48) ||
            (abs(p.x-right->x-right->width)<=45 && abs(p.y-right->y-right->height)<=48))
            return true;
    }
    rc_state_t *s=&h->controls;
    if ((s->panel==RC_SEEK || rc_jumping(s->panel)) && reader_hit(h,p)==RC_TRACK) return true;
    if (s->panel==RC_LAYOUT || s->panel==RC_SPACING) {
        rc_action_t hit=reader_hit(h,p);
        if (hit>=RC_SLIDER_TRACK && hit<RC_SLIDER_TRACK+8) return true;
    }
    return false;
}
home_zone_t home_horizontal_zone(point_t p) {
    home_t *h=home();
    if (!h || h->paused) return HOME_ZONE_BLOCK;
    if (h->view==DASHBOARD) {
        if (h->dashboard.panel!=DASH_NORMAL) {
            if (h->dashboard.panel==DASH_WEATHER_PANEL && h->weather.editing)
                return ui_keyboard_contains(p.x,p.y,WEATHER_KEYS_TOP)?HOME_ZONE_LOCAL:HOME_ZONE_BLOCK;
            if (h->dashboard.panel==DASH_STATS || h->dashboard.panel==DASH_THEME ||
                h->dashboard.panel==DASH_WEATHER_PANEL) return HOME_ZONE_LOCAL;
            return HOME_ZONE_BLOCK;
        }
        if (p.y>=UI_NAV_TOUCH_TOP) return HOME_ZONE_LOCAL;
        int mini=app_home_grid_find_widget(&h->dashboard.grid,APP_HOME_WIDGET_MINI_LIBRARY);
        if (mini>=0 && h->deck.ready && h->deck.count>=2) {
            app_home_grid_item_t t=h->dashboard.grid.items[mini];
            unsigned c,r;
            if (t.w==2 && t.h==2 && ui_home_grid_hit_cell(p.x,p.y,&c,&r) &&
                app_home_grid_item_at_cell(&h->dashboard.grid,c,r)==mini)
                return HOME_ZONE_LOCAL;
        }
        return HOME_ZONE_ROOT;
    }
    if (library(h)) {
        if (h->shelf.panel==SH_BOOKS && !h->shelf.selecting) {
            if (p.y>=UI_NAV_TOUCH_TOP || shelf_point_on_book(&h->shelf,p.x,p.y))
                return HOME_ZONE_LOCAL;
            return HOME_ZONE_ROOT;
        }
        int ktop=shelf_keyboard_top(&h->shelf);
        if (ktop>0) return ui_keyboard_contains(p.x,p.y,ktop)?HOME_ZONE_LOCAL:HOME_ZONE_BLOCK;
        if (h->shelf.panel==SH_FOLDERS || h->shelf.panel==SH_INITIALS ||
            h->shelf.panel==SH_DETAIL || h->shelf.panel==SH_CONFIRM)
            return HOME_ZONE_BLOCK;
        return HOME_ZONE_LOCAL;
    }
    if (h->view==SHELF && h->files) {
        if (h->hub) return p.y>=UI_NAV_TOUCH_TOP?HOME_ZONE_LOCAL:HOME_ZONE_ROOT;
        if (h->fm.delete_confirm) return HOME_ZONE_BLOCK;
        int ktop=fm_keyboard_top(&h->fm);
        if (ktop>0) return ui_keyboard_contains(p.x,p.y,ktop)?HOME_ZONE_LOCAL:HOME_ZONE_BLOCK;
        return HOME_ZONE_LOCAL;
    }
    return HOME_ZONE_LOCAL;
}
bool home_edge_back(void) {
    home_t *h=home();
    if (home_tts_controls()) { listen_back(h); return true; }
    if (!h || h->paused || h->position_pending || home_reader_locked()) return false;
    cancel_contact(h);
    if (h->view==DASHBOARD) {
        if (h->dashboard.panel==DASH_NORMAL) return false;
        h->action=BACK;
        return true;
    }
    if (library(h)) {
        if (shelf_at_root(&h->shelf)) return false;
        h->action=BACK;
        return true;
    }
    if (h->view==SHELF && h->files) {
        if (h->hub) return false;
        h->action=BACK;
        return true;
    }
    if (h->view==READING || h->view==PHOTOS || h->view==READ_SYNC) {
        h->action=BACK;
        return true;
    }
    return false;
}
void home_touch(touch_event_t event,point_t p) {
    home_t *h=home();
    if (!h || h->paused) return;
    rc_state_t *s=&h->controls;
    if (home_reader_locked() && event!=N_CANCEL) return;
    if (listen_touch(h,event,p)) return;
    if (event==N_CANCEL || (unsigned)p.x>=WIDTH || (unsigned)p.y>=HEIGHT) {
        cancel_contact(h);
        return;
    }
    if (event==N_DOWN) {
        reader_engine_discard_art(&h->reopen.art);
        cancel_contact(h);
        if (h->position_pending || h->action || h->display_failed) return;
        h->start=p; h->pressed=true; h->moved=false;
        if (h->view==DASHBOARD) {
            if (h->weather.editing) {
                h->weather.repeated=false;
                ui_keyboard_hold_start(p.x,p.y,WEATHER_KEYS_TOP,native_ms());
                return;
            }
            /* Hit-test on release. A separate pressed frame blocks the tap
             * behind a full panel update on this synchronous display. */
            return;
        }
        annotation_ui_t *a=&h->annotation;
        if (s->panel==RC_TYPOGRAPHY && h->view==READING) {
            h->typography.repeated=false;
            if (h->typography.panel==TYPE_NAME) ui_keyboard_hold_start(p.x,p.y,TYPE_KEY_TOP,native_ms());
            return;
        }
        int sk_top=library(h)?shelf_keyboard_top(&h->shelf):0;
        int fk_top=(h->view==SHELF && h->files && !h->hub)?fm_keyboard_top(&h->fm):0;
        if (a->mode==AN_EDITOR || sk_top>0 || fk_top>0) {
            int ktop=a->mode==AN_EDITOR?NOTE_TOP:sk_top>0?sk_top:fk_top;
            a->repeated=h->shelf.repeated=h->fm.repeated=false;
            ui_keyboard_hold_start(p.x,p.y,ktop,native_ms());
            return;
        }
        if (a->mode==AN_ADJUST && h->selection.active) {
            reader_selection_t *sel=&h->selection;
            const book_layout_glyph_t *left=&h->map.cells[sel->anchor],*right=&h->map.cells[sel->focus];
            if (abs(p.x-left->x)<=45 && abs(p.y-left->y)<=48) {
                size_t i=sel->anchor; sel->anchor=sel->focus; sel->focus=i;
            } else if (abs(p.x-right->x-right->width)>45 || abs(p.y-right->y-right->height)>48) return;
            h->drag_selection.lo=sel->anchor<sel->focus?sel->anchor:sel->focus;
            h->drag_selection.hi=sel->anchor+sel->focus-h->drag_selection.lo;
            sel->extend_word=false;
            h->selecting=sel->dragging=true;
            return;
        }
        if (h->view==READING && !h->show_entry) {
            if ((s->panel==RC_SEEK || rc_jumping(s->panel)) && reader_hit(h,p)==RC_TRACK)
                rc_drag(s,p.x,true);
            else if (s->panel==RC_LAYOUT || s->panel==RC_SPACING) {
                rc_action_t a=reader_hit(h,p);
                if (a>=RC_SLIDER_TRACK && a<RC_SLIDER_TRACK+8) {
                    s->slider_drag=(uint8_t)(a-RC_SLIDER_TRACK+1);
                    rc_drag(s,p.x,true);
                }
            }
        }
        return;
    }
    if (!h->pressed) return;
    if (s->dragging) {
        if (event==N_MOVE || event==N_UP) rc_drag(s,p.x,false);
        if (event==N_UP) {
            uint8_t slider=s->slider_drag;
            int val=s->slider_val;
            native_slider_stop();
            rc_cancel_drag(s);
            h->pressed=false;
            if (slider) {
                s->slider_val=val;
                h->action=CONTROL-(int)(RC_SLIDER_TRACK+slider-1);
            } else if (rc_jumping(s->panel)) h->dirty=true;
            else h->action=SEEK;
        }
        return;
    }
    int dx=p.x-h->start.x,dy=p.y-h->start.y;
    if (dx*dx+dy*dy>RC_SLOP*RC_SLOP) h->moved=true;
    annotation_ui_t *a=&h->annotation;
    if (h->view==READING && s->panel==RC_TYPOGRAPHY) {
        bool naming=h->typography.panel==TYPE_NAME;
        if (naming && h->moved && ui_keyboard_release()) h->dirty=true;
        if (event==N_UP) {
            h->pressed=false;
            if (naming && ui_keyboard_release()) h->dirty=true;
            if (!h->moved && !h->typography.repeated && !h->display_failed) h->action=p.y*WIDTH+p.x;
            else if (naming && h->start.y>=TYPE_KEY_TOP && abs(dx)>120 && abs(dx)>abs(dy) &&
                     ui_keyboard_page(dx<0?1:-1)) h->dirty=true;
        }
        return;
    }
    if (h->view==DASHBOARD && !h->weather.editing) {
        if (event==N_HOLD && !h->moved && h->dashboard.panel==DASH_NORMAL &&
            h->start.y>=UI_HOME_GRID_TOP && h->start.y<UI_NAV_TOP) {
            h->pressed=false; h->action=DETAILS;
        } else if (event==N_UP) {
            h->pressed=false;
            if (!h->moved && !h->display_failed) h->action=p.y*WIDTH+p.x;
            else if (abs(dx)>65 && abs(dx)>abs(dy)) h->action=dx<0?NEXT:PREV;
            else h->dirty=true;
        }
        return;
    }
    if (library(h) && event==N_HOLD && !h->moved &&
        ((h->shelf.panel==SH_BOOKS && !h->shelf.selecting && h->start.y>=192 && h->start.y<1016) ||
         (h->shelf.panel==SH_CAT_BOOKS && h->start.y>=380 && h->start.y<1004))) {
        h->pressed=false; h->action=DETAILS;
        return;
    }
    if (h->view==SHELF && h->files && !h->hub && event==N_HOLD && !h->moved &&
        h->fm.view==FM_LIST && h->start.y>=215 && h->start.y<1000) {
        h->pressed=false; h->action=DETAILS;
        return;
    }
    int sk_top=library(h)?shelf_keyboard_top(&h->shelf):0;
    int fk_top=(h->view==SHELF && h->files && !h->hub)?fm_keyboard_top(&h->fm):0;
    if (a->mode==AN_EDITOR || sk_top>0 || fk_top>0 || h->weather.editing) {
        int ktop=h->weather.editing?WEATHER_KEYS_TOP:a->mode==AN_EDITOR?NOTE_TOP:sk_top>0?sk_top:fk_top;
        if (h->moved && ui_keyboard_release()) h->dirty=true;
        if (event==N_UP) {
            h->pressed=false;
            if (ui_keyboard_release()) h->dirty=true;
            bool rep=h->weather.editing?h->weather.repeated:
                (a->mode==AN_EDITOR?a->repeated:sk_top>0?h->shelf.repeated:h->fm.repeated);
            if (!h->moved && !rep) h->action=p.y*WIDTH+p.x;
            else if (h->start.y>=ktop && abs(dx)>120 && abs(dx)>abs(dy) &&
                     ui_keyboard_page(dx<0?1:-1)) h->dirty=true;
        }
        return;
    }
    if (event==N_HOLD && !h->selecting && a->mode==AN_NONE && h->view==READING &&
        !h->show_entry && s->panel==RC_BODY && !h->moved) {
        if (!begin_selection(h,p)) { h->pressed=false; return; }
        if (a->mode==AN_EXISTING) {
            /* Opening the menu changes the input scope. Its cancellation of
             * this contact must not cancel the already completed selection. */
            h->pressed=false;
            h->dirty=true;
            return;
        }
        h->selecting=true;
        h->drag_selection.pending=true;
        return;
    }
    if (h->selecting) {
        if (h->selection.dragging &&
            reader_selection_move(&h->selection,h->map.utf8,h->map.len,h->map.cells,h->map.count,p.x,p.y))
            h->drag_selection.pending=true;
        if (event==N_UP) {
            h->selecting=h->pressed=h->selection.dragging=false;
            if (a->mode==AN_ADJUST && h->moved) h->action=ANNOTATE;
            else if (a->mode==AN_ADJUST) an_reset(a,&h->selection);
            else if (a->mode==AN_NONE) {
                a->mode=AN_NEW;
                h->drag_selection.show_menu=h->drag_selection.damage.w && !h->dirty;
            }
            h->dirty=true;
        }
        return;
    }
    if (a->mode!=AN_NONE) {
        if (event==N_UP) {
            h->pressed=false;
            if (!h->moved && !h->display_failed) h->action=p.y*WIDTH+p.x;
        }
        return;
    }
    if (event!=N_UP) return;
    h->pressed=false;
    if (h->view==READING && !h->show_entry && !h->engine.note_open) {
        if (!h->moved && s->panel==RC_BODY && h->engine.valid) {
            if (reader_engine_return_hit(&h->engine,h->start.x,h->start.y) &&
                reader_engine_return_hit(&h->engine,p.x,p.y)) {
                checkpoint_t *r=h->settings.books;
                mogo_type_t type=book_type(h);
                mogo_position_t dest=r->pos;
                storage_lock();
                bool ok=storage_card_io_available() && storage_session_valid(STORAGE_SD,h->session) &&
                        reading_same_source(h->book) &&
                        reader_engine_return_back(&h->engine,r->path,&h->src,&type,&h->typography.current,&dest);
                storage_unlock();
                reader_event("return_link",ok,0,0);
                if (ok) { r->pos=dest; h->position_pending=true; h->dirty=true; }
                return;
            }
            mogo_type_t type=book_type(h);
            mogo_position_t jpos={0};
            storage_lock();
            reader_engine_link_t lr=storage_card_io_available() && storage_session_valid(STORAGE_SD,h->session) &&
                reading_same_source(h->book)
                ? reader_engine_tap_link(&h->engine,h->settings.books->path,&h->src,p.x,p.y,&type,&h->typography.current,&jpos)
                : RE_ENGINE_LINK_NONE;
            storage_unlock();
            if (lr!=RE_ENGINE_LINK_NONE) reader_event("link",lr,0,0);
            if (lr==RE_ENGINE_LINK_NOTE_OPENED) { h->dirty=true; return; }
            if (lr==RE_ENGINE_LINK_JUMPED) { jump(h,jpos); return; }
            if (lr==RE_ENGINE_LINK_EXTERNAL) { native_notice(TR("不支持打开外部链接","External links not supported")); return; }
        }
        rc_action_t a=RC_NONE;
        if (!h->moved) {
            a=reader_hit(h,h->start);
            if (a!=reader_hit(h,p)) {
                reader_event("different_hit",a,0,0);
                return;
            }
        } else if (s->panel==RC_BODY) a=rc_body_swipe(chrome_body(&h->typography.current.bars),h->start.x,h->start.y,p.x,p.y);
        else if (s->panel==RC_TITLE_STYLE) {
            if (abs(dy)>=108 && abs(dy)>=abs(dx)) a=dy<0?RC_PAGE_DOWN:RC_PAGE_UP;
        } else if (s->panel==RC_FONTS) {
            int delta=abs(dy)>abs(dx)?dy:dx;
            if (abs(delta)>=RC_SWIPE) a=delta<0?RC_PAGE_DOWN:RC_PAGE_UP;
        } else if (s->panel==RC_SETTINGS || s->panel==RC_PAGE_SETTINGS || s->panel==RC_REFRESH_SETTINGS) {
            if (abs(dx)>=RC_SWIPE && abs(dx)>=abs(dy)) {
                int cur=s->panel==RC_SETTINGS?0:s->panel==RC_PAGE_SETTINGS?1:2;
                int next=cur+(dx<0?1:-1);
                if (next>=0 && next<3) a=(rc_action_t)(RC_ROW+next);
            }
        } else if (s->panel==RC_PAPER && h->start.y>=794) {
            int delta=abs(dx)>=abs(dy)?dx:dy;
            if (abs(delta)>=RC_SWIPE) a=delta<0?RC_BG_NEXT:RC_BG_PREV;
        } else if (s->panel==RC_TOC || s->panel==RC_MARKS || s->panel==RC_MARK_EDIT || s->panel==RC_HL || s->panel==RC_HL_EDIT) {
            if (abs(dy)>=120 && abs(dy)>=abs(dx)) a=dy<0?RC_PAGE_DOWN:RC_PAGE_UP;
            else if (abs(dx)>=120) a=dx<0?(s->panel==RC_TOC?RC_LIST_MARKS:RC_LIST_HL):
                (s->panel==RC_HL?RC_LIST_MARKS:RC_CONTENTS);
        }
        reader_event(a==RC_NONE?(h->moved?"no_swipe":"no_hit"):
                     a==RC_PREVIOUS || a==RC_NEXT?"turn_hit":"other_action",a,s->panel,h->moved);
        if (a==RC_CAPTURE) native_capture();
        else if (a!=RC_NONE && a!=RC_TRACK) h->action=CONTROL-(int)a;
    } else if (abs(dx)>65 && abs(dx)>abs(dy)) h->action=dx<0?NEXT:PREV;
    else if (!h->moved && (p.y>=60 || h->view==PHOTOS || h->engine.note_open || h->show_entry)) h->action=p.y*WIDTH+p.x;
}
void home_trim_cache(void) {
    home_t *h=home();
    if (!h) return;
    discard_shelf_cache(h);
    discard_reopen(h);
    theme_header_clear(&h->headers);
    h->hub_warm=(hub_warm_t){0};
    fonts_trim_masks();
    fonts_trim_index();
    // Evict speculative pages and decoded images. Keep reading and journal state.
    for (unsigned i=0;i<sizeof h->shelf.store.covers/sizeof(shelf_cover_t);i++) {
        shelf_cover_t *slot=h->shelf.store.covers+i;
        mogo_free(slot->pixels);
        *slot=(shelf_cover_t){0};
    }
    if (h->view!=READING) reader_bg_release_cache(&h->reader_bg);
    reader_engine_drop_preview(&h->engine);
    reader_engine_clear_images(&h->engine);
    if (h->view!=DASHBOARD) {
        dash_books_release(&h->deck);
        weather_release_art(&h->weather.service.view);
    }
}
pref_widgets_t home_widgets(void) {
    if (!home()) return (pref_widgets_t){0};
    const dashboard_t *d=&home()->dashboard;
    const dashboard_record_t *s=&d->prefs;
    return (pref_widgets_t){.count=d->grid.count,.choice={0,s->border,s->reading,s->chart,s->recent,s->hide_streak}};
}
bool home_set_widget(unsigned row,unsigned option) {
    home_t *h=home();
    if (!h || h->dashboard.panel!=DASH_NORMAL || !row || row>=PREF_WIDGET_COUNT ||
        option>=(row<PREF_WIDGET_RECENT?3:2)) return false;
    dashboard_record_t next=h->dashboard.prefs;
    uint8_t *fields[]={NULL,&next.border,&next.reading,&next.chart,&next.recent,&next.hide_streak};
    if (*fields[row]==option) return true;
    *fields[row]=option;
    if (!save_dashboard(&next)) return false;
    h->dashboard.prefs=next;
    if (row==PREF_WIDGET_RECENT) dash_books_release(&h->deck);
    h->dirty=true;
    return true;
}
bool home_apply_preset(unsigned preset) {
    home_t *h=home();
    if (!h || h->dashboard.panel!=DASH_NORMAL || preset>=APP_HOME_PRESET_COUNT) return false;
    dashboard_t next=h->dashboard;
    app_home_grid_preset(preset,&next.grid);
    if (!app_home_grid_encode(&next.grid,next.prefs.layout) || !save_dashboard(&next.prefs)) return false;
    h->dashboard=next;
    dash_books_release(&h->deck);
    h->dirty=true;
    return true;
}
bool home_customize(void) {
    home_t *h=home();
    if (!h || (h->view!=DASHBOARD && h->view!=SHELF) || h->dashboard.panel!=DASH_NORMAL) return false;
    native_open(N_HOME_VIEW);
    home_select_tab(0);
    dashboard_edit(&h->dashboard,0,0);
    h->from_settings=true;
    return true;
}
bool home_open_components(void) {
    home_t *h=home();
    if (!h || (h->view!=DASHBOARD && h->view!=SHELF) || h->dashboard.panel!=DASH_NORMAL) return false;
    native_open(N_HOME_VIEW);
    home_select_tab(0);
    h->dashboard.panel=DASH_APPEAR;
    h->dashboard.selected=-1;
    h->dashboard.failed=false;
    h->from_settings=true;
    h->dirty=true;
    return true;
}
bool home_returning_settings(void) { return home() && home()->from_settings; }
void home_settings_art(mogo_canvas_t *c) {
    if (home()) {
        theme_tick(&home()->themes,today());
        draw_header(home(),c,3,160,0);
    }
}
void home_nav_draw(mogo_canvas_t *c,unsigned tab) {
    nav_art(c,home_nav_style(),tab,home()?home()->themes.service.menu.pixels:NULL);
}
unsigned home_nav_style(void) { return home()?home()->nav_style:0; }
void home_select_tab(int tab) {
    home_t *h=home();
    if (!h || h->paused || h->view==READING || h->view==PHOTOS || h->view==READ_SYNC || (unsigned)tab>3) return;
    h->partial_frame=false;
    tab_selected(tab);
    h->background_pending=false;
    /* A resumed or queued shelf tab may still be waiting for scan().
     * Keep the parked catalog until the shelf actually owns it again. */
    if (tab!=1 && library(h) && !h->scan) {
        discard_shelf_cache(h);
        h->shelf_cache=shelf_cache_take(&h->shelf);
        h->shelf_probed=h->shelf_cache!=NULL;
        shelf_cache_park_store(h->shelf_cache,&h->shelf.store,h->settings.books);
    }
    if (tab==3) { native_open(N_SETTINGS); return; }
    if (!tab) {
        if (!h->shelf_cache) h->shelf_probed=false;
        h->view=DASHBOARD;
        shelf_store_release(&h->shelf.store);
    } else {
        h->files=h->hub=tab==2;
        strcpy(h->folder,h->files?STORAGE_SD_ROOT:BOOK_ROOT);
        h->view=SHELF;
        h->first=0;
        h->scan=true;
    }
    h->dirty=true;
}
void home_navigate(bool dashboard_requested) {
    home_t *h=home();
    if (!h || h->paused) return;
    cancel_contact(h);
    h->action=dashboard_requested?HOME:BACK;
}
void home_layout_invalidate(void) { home_t *h=home(); if (h) h->scan=true; }
bool home_pause_begin(void) {
    font_prefetch_cancel();
    home_t *h=home();
    if (h && !h->paused) {
        listen_close(h);
        flush_format(h);
        reader_engine_discard_art(&h->reopen.art);
        uint32_t t0=tab_sub_start();
        h->controls.timer=(rc_timer_t){0};
        reading_tick(h->book,native_ms(),false,false);
        h->showing_dashboard=false;
        h->background_pending=false;
        h->paused=true; cancel_contact(h);
        if (h->controls.panel==RC_FONTS) {
            fonts_close_list();
            h->controls.panel=RC_LAYOUT;
        }
        if (h->controls.panel==RC_PAPER) {
            reader_bg_sheet_close(&h->reader_bg);
            h->controls.panel=RC_PAGE_SETTINGS;
        }
        weather_cancel(&h->weather.service);
        if (h->themes.pending) h->themes.service.status=WX_IDLE;
        h->themes.pending=false;
        theme_cancel(&h->themes.service);
        if (h->view==READ_SYNC) sync_screen_close(&h->sync);
        if (h->show_entry) reader_selection_cancel(&h->selection);
        h->show_entry=false; h->action=0; h->replay_turn=h->admit_turn=false;
        tab_sub_stop(PAUSE,t0);
        return true;
    }
    return false;
}
void home_pause_finish(void) {
    home_t *h=home();
    if (!h || !h->paused) return;
    uint32_t t0=tab_sub_start();
    finish_close(h);
    collect_journal(h,true);
    retry_checkpoint(h,true);
    checkpoint(h);
    save(h);
    tab_sub_stop(PAUSE,t0);
}
void home_pause(void) {
    if (home_pause_begin()) home_pause_finish();
}
void home_resume(void) {
    home_t *h=home();
    if (h) { reader_pages_clear(&h->pages); h->paused=false; h->partial_frame=false; h->scan=true; h->dirty=true; }
}
void home_keyboard_redraw(void) {
    home_t *h=home();
    if (h && !h->paused && home_touch_scope().keys_top) h->dirty=true;
}
bool home_frame_ready(void) {
    home_t *h=home();
    return h && h->view!=READ_SYNC && h->submitted && !h->display_failed && !h->paused && !h->dirty &&
           !h->scan && !h->pressed && !h->action && !h->position_pending;
}
static bool pipe_blit(const mogo_canvas_t *c,mogo_rect_t r) {
    if (!c || !c->bits || c->rotation) return false;
    uint8_t *strip=native_slider_buffer(r);
    if (!strip) return false;
    const int pitch=MOGO_HEIGHT/2;
    for (int y=0;y<r.h;y++) {
        int py=r.y+y;
        unsigned shift=(unsigned)(py&1)*4u;
        const uint8_t *col=c->bits+(size_t)r.x*pitch+(py>>1);
        uint8_t *dst=strip+(size_t)y*r.w;
        for (int x=0;x<r.w;x++)
            dst[x]=(uint8_t)(((col[(size_t)x*pitch]>>shift)&15u)*17u);
    }
    return native_slider_send(r);
}
/* Include both old and new endpoints, their handles and every intervening
 * cell. Round to complete GRAY4 pairs so restoring a strip preserves its edges. */
static mogo_rect_t selection_patch(const mogo_page_map_t *m,size_t from,size_t to) {
    if (from>to) { size_t swap=from; from=to; to=swap; }
    mogo_rect_t r={0};
    for (size_t i=from;i<=to;i++) {
        book_layout_glyph_t g=m->cells[i];
        r=rect_union(r,(mogo_rect_t){g.x,g.y,g.width,g.height});
    }
    int right=r.x+r.w+14,bottom=(r.y+r.h+15)&~1;
    r.x=r.x>14?r.x-14:0;
    r.y=r.y>14?(r.y-14)&~1:0;
    r.w=(right<WIDTH?right:WIDTH)-r.x;
    r.h=(bottom<HEIGHT?bottom:HEIGHT)-r.y;
    return r;
}
static bool preview_selection(home_t *h) {
    reader_selection_t *s=&h->selection;
    size_t lo=s->anchor<s->focus?s->anchor:s->focus,hi=s->anchor+s->focus-lo;
    if (h->c.rotation || h->c.dirty.w || hi>=h->map.count) return false;
    mogo_rect_t r={0};
    if (!h->drag_selection.damage.w && h->annotation.mode!=AN_ADJUST) {
        if (!h->prior_frame && mogo_available()>MOGO_PIXELS) h->prior_frame=mogo_alloc(MOGO_PIXELS/2);
        if (!h->prior_frame) return false;
        memcpy(h->prior_frame,h->c.bits,MOGO_PIXELS/2);
        r=selection_patch(&h->map,lo,hi);
    } else {
        if (!h->prior_frame) return false;
        if (lo!=h->drag_selection.lo) r=selection_patch(&h->map,lo,h->drag_selection.lo);
        if (hi!=h->drag_selection.hi) r=rect_union(r,selection_patch(&h->map,hi,h->drag_selection.hi));
        if (!r.w) return true;
    }
    if (r.w<=0 || r.h<=0) return false;
    for (int x=r.x;x<r.x+r.w;x++) {
        size_t off=(x*HEIGHT+r.y)/2;
        memcpy(h->c.bits+off,h->prior_frame+off,r.h/2);
    }
    mogo_canvas_t patch=h->c;
    h->drag_selection.bounds=an_draw_range((painter_t){&patch,glyph},s,&h->map,
        h->settings.dark,h->engine.valid && h->engine.vertical,r);
    h->drag_selection.lo=lo;
    h->drag_selection.hi=hi;
    h->drag_selection.damage=rect_union(h->drag_selection.damage,r);
    /* Use the slider's longer DU pulses for solid fills and reversals.
     * Split page-sized jumps to fit the shared L8 window. */
    while (r.h>0) {
        mogo_rect_t strip=r;
        if (strip.h>HEIGHT/2) strip.h=HEIGHT/2;
        if (!pipe_blit(&patch,strip)) return false;
        r.y+=strip.h;
        r.h-=strip.h;
    }
    /* Keep only ranges actually published to DU, including a reversal
     * across the anchor. The menu may outlive several normal paints. */
    annotation_ui_t *a=&h->annotation;
    if (!a->preview_end || lo<a->preview_start) a->preview_start=lo;
    if (hi+1>a->preview_end) a->preview_end=hi+1;
    return true;
}
/* Keep the DU selection on the glass. A lift can land ahead of the last
 * throttled preview. Send that delta before drawing just the menu. */
static bool finish_selection_preview(home_t *h) {
    if (h->annotation.mode!=AN_NEW || !h->selection.active || h->c.dirty.w ||
        h->display_failed || h->position_pending || h->view!=READING) return false;
    if (h->drag_selection.pending && !preview_selection(h)) return false;
    mogo_canvas_t patch=h->c;
    an_draw_menu((painter_t){&patch,glyph},&h->annotation,&h->selection,&h->map,
                 &h->highlights,h->drag_selection.bounds,h->language_en);
    /* Include the menu in error recovery even if the canvas comparison
     * finds it already drawn. Restore grayscale on the next regular paint. */
    h->drag_selection.damage=rect_union(h->drag_selection.damage,patch.dirty);
    if (!pipe_blit(&patch,patch.dirty)) return false;
    native_slider_stop();
    /* Publish the new hit targets now, before the next tap is queued. */
    native_input_frame(true,false);
    h->du_restore=h->drag_selection.damage;
    memset(&h->drag_selection,0,sizeof h->drag_selection);
    return true;
}
static bool reader_slider_pipe_preview(home_t *h) {
    rc_state_t *s=&h->controls;
    if (h->c.rotation) return false;
    mogo_rect_t rects[3];
    unsigned n=rc_preview_rects(s,rects);
    if (!n) return false;
    if (s->slider_drag) rc_slider_preview(&h->c,s->slider_drag-1,s->slider_val,h->language_en,glyph);
    else if (rc_jumping(s->panel)) {
        rc_view_t view={0};
        jump_preview(h,&view);
        rc_jump_drag_preview(&h->c,s,&view,glyph);
    } else rc_preview(&h->c,s->percent,glyph);
    for (unsigned i=0;i<n;i++) {
        if (!pipe_blit(&h->c,rects[i])) {
            if (i) native_slider_stop();
            return false;
        }
    }
    return true;
}
void home_process(void) {
    home_t *h=home();
    if (!h || h->paused) return;
    if (h->reopen.art && (h->view!=DASHBOARD || h->action || !h->available ||
        mogo_available()<2u*1024*1024)) reader_engine_discard_art(&h->reopen.art);
    if (h->view==READING) reserve_reader_space(h);
    collect_journal(h,false);
    if (h->language_en!=(!strcmp(epd_locale_get(),"en_us"))) h->dirty=true;
    if (h->view==READ_SYNC && !h->pressed && !h->action) {
        bool updating=h->sync.view.phase==SYNC_RUNNING;
        if (sync_screen_tick(&h->sync,native_ms())) {
            if (updating && h->sync.view.phase==SYNC_RUNNING && !h->dirty && !h->scan &&
                !h->display_failed && !h->c.dirty.w) {
                sync_screen_progress(&h->c,&h->sync.view,h->language_en);
                submit(h);
            } else h->dirty=true;
            reading_sync_resume();
        }
    }
    if (h->view==READ_SYNC && (h->sync.active || h->sync.view.progress.updated)) h->reload_recent=true;
    if (h->reload_recent && !reading_sync_busy() && h->view!=READ_SYNC) {
        h->reload_recent=false;
        if (storage_session_valid(STORAGE_SD,h->sync.card) && storage_card_io_available()) {
            bool changed=false;
            storage_lock();
            for (int i=0;i<RECENT;i++) {
                checkpoint_t *r=h->settings.books+i;
                if (!reading_valid_path(r->path,BOOK_ROOT)) continue;
                reading_state_t *book=reading_state_open(r->path,PRIVATE_ROOT,STORAGE_SD_ROOT,h->sync.card);
                if (book && !book->progress_error && book->has_progress &&
                    memcmp(&book->progress.pos,&r->pos,sizeof r->pos)) {
                    r->pos=book->progress.pos;
                    changed=true;
                }
                reading_state_release(book);
            }
            storage_unlock();
            if (changed) { h->unsaved=true; save(h); h->scan=true; }
        }
    }
    if (h->view==PHOTOS && h->photos.paths && !gallery_current(&h->photos)) {
        cancel_contact(h);
        gallery_close(&h->photos);
        h->view=SHELF; h->scan=true; h->action=0;
    }
    if (h->session!=storage_card_session() || h->revision!=storage_revision() ||
        h->available!=storage_card_io_available()) {
        discard_shelf_cache(h);
        h->counts_volume=0;
        h->refresh_counts=false;
        if (h->session!=storage_card_session() || !storage_card_io_available()) {
            discard_reopen(h);
            h->primed_recent=false;
        }
        if (!storage_session_preserved(STORAGE_SD,h->session)) {
            if (h->view==READ_SYNC) { sync_screen_close(&h->sync); h->view=SHELF; }
            if (h->files) h->hub=true;
            fm_release(&h->fm);
            book_wallpaper_clear(&h->cover);
            wall_art_release(&h->art);
            memset(&h->last,0,sizeof h->last);
            collect_journal(h,true);
            journal_release(&h->journal.store);
            if (h->dashboard.panel==DASH_STATS) h->dashboard.panel=DASH_NORMAL;
            h->cover_checked=false;
            h->wall_deferred=false;
            strcpy(h->folder,h->files?STORAGE_SD_ROOT:BOOK_ROOT);
            shelf_cancel(&h->shelf);
            shelf_store_release(&h->shelf.store);
            shelf_settings_t prefs=h->shelf.prefs;
            memset(&h->shelf,0,sizeof h->shelf);
            h->shelf.prefs=prefs;
        }
        cancel_contact(h); h->scan=true; h->action=0; h->first=0;
        h->replay_turn=h->admit_turn=false;
        if (h->view==READING && !storage_session_preserved(STORAGE_SD,h->session)) {
            if (h->book && h->position_pending) h->settings.books->pos=h->book->progress.pos;
            close_book(h);
            h->opening=h->backward=h->remember=false;
            h->show_entry=false; h->selecting=false; h->view=SHELF;
            h->position_pending=false; h->controls.panel=RC_BODY;
        }
    }
    if (h->scan) scan(h);
    listen_tick(h);
    rc_state_t *s=&h->controls;
    if (!h->pressed && !h->position_pending && !h->action) {
        uint32_t bg_t0=tab_stall_start();
        if ((h->view!=READING || h->themes.service.job) && theme_tick(&h->themes,today()) &&
            h->view!=READING) h->dirty=true;
        bool weather_visible=h->view==DASHBOARD &&
                             (h->dashboard.panel==DASH_NORMAL || (h->dashboard.panel==DASH_WEATHER_PANEL && !h->weather.cities)) &&
                             app_home_grid_find_widget(&h->dashboard.grid,APP_HOME_WIDGET_WEATHER)>=0;
        if (weather_poll(&h->weather.service,native_ms(),weather_visible) && h->view==DASHBOARD) h->dirty=true;
        if (h->retry) retry_checkpoint(h,false);
        journal_screen_t *j=&h->journal;
        if (!journal_job.copy && h->available && native_elapsed(j->attempted)>=15000 &&
            (j->store.error || j->store.write_failed ||
            (h->view==DASHBOARD && native_elapsed(j->attempted)>=60000))) {
            storage_lock();
            int32_t old=j->store.today.serial;
            bool failed=j->store.error || j->store.write_failed;
            if (j->store.write_failed) save_journal(h);
            sync_journal(h);
            if (h->view==DASHBOARD && (old!=j->store.today.serial ||
                failed!=(j->store.error || j->store.write_failed))) h->dirty=true;
            storage_unlock();
        }
        if (h->days_failed && !tts_busy() && native_elapsed(h->days_attempt)>=15000) flush_days(h);
        if (h->unsaved && native_elapsed(h->settings_attempt)>=15000) {
            save(h);
            if (!h->unsaved) h->dirty=true;
        }
        tab_stall_stop(HOME_BG,bg_t0);
    }
    if ((h->annotation.mode==AN_EDITOR || (library(h) && shelf_keyboard_top(&h->shelf)>0) ||
         (h->view==SHELF && h->files && !h->hub && fm_keyboard_top(&h->fm)>0) ||
         h->weather.editing || h->typography.panel==TYPE_NAME) && h->pressed && !h->moved &&
        ui_keyboard_hold_tick(true,h->start.x,h->start.y,native_ms())==UI_KEYBOARD_CHANGED) {
        if (h->typography.panel==TYPE_NAME) h->typography.repeated=true;
        else if (h->weather.editing) h->weather.repeated=true;
        else if (h->view==SHELF && h->files && !h->hub) h->fm.repeated=true;
        else h->annotation.repeated=h->shelf.repeated=true;
        h->dirty=true;
    }
    if (h->view==READING && h->book) {
        uint32_t now=native_ms();
        bool input=h->pressed || h->action;
        if (!input && h->highlights.pending && now-h->export_attempt>=30000) {
            h->export_attempt=now;
            storage_lock();
            hl_retry(&h->highlights,h->book);
            storage_unlock();
        }
        if (input) {
            h->last_input=now;
            s->timer.interacted=now;
        }
        if (s->timer.active && now-s->timer.interacted>=RC_UNATTENDED_MS) {
            s->timer=(rc_timer_t){0};
            native_notice(TR("30 分钟无操作，自动翻页已停止","Auto turn stopped after 30 min idle"));
        }
        bool body=s->panel==RC_BODY && !h->show_entry && !h->selection.active && !h->position_pending && h->available;
        if (rc_due(&s->timer,s->input.seconds,now,body && !input && !h->dirty && !h->failed &&
                   h->annotation.mode==AN_NONE && !h->display_failed && native_reader_clear())) {
            if (h->page.more) {
                h->action=NEXT;
                h->last_input=now;
                input=true;
            } else {
                s->timer.active=false;
                native_notice(TR("已到末页，自动翻页已停止","End of book. Auto turn stopped"));
            }
        }
        // Background changes may repaint the frame without restarting the auto-turn interval.
        // Wait 4 s after user input in body reading so minute ticks don't cut in between turns.
        if (!input && !h->dirty && !h->position_pending && !h->selection.active &&
            h->annotation.mode==AN_NONE && !h->show_entry && (s->panel==RC_BODY || s->panel==RC_CHROME) &&
            h->available && native_reader_clear() &&
            (s->panel==RC_CHROME || now-h->last_input>=4000) && !home_tts_locked() && bars_changed(h,now)) {
            status_repaint(h);
        }
        uint64_t before=h->book->progress.read_ms;
        reading_tick(h->book,now,body,input);
        uint32_t ms=(uint32_t)(h->book->progress.read_ms-before);
        if (ms) {
            h->session_ms+=ms;
            record_journal(h,h->book->progress.pos,ms,0);
        }
        if (!input && !h->position_pending && !h->dirty && !native_input_pending() &&
            now-h->last_input>=2500 && now-h->book->frame>=2500)
            checkpoint_idle(h,now);
    }
    if (h->selecting && h->drag_selection.pending && !h->dirty &&
        (!h->drag_selection.damage.w || native_elapsed(h->drag_selection.at)>=RC_PREVIEW_MS)) {
        h->drag_selection.pending=false;
        h->drag_selection.at=native_ms();
        if (h->drag_selection.fallback || !preview_selection(h)) h->dirty=true;
    }
    if (s->preview && s->dragging && !h->dirty && !h->position_pending &&
        !s->preview_fallback &&
        (!s->preview_submitted || native_elapsed(s->preview_at)>=RC_PREVIEW_MS)) {
        s->preview_at=native_ms();
        s->preview_submitted=true;
        s->preview=false;
        if (!h->c.rotation) {
            if (!reader_slider_pipe_preview(h)) s->preview_fallback=true;
        } else {
            if (s->slider_drag) rc_slider_preview(&h->c,s->slider_drag-1,s->slider_val,h->language_en,glyph);
            else if (rc_jumping(s->panel)) {
                rc_view_t view={0};
                jump_preview(h,&view);
                rc_jump_preview(&h->c,s,&view,glyph);
            } else rc_preview(&h->c,s->percent,glyph);
            submit(h);
        }
    }
    if (h->view==READING && s->panel==RC_PAPER && !h->action && !h->dirty && !h->pressed &&
        !h->display_failed && !h->paused && !h->position_pending) {
        int slot=home_paper_bg_warm();
        if (slot>=0) {
            /* Avoid repainting the book or overwriting a foreground warning. */
            if (!h->failed && !h->unsaved && !h->progress_failed && !h->retry &&
                !h->show_entry && !h->engine.note_open && !h->c.dirty.w) {
                reader_bg_t *bg=&h->reader_bg;
                const char *path=bg->paths[bg->page*READER_BG_SLOTS+slot];
                rc_paper_thumb(&h->c,slot,bg->thumbs[slot],READER_BG_THUMB_W,READER_BG_THUMB_H,
                               !strcmp(path,bg->active_path));
                h->partial_frame=true;
                submit(h);
                return;
            }
            h->dirty=true;
        }
    }
    /* A queued navigation takes priority over optional thumbnail and
     * dashboard work. Never defer an action, failed frame or reader turn. */
    if (!h->action && !h->dirty && !h->pressed && !h->display_failed &&
        (h->view==DASHBOARD || h->view==SHELF) && native_background_busy()) return;
    if (!h->action && !h->dirty && !h->pressed && !h->display_failed) {
        {
            uint32_t t0=tab_stall_start();
            if (!wallpaper_busy(h)) {
                home_wallpaper_idle();
                if (h->available && !native_background_busy()) warm_wallpaper(h,false);
            }
            tab_stall_stop(WALLPAPER,t0);
        }
        if (h->view==DASHBOARD) {
            uint32_t t0=tab_stall_start();
            dashboard_idle(h);
            tab_stall_stop(DASH_IDLE,t0);
        }
        else if (h->view==SHELF && (!library(h) || (!h->shelf.selecting && h->shelf.panel==SH_BOOKS)) &&
                 native_elapsed(h->clock_at)>=5000) {
            h->clock_at=native_ms();
            if (home_status_changed(h->status,native_status_sample())) h->background_pending=true;
        }
    }
    if (library(h) && !h->action && !h->dirty && !h->pressed && h->available &&
        !h->display_failed && !h->background_pending && !native_background_busy()) {
        uint32_t t0=tab_stall_start();
        bool warmed=shelf_warm(&h->shelf);
        tab_stall_stop(SHELF_WARM,t0);
        if (warmed) h->background_pending=true;
    }
    bool background=h->background_pending && !h->action && !h->dirty && !h->display_failed;
    if (background) {
        /* Let a quick second tab selection replace a cosmetic shelf frame.
         * The already displayed canvas remains authoritative while waiting. */
        if (library(h) && h->shelf.panel==SH_BOOKS &&
            native_elapsed(h->shelf_shown)<SHELF_SETTLE_MS) return;
        if (h->pressed || native_background_busy()) return;
        status_repaint(h);
    }
    /* The full-screen header/footer editor has no visible body preview.
     * Commit on exit or pause instead of reflowing behind it. */
    if (h->format_pending && s->panel!=RC_CHROME && !h->action && !h->pressed && !h->position_pending &&
        native_elapsed(h->format_at)>=FORMAT_IDLE_MS && native_reader_clear())
        flush_format(h);
    if (!h->action && !h->dirty) return;
    bool sheet_only=false;
    if (h->action && !h->position_pending) {
        bool clean=!h->dirty && !h->display_failed && !h->opening && !h->failed &&
            !h->unsaved && !h->retry && !h->progress_failed && h->view==READING &&
            h->last_view==READING && !h->show_entry && !h->engine.note_open;
        h->format_feedback=false;
        int action=h->action; h->action=0; on_action(h,action);
        if (h->format_pending && h->format_panel!=s->panel) flush_format(h);
        if (h->failed) h->controls.timer=(rc_timer_t){0};
        sheet_only=clean && h->format_feedback && !h->scan && h->format_panel==s->panel && s->panel!=RC_CHROME;
        if (h->scan) scan(h);
    }
    if (!h->paused && h->dirty) {
        h->background_pending=false;
        if (h->drag_selection.show_menu && finish_selection_preview(h)) {
            h->dirty=false;
        } else if (sheet_only) {
            reader_overlay(h);
            h->dirty=false;
            h->partial_frame=true;
            submit(h);
        } else paint(h,background);
        /* A slow panel transfer must not consume the user's idle window. */
        if (h->format_feedback && h->format_pending) h->format_at=native_ms();
        h->format_feedback=false;
    }
}
mogo_canvas_t *home_create(void) {
    home_t *h=mogo_calloc(1,sizeof(*h));
    if (h) {
        uint8_t *p=mogo_alloc(MOGO_PIXELS/2);
        if (mogo_canvas_init(&h->c,p,MOGO_PIXELS/2)) {
            active=h;
            strcpy(h->folder,BOOK_ROOT);
            struct stat st;
            storage_lock();
            if (!storage_record_load(DAYS_FILE,DAYS_MAGIC,1,&h->days,sizeof h->days)) {
                h->days_error=stat(DAYS_FILE,&st)==0 || (errno!=ENOENT && errno!=-ENOENT);
                h->days=(reading_days_t){0};
            }
            storage_unlock();
            bool valid=storage_record_load(RECENT_FILE,PROGRESS_MAGIC,3,&h->settings,sizeof h->settings)
                       && h->settings.size<3 && h->settings.dark<2 && h->settings.paper<=PAPER_DOTS;
            for (unsigned i=0;i<RECENT && valid;i++) {
                char *path=h->settings.books[i].path;
                if (*path && !reading_valid_path(path,STORAGE_SD_ROOT)) valid=false;
            }
            if (!valid) {
                h->settings=(settings_t){.size=1};
                reading_legacy_t *old=mogo_alloc(sizeof *old);
                if (old && reading_legacy_load(PRIVATE_ROOT,old)) {
                    h->settings.size=old->size;
                    h->settings.dark=old->dark;
                    for (unsigned i=0;i<RECENT;i++) {
                        if (!reading_valid_path(old->books[i].path,STORAGE_SD_ROOT)) continue;
                        strcpy(h->settings.books[i].path,old->books[i].path);
                        h->settings.books[i].pos=old->books[i].pos;
                    }
                }
                mogo_free(old);
            }
            wall_load(&h->art);
            theme_init(&h->themes.service,PRIVATE_ROOT "/theme-head.bin",PRIVATE_ROOT "/theme-nav.bin",
                       STORAGE_SD_ROOT "/.mogo-x7p/themes");
            weather_init(&h->weather.service,PRIVATE_ROOT "/weather.bin",STORAGE_SD_ROOT "/.mogo-x7p/weather/scenes.bin");
            uint8_t stored=0;
            if (!storage_record_load(NAV_FILE,NAV_MAGIC,1,&stored,sizeof stored) ||
                (stored&15)>=NAV_STYLES || (stored>>4)>4) stored=0;
            h->nav_style=stored&15;
            h->themes.last_bg=stored>>4;
            dashboard_record_t layout;
            dashboard_init(&h->dashboard,storage_record_load(DASH_FILE,DASH_MAGIC,1,&layout,sizeof layout)?&layout:NULL);
            shelf_settings_t style;
            if (!storage_record_load(SHELF_FILE,SHELF_MAGIC,1,&style,sizeof style) || !valid_style(style))
                style=(shelf_settings_t){.style=SH_ACRYLIC,.progress=3};
            h->shelf.prefs=style;
            rc_preferences_t *prefs=&h->controls.prefs;
            if (!storage_record_load(CONTROL_FILE,CONTROL_MAGIC,1,prefs,sizeof *prefs) || !rc_valid(prefs))
                *prefs=rc_defaults();
            listen_load();
            rc_input_t *input=&h->controls.input;
            if (storage_record_load(PRIVATE_ROOT "/reader-input-v2.bin",INPUT_MAGIC,2,input,sizeof *input) ||
                storage_record_load(INPUT_FILE,INPUT_MAGIC,1,input,sizeof *input)) {
                for (int k=0;k<2;k++) {
                    input->keys[k][RC_DOUBLE]=RC_NONE;
                    for (int j=0;j<3;j++)
                        if (input->keys[k][j]==RC_INHERIT) input->keys[k][j]=RC_BACK;
                }
            } else *input=(rc_input_t){0};
            if (!rc_input_valid(input))
                *input=rc_input_default(prefs->reverse_keys);
            reader_format_t format={0};
            if (!storage_record_load(FORMAT_FILE,FORMAT_MAGIC,4,&format,sizeof format) || !reader_format_valid(&format)) {
                memset(&format,0,sizeof format);
                if (storage_record_load(FORMAT_FILE,FORMAT_MAGIC,3,&format,offsetof(reader_format_t,title_style)) &&
                    reader_format_valid(&format)) {
                    reader_format_fill_display(&format);
                } else {
                    memset(&format,0,sizeof format);
                    if (storage_record_load(FORMAT_FILE,FORMAT_MAGIC,2,&format,offsetof(reader_format_t,font_px)) &&
                        reader_format_valid(&format)) {
                        reader_format_fill_extended(&format);
                        reader_format_fill_display(&format);
                    } else {
                        memset(&format,0,sizeof format);
                        format.bars=chrome_defaults(false);
                        if (storage_record_load(FORMAT_FILE,FORMAT_MAGIC,1,&format,offsetof(reader_format_t,bars)) &&
                            reader_format_valid(&format)) {
                            reader_format_fill_extended(&format);
                            reader_format_fill_display(&format);
                        } else {
                            format=(reader_format_t){.size=h->settings.size,.paper=h->settings.paper,
                                .margin=prefs->margin,.spacing=prefs->spacing,.guide=BOOK_GUIDE_DEFAULT,.bars=chrome_defaults(false)};
                            reader_format_fill_extended(&format);
                            reader_format_fill_display(&format);
                        }
                    }
                }
            }
            /* Boot always starts in daytime mode per E4P frozen behavior. */
            h->settings.dark=0;
            adopt_format(h,&format);
            reader_engine_init(&h->engine,engine_decode_art);
            char bg_path[STORAGE_PATH_MAX]={0};
            if (!storage_record_load(BG_FILE,BG_MAGIC,1,bg_path,sizeof bg_path) ||
                !memchr(bg_path,0,sizeof bg_path)) bg_path[0]=0;
            reader_bg_init(&h->reader_bg,bg_path);
            home_resume();
            return &h->c;
        }
        mogo_free(p);
        mogo_free(h);
    }
    return NULL;
}
