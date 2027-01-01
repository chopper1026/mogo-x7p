// SPDX-License-Identifier: GPL-3.0-only
/* Exercise the real page event loop against a private book tree. No SDK I/O. */
#include <assert.h>
#include <limits.h>
#include "book/book_search.h"
#include "app/book_cover_auto.h"
#include "app/wallpaper_picker.h"
#include "cover/thumbnail.h"
#include "lock_view.h"
#include "storage.h"
#include "miniz.h"
#include <errno.h>
#include <unistd.h>
#undef STORAGE_FLASH_ROOT
#define STORAGE_FLASH_ROOT "flash"
#undef STORAGE_SD_ROOT
#define STORAGE_SD_ROOT "card"
#include "../../src/ui/apps/app_home.c"

static lock_face_t sample={.charge={.percent=-1}};
lock_face_t native_lock_sample(bool need_time) {
    (void)need_time;
    return sample;
}
static uint32_t now=500,session=1;
unsigned test_slider_transfers(void);
unsigned test_slider_stops(void);
mogo_rect_t test_slider_strip(void);
void test_slider_set_cold(bool value);
static unsigned frames, writes, refreshes, reader_ripples, partial_frames;
static unsigned night_turns,night_cleans;
static uint32_t full_completed;
static bool full_queued;
static uint8_t test_aa;
void fonts_set_aa(uint8_t mode) { test_aa=mode; }
uint8_t fonts_aa(void) { return test_aa; }
bool native_present_reader_turn(mogo_canvas_t *c,bool forward) {
    (void)forward;
    if (native_present(c)) { reader_ripples++; return true; }
    return false;
}
static bool fail_display,fail_save,has_prefs;
static unsigned format_writes;
static rc_preferences_t persisted;
static settings_t recent;
static shelf_settings_t style;
static wallpaper_settings_t walls;
static wall_record_t art_record;
static bool has_art;
static dashboard_record_t layout_record;
static bool has_layout;
static native_page_t opened_page;
static bool has_walls,parked,exporting,writing;
static uint32_t file_revision=1,directory_revision=1,volume_revision=1;
uint32_t storage_directory_revision(const char *path) { (void)path; return directory_revision; }
uint32_t storage_path_revision(const char *path) { (void)path; return file_revision; }
uint32_t storage_volume_revision(storage_volume_t v) { (void)v; return volume_revision; }
static reading_legacy_t legacy;
static bool fail_catalog,fail_ack,fail_export,fail_card,has_recent,has_days;
static reading_days_t saved_days;
static unsigned day_writes;
bool system_time_get_local(struct tm *out) {
    *out=(struct tm){.tm_year=126,.tm_mon=11,.tm_mday=21,.tm_hour=12,.tm_min=15};
    return true;
}
bool system_reset_write_allowed(void) { return true; }
unsigned storage_file_writers(const char *path) { (void)path; return writing; }
static int32_t test_day=20500;
static int64_t weather_utc;
int64_t system_time_get_utc(void) { return weather_utc; }
int32_t system_time_local_day(int64_t utc) { (void)utc; return test_day; }
static mogo_rect_t damage;
static const mogo_rect_t *polish_spans;
static size_t polish_count;
static unsigned polish_frames;
static bool polish_retry;
static point_t polish_hit,polish_skip;

bool epd_reader_polish_stage(const mogo_rect_t *spans,size_t count) {
    assert((spans!=NULL)==(count!=0) && (spans!=NULL)==(polish_spans==NULL));
    polish_spans=spans;
    polish_count=count;
    return !count && polish_retry;
}

static bool polish_contains(point_t p) {
    for (size_t i=0;i<polish_count;i++) {
        mogo_rect_t r=polish_spans[i];
        if (p.x>=r.x && p.x<r.x+r.w && p.y>=r.y && p.y<r.y+r.h) return true;
    }
    return false;
}
static char notice_text[128];

uint32_t native_ms(void) { return now; }
const char *epd_locale_get(void) { return "zh_cn"; }
void epd_wave_request_full(void) { refreshes++; full_queued=true; }
uint32_t native_full_refresh_count(void) { return full_completed; }
void native_open(native_page_t page) { opened_page=page; }
static bool overlay;
static bool keyboard_active;
bool native_keyboard_ready(touch_scope_t s) {
    return keyboard_active && s.keys_top>0 && s.layout && !s.password_visible;
}
static unsigned shots,lights,full_count;
static bool wifi_online,bluetooth_on;
bool native_bluetooth_enabled(void) { return bluetooth_on; }
bool native_wifi_connected(void) { return wifi_online; }
bool native_reader_clear(void) { return !overlay; }
bool native_light_toggle(void) { ++lights; return true; }
unsigned native_refresh_count(void) { return full_count; }
bool native_refresh_cycle(void) { ++full_count; return true; }
void native_capture(void) { ++shots; home_reader_interrupt(); }
void native_notice(const char *s) { snprintf(notice_text,sizeof notice_text,"%s",s); }
static void (*during_frame)(void);
bool native_present(mogo_canvas_t *c) {
    bool preparing=home_reader_scan_begin(c);
    if (preparing) {
        home_reader_scan_end();
    }
    if (during_frame) {
        during_frame();
        native_input_frame(!fail_display,c->dirty.w==WIDTH && c->dirty.h==HEIGHT);
    }
    if (polish_count) {
        assert(polish_contains(polish_hit) && !polish_contains(polish_skip));
        assert(!active->selection.active && active->annotation.mode==AN_NONE);
        assert(c->dirty.y<=polish_hit.y && c->dirty.y+c->dirty.h>polish_hit.y);
        assert(c->dirty.x<=polish_hit.x && c->dirty.x+c->dirty.w>polish_hit.x);
        ++polish_frames;
    }
    if (fail_display) return false;
    frames++;
    if (full_queued) { full_queued=false; ++full_completed; }
    damage=c->dirty; c->dirty=(mogo_rect_t){0};
    return true;
}
bool native_present_partial(mogo_canvas_t *c) {
    if (!native_present(c)) return false;
    ++partial_frames;
    return true;
}
bool native_present_night_turn(mogo_canvas_t *c) {
    assert(home_reader_night_body() && active->book->turn_pending);
    ++night_turns;
    return native_present(c);
}
bool native_present_night_clean(mogo_canvas_t *c) {
    assert(home_reader_night_body());
    ++night_cleans;
    if (!native_present(c)) return false;
    ++full_completed;
    return true;
}
int book_cover_glyph(uint8_t *pixels,unsigned w,unsigned h,int x,int y,uint32_t cp,
                     unsigned px,unsigned ink,unsigned paper) {
    (void)paper; (void)cp;
    if (pixels && (unsigned)x<w && (unsigned)y<h) pixels[y*w+x]=ink*17;
    return px;
}
void dashboard_bounds(uint32_t cp,unsigned size,int *top,int *bottom) {
    (void)cp;
    *top=0; *bottom=(int)size;
}
int dashboard_glyph(mogo_canvas_t *c,int x,int y,uint32_t cp,unsigned size,int ink,int paper) {
    (void)cp; (void)paper;
    if (c) mogo_pixel(c,x,y,ink);
    return size;
}
int glyph(mogo_canvas_t *c,int x,int y,uint32_t cp,unsigned size,int ink,int paper) {
    (void)cp; (void)paper;
    if (c) mogo_pixel(c,x,y,ink);
    return 24+size*4;
}
static reader_face_t test_face={.present=1};
void fonts_snapshot(reader_face_t *out) { *out=test_face; }
font_result_t fonts_restore(const reader_face_t *face) {
    if (face->present) test_face=*face;
    return FONT_OK;
}
void fonts_scan(void) {}
void fonts_close_list(void) {}
void fonts_trim_masks(void) {}
void fonts_reclaim_masks(size_t floor) { (void)floor; }
void fonts_trim_index(void) {}
bool fonts_warm_index(void) { return false; }
bool fonts_resume_index(void) { return false; }
unsigned fonts_index_percent(void) { return 0; }
unsigned fonts_count(void) { return 11; }
unsigned fonts_selected(font_role_t role) { (void)role; return *test_face.path?10:0; }
font_result_t fonts_choose(font_role_t role,unsigned index,bool both) {
    assert(role==FONT_READER && !both && index<11);
    strcpy(test_face.path,index?"card/fonts/Reader.ttf":"");
    return FONT_OK;
}
int fonts_weight(void) { return test_face.weight; }
bool fonts_set_weight(int step) { test_face.weight=step; return true; }
bool fonts_missing(font_role_t role) { (void)role; return false; }
bool fonts_partial(void) { return false; }
const char *fonts_name(font_role_t role) { (void)role; return "Mogo SC"; }
const char *fonts_item(unsigned index) { return index?"Reader":"Mogo SC"; }
bool fonts_sample(unsigned index) { return index<11; }
void fonts_sample_end(void) {}
int reader_glyph(mogo_canvas_t *c,int x,int y,uint32_t cp,unsigned size,int ink,int paper) {
    if (size>=18) { (void)cp; (void)paper; if (c) mogo_pixel(c,x,y,ink); return (int)size; }
    return glyph(c,x,y,cp,size,ink,paper);
}
int sample_glyph(mogo_canvas_t *c,int x,int y,uint32_t cp,unsigned size,int ink,int paper) {
    return glyph(c,x,y,cp,size,ink,paper);
}
void storage_lock(void) {}
void storage_unlock(void) {}
bool storage_available(storage_volume_t v) { return v==STORAGE_FLASH || v==STORAGE_SD; }
bool storage_mkdirs(const char *p) {
    char tmp[STORAGE_PATH_MAX];
    assert(strlen(p)<sizeof tmp && p[0]!='/');
    strcpy(tmp,p);
    for (char *at=tmp;;at++) {
        if (*at!='/' && *at) continue;
        char sep=*at; *at=0;
        bool ok=!mkdir(tmp,0700) || errno==EEXIST;
        *at=sep;
        if (!ok || !sep) return ok;
    }
}
uint32_t storage_card_session(void) { return session; }
uint32_t storage_revision(void) { return session; }
static int export_in;
bool storage_card_io_available(void) {
    if (export_in>0 && --export_in==0) exporting=true;
    return !parked && !exporting;
}
bool storage_session_valid(storage_volume_t v,uint32_t n) { return v==STORAGE_SD && session==n && !parked; }
bool storage_session_preserved(storage_volume_t v,uint32_t n) { return v==STORAGE_SD && session==n; }
uint32_t storage_crc32(const void *p,size_t n) { return (uint32_t)mz_crc32(0,p,n); }
bool storage_file_recover(const char *path) {
    char backup[STORAGE_PATH_MAX];
    snprintf(backup,sizeof backup,"%s.old",path);
    if (access(path,F_OK) && !access(backup,F_OK)) return rename(backup,path)==0;
    return true;
}
bool storage_file_commit(const char *tmp,const char *path) {
    assert(strstr(tmp,".bin.part") && strstr(path,"/.mogo-x7p/themes/"));
    return !fail_card && !rename(tmp,path);
}
static bool replace(const char *path,const void *p,size_t n) {
    char tmp[STORAGE_PATH_MAX];
    strcpy(tmp,path); *strrchr(tmp,'/')=0;
    assert(storage_mkdirs(tmp));
    snprintf(tmp,sizeof tmp,"%s.tmp",path);
    FILE *f=fopen(tmp,"wb");
    assert(f && fwrite(p,1,n,f)==n && !fclose(f));
    return rename(tmp,path)==0;
}
bool storage_file_replace_session(const char *path,const void *p,size_t n,uint32_t id) {
    if (fail_catalog && !strcmp(path,"card/.mogo-x7p/reading-stats/state.bin")) return false;
    if (fail_ack && !strncmp(path,"card/.mogo-x7p/highlights/",26) &&
        n>=sizeof(hl_index_t) && ((const hl_index_t *)p)->synced) return false;
    if ((fail_export && !strncmp(path,"card/highlights/",16)) || fail_card || session!=id) return false;
    assert(!strncmp(path,"card/.mogo-x7p/themes/",sizeof("card/.mogo-x7p/themes/")-1) ||
           !strcmp(path,"card/.mogo-x7p/reader-presets.bin") || !strcmp(path,"card/.mogo-x7p/weather/scenes.bin") ||
           !strncmp(path,"card/.mogo-x7p/reading-stats/",sizeof("card/.mogo-x7p/reading-stats/")-1) ||
           !strncmp(path,"card/.mogo-x7p/excerpts/",24) || !strncmp(path,"card/.mogo-x7p/covers/",22) || !strcmp(path,"card/.mogo-x7p/shelf.bin") || !strcmp(path,"card/.mogo-x7p/shelf-order.bin") || !strncmp(path,"card/.mogo-x7p/bookmarks/",25) ||
           !strncmp(path,"card/.mogo-x7p/highlights/",26) || !strncmp(path,"card/highlights/",16));
    return replace(path,p,n);
}
bool storage_record_load(const char *p,uint32_t magic,uint32_t version,void *data,size_t n) {
    if (!strcmp(p,DASH_FILE)) {
        assert(magic==DASH_MAGIC && version==1 && n==sizeof layout_record);
        memcpy(data,&layout_record,n);
        return has_layout;
    }
    if (!strcmp(p,WALL_FILE)) {
        if (version==3) {
            assert(magic==WALL_MAGIC && n==sizeof art_record);
            memcpy(data,&art_record,n);
            return has_art;
        }
        if (version==2) return false;
        assert(magic==WALL_MAGIC && version==1 && n==sizeof walls);
        memcpy(data,&walls,n);
        return has_walls;
    }
    if (!strcmp(p,SHELF_FILE)) {
        assert(magic==SHELF_MAGIC && version==1 && n==sizeof style);
        memcpy(data,&style,n);
        return style.style!=0;
    }
    if (!strcmp(p,CONTROL_FILE)) {
        assert(magic==CONTROL_MAGIC && version==1 && n==sizeof persisted);
        memcpy(data,&persisted,n);
        return has_prefs;
    }
    if (!strcmp(p,DAYS_FILE)) {
        assert(magic==DAYS_MAGIC && version==1 && n==sizeof saved_days);
        memcpy(data,&saved_days,n);
        return has_days;
    }
    if (!strcmp(p,RECENT_FILE)) {
        assert(magic==PROGRESS_MAGIC && version==3 && n==sizeof recent);
        memcpy(data,&recent,n);
        return has_recent;
    }
    if (!strcmp(p,PRIVATE_ROOT "/recent.bin")) {
        assert(magic==PROGRESS_MAGIC && version==2 && n==sizeof legacy);
        memcpy(data,&legacy,n);
        return legacy.books->path[0]!=0;
    }
    FILE *f=fopen(p,"rb");
    if (!f) return false;
    uint32_t header[4];
    bool ok=fread(header,1,sizeof header,f)==sizeof header && header[0]==magic &&
        header[1]==version && header[2]==n && fread(data,1,n,f)==n &&
        header[3]==storage_crc32(data,n) && fgetc(f)==EOF;
    fclose(f);
    return ok;
}
bool storage_record_save(const char *p,uint32_t magic,uint32_t version,const void *data,size_t n) {
    if (!strcmp(p,FORMAT_FILE)) ++format_writes;
    if (fail_save) return false;
    if (!strncmp(p,PRIVATE_ROOT "/theme-",sizeof(PRIVATE_ROOT "/theme-")-1) ||
        !strcmp(p,PRIVATE_ROOT "/weather.bin.official.ver")) {
        uint32_t header[]={magic,version,(uint32_t)n,storage_crc32(data,n)};
        uint8_t buf[sizeof header+sizeof(theme_bg_catalog_t)];
        assert(n==sizeof(uint64_t) || n==sizeof(theme_choice_t) || n==sizeof(theme_bg_catalog_t));
        memcpy(buf,header,sizeof header);
        memcpy(buf+sizeof header,data,n);
        return replace(p,buf,sizeof header+n);
    }
    if (!strcmp(p,PRIVATE_ROOT "/weather.bin") || !strcmp(p,FORMAT_FILE) || !strcmp(p,INPUT_FILE) || !strcmp(p,PRIVATE_ROOT "/reader-input-v2.bin") || !strcmp(p,LISTEN_FILE) || !strcmp(p,NAV_FILE) || !strcmp(p,BG_FILE)) {
        assert((!strcmp(p,NAV_FILE) && n==1) || !strcmp(p,BG_FILE) || n==sizeof(weather_record_t) || n==sizeof(reader_format_t) || n==offsetof(reader_format_t,title_style) || n==offsetof(reader_format_t,font_px) || n==sizeof(listen_prefs_t) || n==sizeof(rc_input_t) || n==offsetof(reader_format_t,bars));
        uint32_t header[]={magic,version,(uint32_t)n,storage_crc32(data,n)};
        uint8_t buf[sizeof header+sizeof(weather_record_t)+STORAGE_PATH_MAX];
        memcpy(buf,header,sizeof header);
        memcpy(buf+sizeof header,data,n);
        return replace(p,buf,sizeof header+n);
    }
    if (!strcmp(p,DASH_FILE)) {
        assert(magic==DASH_MAGIC && version==1 && n==sizeof layout_record);
        memcpy(&layout_record,data,n);
        has_layout=true;
        return true;
    }
    if (!strcmp(p,WALL_FILE)) {
        assert(magic==WALL_MAGIC && version==3 && n==sizeof art_record);
        memcpy(&art_record,data,n);
        has_art=true;
        return true;
    }
    if (!strcmp(p,SHELF_FILE)) {
        assert(magic==SHELF_MAGIC && version==1 && n==sizeof style);
        memcpy(&style,data,n);
        return true;
    }
    if (!strcmp(p,CONTROL_FILE)) {
        assert(magic==CONTROL_MAGIC && version==1 && n==sizeof persisted);
        memcpy(&persisted,data,n); has_prefs=true;
    } else if (!strcmp(p,DAYS_FILE)) {
        assert(magic==DAYS_MAGIC && version==1 && n==sizeof saved_days);
        ++day_writes;
        memcpy(&saved_days,data,n); has_days=true;
    } else if (!strcmp(p,RECENT_FILE)) {
        assert(magic==PROGRESS_MAGIC && version==3 && n==sizeof recent);
        memcpy(&recent,data,n); has_recent=true;
    } else {
        assert(strstr(p,"/progress/") && n==sizeof(reading_progress_t));
        uint32_t header[]={magic,version,(uint32_t)n,storage_crc32(data,n)};
        unsigned char bytes[sizeof header+sizeof(reading_progress_t)];
        memcpy(bytes,header,sizeof header);
        memcpy(bytes+sizeof header,data,n);
        if (!replace(p,bytes,sizeof bytes)) return false;
        writes++;
    }
    return true;
}
static void touch(touch_event_t event,int x,int y) {
    home_touch(event,(point_t){x,y});
    home_process();
}
static void drag(int x,int y,int ex,int ey) {
    touch(N_DOWN,x,y); touch(N_MOVE,ex,ey); touch(N_UP,ex,ey);
}
static void tap(int x,int y) { touch(N_DOWN,x,y); touch(N_UP,x,y); }
static void close_home(void) {
    collect_journal(active,true);
    close_book(active);
    reader_bg_release_cache(&active->reader_bg);
    reader_bg_sheet_close(&active->reader_bg);
    assert(!active->themes.service.job);
    theme_header_clear(&active->headers);
    theme_gallery_close(&active->themes.gallery);
    mogo_free(active->themes.service.header.pixels);
    mogo_free(active->themes.service.menu.pixels);
    weather_release_art(&active->weather.service.view);
    journal_release(&active->journal.store);
    dash_books_release(&active->deck);
    gallery_close(&active->photos);
    wall_art_release(&active->art);
    book_wallpaper_clear(&active->cover);
    shelf_cache_clear(&active->shelf_cache);
    shelf_cancel(&active->shelf);
    shelf_store_release(&active->shelf.store);
    mogo_free(active->prior_frame);
    mogo_free(active->c.bits);
    mogo_free(active);
    active=NULL;
}
static void geometry(void) {
    rc_preferences_t p=rc_defaults();
    assert(rc_valid(&p) && rc_tap(&p,341,400)==RC_PREVIOUS && rc_tap(&p,342,400)==RC_NEXT);
    assert(rc_tap(&p,400,READER_TOP-1)==RC_NONE && rc_tap(&p,400,READER_BOTTOM)==RC_NONE);
    p.mode=RC_VERTICAL;
    assert(rc_tap(&p,341,465)==RC_PREVIOUS && rc_tap(&p,341,466)==RC_NEXT);
    p.mode=RC_CUSTOM;
    for (unsigned i=0;i<9;i++) {
        int x=i%3==0?0:i%3==1?342:683;
        assert(rc_tap(&p,x,300+320*(i/3))==p.cells[i]);
        uint8_t before=p.cells[i];
        for (int j=0;j<10;j++) { rc_cycle_cell(&p,i); assert(rc_valid(&p)); }
        assert(p.cells[i]==before);
    }
    p.mode=RC_SWIPE_ONLY;
    assert(rc_tap(&p,640,500)==RC_NONE);
    p.cells[8]=3; assert(!rc_valid(&p));
    for (int dx=-100;dx<=100;dx+=100) for (int dy=-100;dy<=100;dy+=100) {
        if (!dx && !dy) continue;
        int x=342+(dy?dx:dx*2),y=600+(dx?dy:dy*2);
        assert(rc_swipe(342,600,x,y)==((dx?dx:dy)<0?RC_NEXT:RC_PREVIOUS));
    }
    assert(rc_swipe(342,600,223,600)==RC_NONE);
    assert(rc_swipe(342,600,258,516)==RC_NONE);
    assert(rc_swipe(342,600,257,515)==RC_NEXT);
    assert(rc_swipe(342,RC_TOOLS_Y,402,RC_TOOLS_Y-120)==RC_SHOW);
    assert(rc_swipe(342,RC_TOOLS_Y,280,RC_TOOLS_Y-120)==RC_NEXT);
    assert(rc_swipe(342,1190,342,1071)==RC_NONE);
    const rc_action_t buttons[]={RC_CONTENTS,RC_BOOKMARK,RC_TYPE,RC_CONFIG,RC_EXIT};
    for (unsigned i=0;i<5;i++) {
        assert(rc_hit(RC_TOOLS,80+130*i,1150)==buttons[i]);
        assert(rc_hit(RC_SEEK,80+130*i,1150)==buttons[i]);
    }
    assert(rc_hit(RC_TOOLS,15,1150)==RC_NONE && rc_hit(RC_TOOLS,16,1150)==RC_CONTENTS);
    assert(rc_hit(RC_TOOLS,667,1150)==RC_EXIT && rc_hit(RC_TOOLS,668,1150)==RC_NONE);
    assert(rc_hit(RC_TOC,36,282)==RC_ROW && rc_hit(RC_TOC,647,1055)==RC_ROW+8);
    assert(rc_hit(RC_TOC,35,282)==RC_NONE && rc_hit(RC_TOC,647,1056)==RC_NONE);
    assert(rc_hit(RC_TOC,36,1076)==RC_TEN_UP && rc_hit(RC_TOC,647,1135)==RC_TEN_DOWN);
    assert(rc_jump_page(0,334)==0 && rc_jump_page(50,334)==166 && rc_jump_page(100,334)==333);
    assert(rc_hit(RC_SEEK,128,999)==RC_TRACK && rc_hit(RC_SEEK,556,999)==RC_NONE);
    rc_state_t s={0};
    rc_drag(&s,147,true); rc_drag(&s,144,false); assert(!s.percent);
    rc_drag(&s,537,false); rc_drag(&s,540,false); assert(s.percent==100);
    rc_cancel_drag(&s); rc_drag(&s,342,false); assert(s.percent==100 && !s.dragging);
}
static void open_at(const char *path) {
    assert(load(active,path,(mogo_position_t){0},true));
    home_process();
    assert(active->view==READING && !active->position_pending);
}

static void corrupt(const char *file) {
    FILE *f=fopen(file,"r+b");
    assert(f && !fseek(f,-1,SEEK_END));
    int x=fgetc(f);
    assert(x!=EOF && !fseek(f,-1,SEEK_END) && fputc(x^1,f)!=EOF && !fclose(f));
}

static void durable_books(void) {
    assert(home_create()); home_process();
    const char *first=BOOK_ROOT "/store-0.txt";
    for (unsigned i=0;i<6;i++) {
        char path[80];
        snprintf(path,sizeof path,BOOK_ROOT "/store-%u.txt",i);
        FILE *f=fopen(path,"wb"); assert(f);
        for (int j=0;j<3400;j++) assert(fputs("book text. ",f)>=0);
        assert(!fclose(f));
        open_at(path);
        if (i==0) {
            for (unsigned j=0;j<25;j++) {
                assert(!marked(active));
                toggle_mark(active);
                assert(marked(active));
                turn(active,true); home_process();
            }
            assert(reading_mark_count(active->book)==25);
        }
        leave_reader(active,SHELF); home_process();
    }
    for (unsigned i=0;i<RECENT;i++) assert(strcmp(recent.books[i].path,first));
    close_home();
    assert(home_create()); home_process();
    open_at(first);
    reading_state_t *s=active->book;
    assert(s->progress.pos.offset>0 && s->progress.turns==25 && s->progress.depth==25);
    assert(reading_mark_count(s)==25 && s->marks->items[0].offset>s->marks->items[24].offset);
    assert(!marked(active));
    turn(active,false); home_process(); assert(marked(active));
    unsigned oldest=s->marks->items[24].offset;
    unsigned limit=s->marks->items[22].offset;
    assert(reading_toggle(s,(mogo_position_t){0,oldest},limit));
    assert(reading_mark_count(s)==23 && s->marks->items[22].offset==limit);
    fail_card=true; toggle_mark(active);
    assert(marked(active) && reading_mark_count(s)==23);
    fail_card=false;
    drag(342,1190,342,960); tap(80,1150); tap(342,192); tap(585,112);
    assert(active->controls.panel==RC_MARK_EDIT);
    tap(134,1018); assert(s->selected_count==6);
    tap(134,1018); assert(!s->selected_count);
    tap(134,1018); tap(580,1106); tap(308,343);
    assert(active->controls.first==6 && s->selected_count==7);
    tap(468,1018); assert(active->controls.panel==RC_MARK_CONFIRM);
    tap(162,668); assert(active->controls.panel==RC_MARK_EDIT && reading_mark_count(s)==23);
    tap(468,1018); fail_card=true; tap(422,668);
    assert(active->controls.panel==RC_MARK_CONFIRM && s->selected_count==7 && reading_mark_count(s)==23);
    fail_card=false; tap(422,668);
    assert(active->controls.panel==RC_MARKS && !s->selected && reading_mark_count(s)==16);
    char name[128],progress_file[128],backup[160];
    strcpy(name,s->marks_file); strcpy(progress_file,s->progress_file);
    snprintf(backup,sizeof backup,"%s.old",name);
    unsigned position=s->progress.pos.offset;
    close_home();
    assert(!rename(name,backup));
    assert(home_create()); home_process(); open_at(first);
    assert(reading_mark_count(active->book)==16 && !access(name,F_OK));
    assert(active->book->progress.pos.offset==position);
    close_home();
    FILE *f=fopen(first,"r+b"); assert(f && fputc('z',f)!=EOF && !fclose(f));
    assert(home_create()); home_process(); open_at(first);
    assert(active->book->modified_book && !active->book->progress.pos.offset && !reading_mark_count(active->book));
    assert(strcmp(name,active->book->marks_file) && strcmp(progress_file,active->book->progress_file));
    toggle_mark(active); assert(reading_mark_count(active->book)==1);
    close_home();
    f=fopen(first,"r+b"); assert(f && fputc('b',f)!=EOF && !fclose(f));
    assert(home_create()); home_process(); open_at(first);
    assert(active->book->progress.pos.offset==position && reading_mark_count(active->book)==16);
    corrupt(name);
    toggle_mark(active); assert(reading_mark_count(active->book)==16);
    close_home();
    corrupt(progress_file);
    unsigned before=writes;
    assert(home_create()); home_process(); open_at(first);
    assert(active->book->marks_error && active->book->progress_error && !reading_mark_count(active->book));
    toggle_mark(active); home_pause(); close_home();
    assert(writes==before);
    corrupt(name); corrupt(progress_file);
    assert(home_create()); home_process(); open_at(first);
    assert(active->book->progress.pos.offset==position && reading_mark_count(active->book)==16);
    ++session;
    assert(!reading_toggle(active->book,(mogo_position_t){0,0},10));
    home_process(); assert(active->view==SHELF && !active->book);
    close_home();
}

static void timing(void) {
    reading_state_t clock={0};
    reading_tick(&clock,UINT32_MAX-500,true,true);
    reading_tick(&clock,499,true,false); assert(clock.progress.read_ms==1000);
    reading_tick(&clock,5500,true,false); assert(clock.progress.read_ms==1000);
    reading_tick(&clock,301000,true,false); reading_tick(&clock,302000,true,false);
    assert(clock.progress.read_ms==1000);
    reading_tick(&clock,302000,true,true); reading_tick(&clock,302750,true,false);
    assert(clock.progress.read_ms==1750);
    assert(home_create()); home_process(); open_at(BOOK_ROOT "/store-1.txt");
    reading_state_t *s=active->book;
    unsigned before=writes;
    for (int i=0;i<8;i++) { now+=120; tap(530,420); }
    assert(writes==before && s->pending_turns==8);
    now+=2499; home_process(); assert(writes==before);
    fail_save=true;
    now++; home_process(); assert(writes==before && active->progress_failed);
    fail_save=false;
    now+=14999; home_process(); assert(writes==before);
    now++; home_process(); assert(writes==before+1 && !active->progress_failed);
    home_process();
    drag(342,1190,342,960);
    uint64_t ms=s->progress.read_ms;
    for (unsigned i=0;i<30;i++) { now+=1000; home_process(); }
    assert(s->progress.read_ms==ms && writes==before+1);
    tap(300,380); home_process();
    for (unsigned i=0;i<31;i++) { now+=1000; home_process(); }
    assert(s->progress.read_ms==ms+31000 && writes==before+2);
    tap(530,420);
    unsigned queued=writes;
    assert(home_pause_begin() && active->paused && writes==queued);
    assert(!home_pause_begin());
    home_pause_finish();
    assert(writes>queued);
    unsigned saves=writes;
    home_pause(); assert(writes==saves);
    now+=200000; home_resume(); home_process();
    assert(s->progress.read_ms==ms+31000);
    fail_display=true;
    unsigned confirmed=s->progress.pos.offset;
    tap(530,420); assert(active->position_pending && s->progress.pos.offset==confirmed);
    home_pause(); ++session; fail_display=false; home_resume(); home_process();
    assert(active->view==SHELF);
    open_at(BOOK_ROOT "/store-1.txt");
    assert(active->book->progress.pos.offset==confirmed && active->book->progress.turns==9);
    close_home();
}

static void recovery(void) {
    const char *path=BOOK_ROOT "/retry.txt";
    FILE *f=fopen(path,"wb"); assert(f);
    for (unsigned j=0;j<240;j++) assert(fputs("test for retry. ",f)>=0);
    assert(!fclose(f));
    legacy.books[1]=(reading_legacy_book_t){.pos={0,11},.marked=1,.marks={{0,10}}};
    strcpy(legacy.books[1].path,path);
    fail_card=true;
    assert(home_create()); home_process(); open_at(path);
    assert(active->book->progress.pos.offset==11 && active->book->marks_pending && !active->progress_failed);
    turn(active,true); home_process();
    unsigned old=active->book->progress.pos.offset;
    assert(old>11);
    leave_reader(active,SHELF); home_process();
    assert(active->view==SHELF && !active->retry);
    close_home();
    fail_card=false;
    assert(home_create()); home_process(); open_at(path);
    assert(active->book->progress.pos.offset==old && reading_mark_count(active->book)==1 && !active->book->marks_pending);
    turn(active,true); home_process();
    unsigned latest=active->book->progress.pos.offset;
    fail_save=true;
    leave_reader(active,SHELF); home_process();
    assert(active->view==SHELF && active->retry && !active->retry->marks);
    now+=16000; home_process();
    assert(active->retry);
    fail_display=true;
    assert(load(active,path,(mogo_position_t){0},true)); home_process();
    assert(active->position_pending && active->book->progress.pos.offset==latest);
    ++session; fail_display=false; home_process();
    assert(active->view==SHELF && active->retry && active->retry->progress.pos.offset==latest);
    open_at(path);
    assert(!active->retry && active->book->progress.pos.offset==latest);
    leave_reader(active,SHELF); home_process(); assert(active->retry);
    fail_save=false;
    now+=15000; home_process(); assert(!active->retry);
    close_home();
    assert(home_create()); home_process(); open_at(path);
    assert(active->book->progress.pos.offset==latest);
    assert(legacy.books[1].pos.offset==11 && legacy.books[1].marks[0].offset==10);
    close_home();
}
static bool always_cancel(void *ctx) { (void)ctx; return true; }
static void paper_previews(void) {
    const char *root="preview-card";
    assert(storage_mkdirs("preview-card/pictures/backgrounds"));
    for (int i=0;i<10;i++) {
        char path[80];
        snprintf(path,sizeof path,"preview-card/pictures/backgrounds/%d.png",i);
        assert(!link(i==1?"image.jpg":i==2?"rgba.png":"adam.png",path));
    }
    reader_bg_t bg;
    reader_bg_init(&bg,NULL);
    reader_bg_sheet_open(&bg,root);
    assert(bg.count==10 && !bg.full);
    assert(reader_bg_sheet_warm(&bg,always_cancel)<0 && !bg.thumbs[0] && !bg.failed[0]);
    writing=true;
    assert(reader_bg_sheet_warm(&bg,NULL)<0 && !bg.thumbs[0]);
    writing=false;
    for (int i=0;i<3;i++) assert(reader_bg_sheet_warm(&bg,NULL)==i && bg.thumbs[i]);
    assert(reader_bg_sheet_warm(&bg,NULL)<0 && !bg.full);
    /* Adam7 gray ramp, flat JPEG and PNG transparency composited onto white. */
    assert((bg.thumbs[0][0]&15)==0 && (bg.thumbs[0][READER_BG_THUMB_BYTES-1]>>4)==15);
    assert(bg.thumbs[1][0]==0x44 && bg.thumbs[1][READER_BG_THUMB_W/2]==0x45);
    assert(bg.thumbs[2][READER_BG_THUMB_W/2-1]==0xff);
    const uint8_t *first=bg.thumbs[0];
    for (int page=1;page<=2;page++) {
        assert(reader_bg_sheet_page(&bg,1));
        for (int i=0;i<3;i++) assert(reader_bg_sheet_warm(&bg,NULL)==i);
    }
    assert(reader_bg_sheet_page(&bg,-2) && bg.thumbs[0]==first && reader_bg_sheet_warm(&bg,NULL)<0);
    assert(reader_bg_sheet_page(&bg,3) && reader_bg_sheet_warm(&bg,NULL)==0 && !bg.thumbs[1]);
    assert(reader_bg_sheet_page(&bg,-3) && bg.thumbs[0]==first);
    reader_bg_sheet_close(&bg);
    assert(!bg.paths && !bg.thumbs[0] && !bg.recent[3]);
    reader_bg_sheet_open(&bg,root);
    assert(bg.thumbs[0]==first && reader_bg_sheet_warm(&bg,NULL)<0);
    assert(reader_bg_sheet_toggle_scope(&bg,root) && bg.thumbs[0]==first);
    ++file_revision;
    assert(reader_bg_sheet_toggle_scope(&bg,root) && !bg.thumbs[0]);
    assert(reader_bg_sheet_warm(&bg,NULL)==0);
    ++session;
    reader_bg_sheet_open(&bg,root);
    assert(!bg.thumbs[0] && !bg.recent[0]);
    reader_bg_sheet_close(&bg);
    reader_bg_release_cache(&bg);
}
static void stats_and_paper(void) {
    reading_days_t ring={0};
    uint32_t days[30];
    assert(!reading_days_recent(&ring,INT32_MIN,days));
    reading_days_add(&ring,INT32_MIN,1234,1);
    assert(ring.total_ms==1234 && ring.total_turns==1);
    for (int j=0;j<75;j++) reading_days_add(&ring,1000+j,1000*j,2);
    assert(reading_days_recent(&ring,1074,days));
    for (unsigned j=0;j<30;j++) assert(days[j]==45+j);
    reading_days_add(&ring,1074,UINT32_MAX,UINT32_MAX);
    assert(reading_days_recent(&ring,1074,days) && days[29]==UINT32_MAX/1000);
    assert(home_create()); home_process(); open_at(BOOK_ROOT "/store-3.txt");
    assert(active->session_turns==0 && active->session_ms==0);
    turn(active,true); home_process(); home_process();
    ++test_day;
    for (int i=0;i<62;i++) { now+=1000; home_process(); }
    ++test_day;
    now+=2000; home_process();
    drag(342,1190,342,960); tap(475,1150); tap(342,550);
    assert(active->controls.panel==RC_PAGE_SETTINGS);
    assert(active->session_turns==1 && active->session_ms==64000);
    assert(reading_days_recent(&active->days,test_day,days));
    assert(days[28]==62 && days[29]==2);
    tap(302,1024); assert(active->controls.panel==RC_PAPER);
    tap(119,716); assert(!active->settings.paper);
    tap(341,716); assert(active->settings.paper==PAPER_GRID && recent.paper==PAPER_GRID);
    fail_save=true;
    tap(554,716); assert(active->settings.paper==PAPER_GRID && recent.paper==PAPER_GRID);
    fail_save=false;
    tap(554,716); assert(recent.paper==PAPER_DOTS);
    tap(90,610); assert(active->controls.panel==RC_PAGE_SETTINGS && !active->reader_bg.open);
    tap(210,1144); assert(active->settings.dark);
    tap(302,1024); assert(active->controls.panel==RC_PAGE_SETTINGS && !active->reader_bg.open);
    tap(210,1144); assert(!active->settings.dark);
    tap(302,300); assert(active->controls.panel==RC_BODY);
    close_home();
    /* Custom TF reader background gallery, scope toggle, selection, composite, and night locks. */
    assert(storage_mkdirs("card/pictures/backgrounds"));
    {
        FILE *src_png=fopen("adam.png","rb");
        assert(src_png);
        unsigned char png_buf[1024];
        size_t png_n=fread(png_buf,1,sizeof png_buf,src_png);
        assert(png_n>0 && feof(src_png) && !fclose(src_png));
        assert(replace("card/pictures/backgrounds/paper.png",png_buf,png_n));
    }
    assert(home_create()); home_process(); open_at(BOOK_ROOT "/store-3.txt");
    drag(342,1190,342,960); tap(475,1150); tap(342,550); assert(active->controls.panel==RC_PAGE_SETTINGS);
    tap(302,1024); assert(active->controls.panel==RC_PAPER && active->reader_bg.count==1);
    unsigned partial_before=partial_frames;
    home_process(); /* warm thumbnail */
    assert(partial_frames==partial_before+1 && damage.x==64 && damage.y==892 &&
           damage.w==READER_BG_THUMB_W && damage.h==READER_BG_THUMB_H);
    uint32_t preview_crc=storage_crc32(active->c.bits,MOGO_PIXELS/2);
    active->dirty=true; home_process();
    assert(preview_crc==storage_crc32(active->c.bits,MOGO_PIXELS/2));
    assert(active->reader_bg.thumbs[0]!=NULL);
    tap(130,1000); /* select custom image slot 0 */
    assert(!strcmp(active->reader_bg.active_path,"card/pictures/backgrounds/paper.png") && active->reader_bg.full!=NULL);
    tap(358,818); /* toggle scope to All images */
    assert(active->reader_bg.show_all);
    tap(119,716); /* switch back to Pure White clears custom bg */
    assert(!*active->reader_bg.active_path && !active->reader_bg.full);
    tap(64,617); assert(active->controls.panel==RC_PAGE_SETTINGS);
    unsigned ref_before=refreshes;
    tap(302,1144); assert(active->settings.dark && refreshes==ref_before+1);
    /* Night locks: AA, hide_images, and turn_effect stay locked while dark. */
    uint8_t aa_saved=active->typography.current.aa, te_saved=active->typography.current.turn_effect;
    uint8_t hi_saved=active->typography.current.hide_images;
    tap(64,469); tap(342,1150); assert(active->controls.panel==RC_LAYOUT);
    tap(340,1158); assert(active->typography.current.aa==aa_saved);
    /* Book display row 4 (hide_images) stays locked in night mode. */
    tap(340,990); assert(active->controls.panel==RC_BOOK_DISPLAY);
    tap(340,1110); assert(active->typography.current.hide_images==hi_saved);
    tap(64,525); assert(active->controls.panel==RC_LAYOUT);
    /* Font size slider drag preview via fast pipe & commit. */
    {
        unsigned xfers=test_slider_transfers(), stopped=test_slider_stops(), f0=frames;
        touch(N_DOWN,342,546);
        assert(test_slider_transfers()==xfers+1 && frames==f0);
        now+=10; touch(N_MOVE,440,546);
        assert(test_slider_transfers()==xfers+1 && frames==f0);
        now+=12; home_process();
        assert(test_slider_transfers()==xfers+2 && frames==f0);
        touch(N_UP,440,546);
        assert(test_slider_stops()==stopped+1 && frames>f0);
    }
    assert(active->format_pending && menu_format(active)->font_px>50);
    tap(64,445); tap(475,1150); tap(546,544); assert(active->controls.panel==RC_REFRESH_SETTINGS);
    tap(340,780); assert(active->typography.current.turn_effect==te_saved);
    /* The area below the two refresh options must ignore taps. */
    {
        unsigned r0=refreshes;
        assert(rc_hit(RC_REFRESH_SETTINGS,340,900)==RC_NONE);
        tap(340,900);
        const int x[] = {96, 342, 540};
        for (unsigned i=0; i<sizeof x/sizeof *x; ++i) {
            assert(rc_hit(RC_REFRESH_SETTINGS,x[i],950)==RC_NONE);
            tap(x[i],950);
        }
        assert(active->typography.current.turn_effect==te_saved);
        assert(active->controls.panel==RC_REFRESH_SETTINGS && refreshes==r0);
    }
    /* Restore daytime & default font_px for subsequent tests, then exit to the opening view. */
    tap(342,550); tap(302,1144); assert(!active->settings.dark);
    reader_format_t restored=active->typography.current;
    restored.font_px=READER_PX_DEFAULT;
    assert(commit_format(&restored));
    view_t source=active->opened_from;
    tap(64,469); tap(610,1150); assert(active->view==source && !active->book);
    close_home();
    assert(home_create()); home_process(); open_at(BOOK_ROOT "/store-3.txt");
    assert(active->settings.paper==PAPER_DOTS || active->settings.paper==PAPER_WHITE);
    assert(!active->session_turns && !active->session_ms);
    assert(active->book->progress.turns==1 && active->book->progress.read_ms==64000);
    close_home();
}


static point_t cell(unsigned i) {
    assert(i<active->map.count);
    book_layout_glyph_t g=active->map.cells[i];
    return (point_t){g.x+g.width/2,g.y+g.height/2};
}
static void hold_span(unsigned from,unsigned to) {
    point_t a=cell(from),b=cell(to);
    touch(N_DOWN,a.x,a.y);
    now+=600; touch(N_HOLD,a.x,a.y);
    if (active->annotation.mode==AN_EXISTING)
        assert(!active->selecting && !active->pressed && active->annotation.count);
    else assert(active->selecting);
    now+=140; touch(N_MOVE,b.x,b.y);
    touch(N_UP,b.x,b.y);
    assert(!active->selecting && active->selection.active);
}
static void choose(an_action_t cmd) {
    annotation_ui_t *a=&active->annotation;
    for (int i=0;i<a->count;i++) if (a->commands[i]==cmd) {
        mogo_rect_t r=a->buttons[i];
        tap(r.x+r.w/2,r.y+r.h/2);
        return;
    }
    assert(!"missing command");
}
static void contains(const char *path,const char *needle) {
    FILE *f=fopen(path,"rb"); assert(f);
    char buf[16384];
    size_t n=fread(buf,1,sizeof buf-1,f);
    assert(!ferror(f) && feof(f) && !fclose(f));
    buf[n]=0;
    assert(strstr(buf,needle));
}
static void check_selection_canvas(home_t *h) {
    static uint8_t expected[MOGO_PIXELS/2];
    assert(h->prior_frame && h->selection.active && !h->drag_selection.fallback);
    memcpy(expected,h->prior_frame,sizeof expected);
    mogo_canvas_t full={.bits=expected};
    an_draw_selection((painter_t){&full,glyph},&h->annotation,&h->selection,&h->map,
                      &h->highlights,h->settings.dark,h->language_en,h->engine.valid && h->engine.vertical,
                      (mogo_rect_t){0,0,WIDTH,HEIGHT});
    assert(!memcmp(expected,h->c.bits,sizeof expected));
}
static void annotations(void) {
    const char *path=BOOK_ROOT "/notes.txt";
    FILE *f=fopen(path,"wb"); assert(f);
    assert(fputs("River bank\r\nMoon light.\n",f)>=0);
    for (int i=0;i<200;i++) assert(fputs("纸上春秋，笔底山河。",f)>=0);
    assert(!fclose(f));
    assert(replace("card/highlights/notes.txt","old",3));
    assert(replace("card/highlights/notes-X7P-1.txt.tmp","foreign",7));
    assert(home_create()); home_process(); open_at(path);
    home_t *h=active;
    highlights_t *hl=&h->highlights;
    annotation_ui_t *a=&h->annotation;
    point_t start=cell(23),far=cell(80),near=cell(26);
    unsigned sent=test_slider_transfers(),normal=frames,cleaned=full_completed;
    touch(N_DOWN,start.x,start.y);
    now+=600; touch(N_HOLD,start.x,start.y);
    assert(test_slider_transfers()==sent+1 && frames==normal && h->selecting);
    now+=8; touch(N_MOVE,far.x,far.y);
    assert(h->selection.focus==80 && test_slider_transfers()==sent+1);
    now+=14; home_process();
    assert(test_slider_transfers()==sent+2 && frames==normal);
    check_selection_canvas(h);
    int old_gray=mogo_gray(&h->c,far.x,far.y);
    now+=22; touch(N_MOVE,near.x,near.y);
    assert(h->selection.focus==26 && test_slider_transfers()==sent+3 && frames==normal);
    assert(mogo_gray(&h->c,far.x,far.y)==15-old_gray);
    check_selection_canvas(h);
    unsigned positions[]={22,28,23,60,36,30,96,24};
    for (size_t i=0;i<sizeof positions/sizeof *positions;i++) {
        point_t to=cell(positions[i]);
        now+=22; touch(N_MOVE,to.x,to.y);
        assert(frames==normal);
        check_selection_canvas(h);
    }
    sent=test_slider_transfers();
    touch(N_CANCEL,near.x,near.y);
    assert(!h->selection.active && !h->selecting && frames==normal+1);
    assert(damage.y<=far.y && damage.y+damage.h>far.y);
    test_slider_set_cold(true);
    touch(N_DOWN,start.x,start.y);
    now+=600; touch(N_HOLD,start.x,start.y);
    assert(h->selecting && frames==normal+2 && test_slider_transfers()==sent);
    touch(N_UP,near.x,near.y);
    assert(h->selection.focus==26 && a->mode==AN_NEW && a->count);
    tap(220,720);
    test_slider_set_cold(false);
    hold_span(2,2);
    /* Cancellation, cold fallback and stationary lookup do not flash. */
    assert(full_completed==cleaned && !full_queued);
    assert(!strcmp(h->selection.query,"River") && a->count==2);
    choose(AN_LOOKUP); assert(h->show_entry); tap(305,400); assert(!h->show_entry);
    /* First send a real DU reversal. A later tap closes the menu and must
     * re-drive the discarded text even though it is white in both frames. */
    for (unsigned pass=0;pass<2;pass++) {
        normal=frames;
        sent=test_slider_transfers();
        unsigned before_polish=polish_frames;
        polish_retry=pass!=0;
        polish_hit=pass?cell(1):far;
        polish_skip=start;
        touch(N_DOWN,start.x,start.y);
        now+=600; touch(N_HOLD,start.x,start.y);
        now+=30; touch(N_MOVE,polish_hit.x,polish_hit.y);
        now+=30; touch(N_MOVE,near.x,near.y);
        assert(test_slider_transfers()>=sent+3);
        sent=test_slider_transfers();
        unsigned stops=test_slider_stops();
        touch(N_UP,near.x,near.y);
        assert(frames==normal && a->mode==AN_NEW && a->count && polish_frames==before_polish);
        assert(test_slider_transfers()==sent+1 && test_slider_stops()==stops+1);
        mogo_rect_t menu=test_slider_strip();
        assert(menu.h<=100 && menu.y<=a->buttons[0].y && menu.y+menu.h>=a->buttons[0].y+84);
        check_selection_canvas(h);
        now+=100; home_process();
        assert(frames==normal && a->mode==AN_NEW && test_slider_transfers()==sent+1);
        tap(220,720);
        assert(frames==normal+1+pass && !polish_count && polish_frames==before_polish+1+pass);
        assert(!h->du_restore.w && damage.y<=menu.y && damage.y+damage.h>=menu.y+menu.h);
        assert(!full_queued && full_completed==cleaned && damage.h<HEIGHT);
        polish_retry=false;
    }
    unsigned after_polish=polish_frames;
    hold_span(23,26);
    tap(220,720);
    assert(polish_frames==after_polish && !polish_count);
    /* A rejected menu transfer must recover the menu and the selection. */
    normal=frames;
    touch(N_DOWN,start.x,start.y);
    now+=600; touch(N_HOLD,start.x,start.y);
    now+=30; touch(N_MOVE,near.x,near.y);
    test_slider_set_cold(true);
    touch(N_UP,near.x,near.y);
    test_slider_set_cold(false);
    assert(frames==normal+1 && a->mode==AN_NEW && a->count && !h->du_restore.w);
    assert(damage.y<=a->buttons[0].y && damage.y+damage.h>=a->buttons[0].y+84);
    tap(220,720);
    /* Lift before the next preview. Send the final delta and the menu
     * through DU, without a normal frame between selection and save. */
    start=cell(1); near=cell(13); normal=frames;
    touch(N_DOWN,start.x,start.y);
    now+=600; touch(N_HOLD,start.x,start.y);
    now+=30; touch(N_MOVE,far.x,far.y);
    assert(frames==normal && !full_queued && full_completed==cleaned);
    sent=test_slider_transfers();
    now+=5; touch(N_UP,near.x,near.y);
    assert(frames==normal && full_completed==cleaned && !full_queued);
    assert(test_slider_transfers()>=sent+2 && test_slider_strip().h<=100);
    check_selection_canvas(h);
    assert(a->mode==AN_NEW && a->count==2 && !h->selecting);
    assert(!strcmp(h->selection.query,"River bank\nMoon"));
    fail_card=true; choose(AN_ADD);
    assert(!hl_count(hl) && a->mode==AN_NEW && !hl->index);
    fail_card=false; choose(AN_ADD);
    assert(hl_count(hl)==1 && !hl->pending && a->mode==AN_SAVED);
    assert(full_completed==cleaned && !full_queued);
    assert(hl->index->entries[0].end==16 && hl->index->slot==2);
    contains(hl->output,"River bank\nMoon");
    contains(hl->output,"2026-12-21 12:15");
    contains("card/highlights/notes.txt","old");
    contains("card/highlights/notes-X7P-1.txt.tmp","foreign");
    choose(AN_NOTE); assert(a->mode==AN_EDITOR);
    // T9 nihao (64426); block save until composition is committed.
    unsigned digits[]={6,4,4,2,6};
    for (unsigned i=0;i<5;i++) tap(150+150*((digits[i]-1)%3),900+78*((digits[i]-1)/3));
    assert(ui_keyboard_pending());
    tap(595,108); assert(a->mode==AN_EDITOR);
    tap(106,820); assert(!strcmp(a->draft,"你好"));
    tap(236,710); tap(470,1151);
    tap(51,902); assert(!strcmp(a->draft,"你好q"));
    unsigned before_down=frames;
    touch(N_DOWN,620,1054);
    assert(frames==before_down);
    now+=500; home_process();
    assert(frames==before_down+1 && damage.y<NOTE_TOP);
    now+=120; home_process(); touch(N_UP,620,1054);
    assert(!strcmp(a->draft,"你") && a->repeated);
    tap(51,902); assert(!strcmp(a->draft,"你q"));
    tap(53,354); tap(51,902); assert(!strcmp(a->draft,"q你q"));
    fail_card=true; tap(600,110); assert(a->mode==AN_EDITOR && !strcmp(a->draft,"q你q"));
    fail_card=false; fail_export=true; tap(600,110);
    assert(a->mode==AN_NONE && hl->pending && hl_count(hl)==1);
    fail_export=false;
    close_home();
    assert(home_create()); home_process(); open_at(path);
    h=active; hl=&h->highlights; a=&h->annotation;
    assert(!hl->pending);
    contains(hl->output,"注释：q你q");
    cleaned=full_completed;
    hold_span(3,3); assert(a->mode==AN_EXISTING && a->count==4);
    choose(AN_REDO); assert(a->mode==AN_ADJUST && full_completed==cleaned);
    book_layout_glyph_t last=h->map.cells[h->selection.focus];
    point_t end=cell(19);
    sent=test_slider_transfers();
    drag(last.x+last.width,last.y+last.height,end.x,end.y);
    assert(test_slider_transfers()>sent);
    assert(full_completed==cleaned && damage.h>0 && damage.h<HEIGHT && !full_queued);
    assert(a->mode==AN_EXISTING && hl_count(hl)==1 && hl->index->entries[0].end==22);
    contains(hl->output,"River bank\nMoon light");
    contains(hl->output,"q你q");
    tap(220,720); assert(a->mode==AN_NONE);
    hold_span(22,80);
    assert(a->count==1 && !h->selection.dict_eligible);
    choose(AN_ADD); tap(224,620);
    assert(hl_count(hl)==2);
    unsigned saved=9;
    assert(hl_change(hl,h->book,&h->src,0,12,h->map.source[26].end,-1,&saved));
    assert(hl_count(hl)==1 && saved==0 && hl->index->entries[0].start==0);
    contains(hl->output,"q你q");
    char old[320]; strcpy(old,hl->output);
    assert(replace(old,"user edited",11));
    assert(hl_note(hl,h->book,0,"second"));
    assert(strcmp(old,hl->output));
    contains(old,"user edited");
    contains(hl->output,"second");
    char too_long[HL_NOTE+2]; memset(too_long,'x',sizeof too_long-1); too_long[sizeof too_long-1]=0;
    assert(!hl_note(hl,h->book,0,too_long));
    for (unsigned i=82;i<100;i+=2)
        assert(hl_change(hl,h->book,&h->src,0,h->map.source[i].start,h->map.source[i].end,-1,&saved));
    assert(hl_count(hl)==10);
    drag(342,1190,342,960); tap(80,1150); tap(550,192);
    assert(h->controls.panel==RC_HL);
    tap(585,112); assert(h->controls.panel==RC_HL_EDIT);
    tap(230,360); tap(590,1100); tap(166,1015);
    assert(hl->selected==5);
    tap(455,1018); assert(h->controls.panel==RC_HL_CONFIRM);
    fail_card=true; tap(455,670);
    assert(h->controls.panel==RC_HL_CONFIRM && hl_count(hl)==10 && hl->selected==5);
    fail_card=false; tap(455,670); assert(hl_count(hl)==5 && h->controls.panel==RC_HL);
    unsigned target=hl->index->entries[2].start;
    tap(222,650);
    assert(h->controls.panel==RC_BODY && h->book->progress.pos.offset==target);
    unsigned tc=0;
    while (tc<h->map.count && h->map.source[tc].end<=target) ++tc;
    assert(tc<h->map.count);
    hold_span(tc,tc); choose(AN_DELETE);
    assert(hl_count(hl)==4);
    char lastfile[320]; strcpy(lastfile,hl->output);
    assert(hl_begin_select(hl)); hl_select(hl,0,4);
    assert(hl_remove_selected(hl,h->book) && !hl_count(hl));
    assert(access(lastfile,F_OK) && errno==ENOENT);
    contains(old,"user edited");
    assert(hl_change(hl,h->book,&h->src,0,h->map.source[0].start,h->map.source[0].end,-1,&saved));
    char index_path[160]; strcpy(index_path,hl->path);
    corrupt(index_path);
    assert(!hl_remove(hl,h->book,0) && hl_count(hl)==1);
    close_home();
    assert(home_create()); home_process(); open_at(path);
    assert(active->highlights.error && !hl_count(&active->highlights));
    hold_span(0,0); choose(AN_ADD); assert(!hl_count(&active->highlights));
    ++session; home_process(); assert(active->view==SHELF && !active->selection.active);
    close_home();
}


static void annotation_formats(void) {
    const char *names[]={"utf8","little","big","gbk","gb18030","big5","epub"};
    for (unsigned i=0;i<7;i++) {
        char source[100],path[100];
        snprintf(source,sizeof source,"%s.txt",names[i]);
        snprintf(path,sizeof path,BOOK_ROOT "/%s.%s",names[i],i==6?"epub":"txt");
        if (i==6) strcpy(path,BOOK_ROOT "/authored.epub");
        else assert(rename(source,path)==0);
        assert(home_create()); home_process(); open_at(path);
        highlights_t *h=&active->highlights;
        jump(active,mogo_chapter_start(&active->src,i==6?0:1));
        home_process();
        const mogo_page_map_t *m=&active->map;
        assert(m->count>4);
        unsigned last=i==6?3:9;
        hold_span(0,last);
        char expected[256];
        strcpy(expected,active->selection.query);
        assert(strstr(expected,i==6?"序言":"第一章"));
        if (i!=6) assert(strchr(expected,'\n'));
        unsigned first=m->source[0].start,end=m->source[last].end;
        choose(AN_ADD);
        assert(hl_count(h)==1 && !h->pending);
        hl_entry_t *e=h->index->entries;
        assert(e->start==first && e->end==end && !strcmp(hl_text(h->index,e->quote),expected));
        contains(h->output,expected);
        tap(202,700);
        active->settings.size=(active->settings.size+1)%3;
        active->dirty=true; home_process();
        hold_span(0,0);
        assert(active->annotation.mode==AN_EXISTING);
        assert(!strcmp(expected,active->selection.query));
        tap(202,700);
        char backup[340],original[320];
        snprintf(backup,sizeof backup,"%s.old",h->path);
        assert(!rename(h->path,backup));
        strcpy(original,h->output);
        close_home();
        assert(home_create()); home_process(); open_at(path);
        h=&active->highlights;
        assert(hl_count(h)==1 && !h->error && !access(h->path,F_OK) && access(backup,F_OK));
        assert(h->index->entries->start==first && h->index->entries->end==end);
        assert(!strcmp(hl_text(h->index,h->index->entries->quote),expected));
        if (!i) {
            char copy[4096];
            FILE *exported=fopen(original,"rb"); assert(exported);
            size_t n=fread(copy,1,sizeof copy,exported);
            assert(n && feof(exported) && !fclose(exported));
            // An interrupted acknowledgement can be replayed after reboot.
            fail_ack=true;
            assert(hl_note(h,active->book,0,"interrupted") && h->pending && !h->index->synced);
            contains(original,"interrupted");
            fail_ack=false; close_home();
            assert(home_create()); home_process(); open_at(path); h=&active->highlights;
            assert(h->index->synced && !h->pending);
            assert(replace(original,copy,n));
            close_home();
            assert(home_create()); home_process(); open_at(path); h=&active->highlights;
            char check[4097]; exported=fopen(original,"rb"); assert(exported);
            assert(fread(check,1,sizeof check,exported)==n && !memcmp(copy,check,n) && !fclose(exported));
            // Cross-file export failure followed by idle retry, no duplicate entry.
            fail_export=true;
            assert(hl_note(h,active->book,0,"retry") && h->pending);
            fail_export=false;
            now+=30100; home_process();
            assert(!h->pending && hl_count(h)==1);
            contains(h->output,"retry");
            assert(strcmp(h->output,original));
            strcpy(original,h->output);
            ++session;
            assert(!hl_remove(h,active->book,0));
            contains(original,"retry");
            home_process(); assert(active->view==SHELF);
        } else if (i==1) {
            FILE *book=fopen(path,"r+b"); assert(book);
            assert(!fseek(book,-1,SEEK_END));
            int byte=fgetc(book);
            assert(byte!=EOF && !fseek(book,-1,SEEK_END) && fputc(byte^1,book)!=EOF && !fclose(book));
            assert(!hl_remove(h,active->book,0));
            contains(original,expected);
        } else if (i==6) {
            hold_span(0,0); choose(AN_NOTE);
            assert(active->annotation.mode==AN_EDITOR);
            touch(N_DOWN,170,903);
            ++session; home_process(); touch(N_UP,170,903);
            assert(!ui_keyboard_layout_id() && !active->selection.active && active->view==SHELF);
        }
        close_home();
    }
    puts("PASS highlights: 6 encodings + EPUB, source intervals, reflow, edit, merge, notes, T9, export recovery, stale files and card changes");
}

static void shelf_book(const char *path) {
    FILE *f=fopen(path,"wb");
    assert(f && fputs("第一章\n读书测试。\n",f)>=0 && !fclose(f));
}
static void shelf_go_back(void) { home_key(false,true); home_process(); }
static int picked(shelf_t *s) { return book_shelf_selected_count(s->store.items,s->store.count); }
static bool cancel_probe(void *ctx) {
    unsigned *calls=ctx;
    return ++*calls>=8;
}
static void shelf_regression(void) {
    assert(!mkdir("library",0700) && !chdir("library"));
    assert(storage_mkdirs(BOOK_ROOT "/A/deep") && storage_mkdirs(BOOK_ROOT "/AB"));
    assert(storage_mkdirs(BOOK_ROOT "/.private"));
    const char *index=STORAGE_SD_ROOT "/.mogo-x7p/shelf.bin";
    const char *source=BOOK_ROOT "/A/deep/重庆.txt";
    shelf_book(source); shelf_book(BOOK_ROOT "/AB/重庆.TXT");
    shelf_book(BOOK_ROOT "/.private/重庆.txt"); shelf_book(BOOK_ROOT "/.hidden.txt");
    shelf_book(BOOK_ROOT "/skip.pdf");
    for (int i=0;i<12;i++) {
        char path[64];
        snprintf(path,sizeof path,BOOK_ROOT "/Book%02d.txt",i);
        shelf_book(path);
    }
    shelf_book(BOOK_ROOT "/007.EPUB");
    assert(home_create()); home_process();
    shelf_t *s=&active->shelf;
    shelf_store_t scan_copy={0};
    unsigned checks=0;
    shelf_store_probe(&scan_copy,BOOK_ROOT,index,active->settings.books,cancel_probe,&checks);
    assert(checks==8 && scan_copy.incomplete && !scan_copy.volume_revision);
    shelf_store_release(&scan_copy);
    /* No mini-library on the dashboard. The idle pass must own neither
     * the catalog nor the visible frame after staging the first page. */
    dashboard_t original_dash=active->dashboard;
    bool original_ready=active->deck.ready;
    active->dashboard.grid.count=0;
    active->deck.ready=true;
    active->dash_at=now;
    unsigned prior_frames=frames,prior_writes=writes;
    assert(!probe_shelf(active));
    now+=1000;
    idle_probe_t expired={active,now-SHELF_PROBE_MS};
    assert(stop_shelf_probe(&expired));
    discard_shelf_cache(active);
    assert(warm_tabs(active) && active->shelf_cache && active->shelf_probed);
    assert(!s->store.items && !probe_shelf(active));
    int idle_steps=0;
    while (shelf_cache_prime(active->shelf_cache,STORAGE_SD_ROOT)) assert(++idle_steps<=18);
    assert(idle_steps>=shelf_rows(s));
    shelf_t idle_view={.prefs=s->prefs};
    assert(!shelf_cache_restore_store(&idle_view,&active->shelf_cache,active->settings.books));
    shelf_store_scan(&idle_view.store,BOOK_ROOT,index,active->settings.books);
    shelf_filter(&idle_view);
    shelf_cache_restore(&idle_view,&active->shelf_cache);
    for (int i=0;i<shelf_rows(&idle_view);i++) assert(idle_view.store.covers[i].pixels);
    shelf_store_release(&idle_view.store);
    assert(frames==prior_frames && writes==prior_writes);
    active->dashboard=original_dash;
    active->deck.ready=original_ready;
    discard_shelf_cache(active);
    shelf_store_scan(&scan_copy,BOOK_ROOT,index,active->settings.books);
    mogo_host_available=2u*1024*1024;
    shelf_cache_seed(&active->shelf_cache,s,&scan_copy);
    assert(!active->shelf_cache);
    mogo_host_available=SIZE_MAX;
    shelf_cache_seed(&active->shelf_cache,s,&scan_copy);
    shelf_store_release(&scan_copy);
    assert(active->shelf_cache && !s->store.items);
    unsigned old_frames=frames;
    int steps=0;
    while (shelf_cache_prime(active->shelf_cache,STORAGE_SD_ROOT)) assert(++steps<=18);
    assert(steps>=shelf_rows(s) && frames==old_frames);
    shelf_t probe={.prefs=s->prefs};
    shelf_store_scan(&probe.store,BOOK_ROOT,index,active->settings.books);
    shelf_filter(&probe);
    shelf_cache_restore(&probe,&active->shelf_cache);
    for (int i=0;i<shelf_rows(&probe);i++) assert(probe.store.covers[i].pixels);
    uint8_t *first_cover=probe.store.covers[0].pixels;
    shelf_prepare(&probe);
    assert(probe.store.covers[0].pixels==first_cover);
    shelf_cache_seed(&active->shelf_cache,s,&probe.store);
    shelf_store_release(&probe.store);
    steps=0;
    while (shelf_cache_prime(active->shelf_cache,STORAGE_SD_ROOT)) assert(++steps<=18);
    ++file_revision;
    shelf_store_scan(&probe.store,BOOK_ROOT,index,active->settings.books);
    shelf_filter(&probe);
    shelf_cache_restore(&probe,&active->shelf_cache);
    for (int i=0;i<shelf_rows(&probe);i++) assert(!probe.store.covers[i].pixels);
    shelf_store_release(&probe.store);
    tap(250,1160);
    assert(library(active) && s->visible==15 && s->store.folder_count==2 && !s->store.damaged);
    assert(access(index,F_OK) && (s->mask&BOOK_SEARCH_INITIAL_OTHER));
    uint8_t *packed=s->store.covers[1].pixels;
    book_shelf_entry_t *cached_items=s->store.items;
    assert(packed && cached_items);
    tap(450,1160);
    assert(active->shelf_cache && !s->store.items);
    tap(250,1160);
    assert(!active->shelf_cache && s->store.covers[1].pixels==packed && s->store.items==cached_items);
    /* Settings pauses the shelf. Its next tab is selected after resume,
     * before home_process gets a chance to restore the parked catalog. */
    for (int tab=0;tab<=2;tab++) {
        home_select_tab(3);
        assert(opened_page==N_SETTINGS && active->shelf_cache && !s->store.items);
        assert(!shelf_cache_take(s));
        home_pause();
        opened_page=N_HOME_VIEW;
        home_resume();
        home_select_tab(tab);
        home_process();
        if (tab!=1) tap(250,1160);
        assert(library(active) && s->visible==15 && s->store.folder_count==2);
        assert(s->store.items==cached_items && s->store.covers[1].pixels==packed);
    }
    /* Replace a pending shelf selection before it can scan or paint. */
    tap(450,1160);
    home_select_tab(1);
    home_select_tab(0);
    home_process();
    tap(250,1160);
    assert(library(active) && s->visible==15 && s->store.items==cached_items);
    assert(s->store.covers[1].pixels==packed);
    /* A volume write must discard the parked catalog and rescan, while still reusing verified covers. */
    tap(450,1160);
    assert(active->shelf_cache && !s->store.items);
    ++volume_revision;
    tap(250,1160);
    assert(!active->shelf_cache && s->store.covers[1].pixels==packed && s->visible==15);
    /* A scan can reuse the old ID for a different book. Simulate that
     * permutation, a replacement, and a newly discovered title together. */
    shelf_cache_t *saved=shelf_cache_take(s);
    assert(saved);
    book_shelf_entry_t swap=s->store.items[0];
    s->store.items[0]=s->store.items[1];
    s->store.items[1]=swap;
    s->store.items[0].art_id=101;
    s->store.items[1].size++;
    s->store.items[2].modified++;
    strcpy(s->store.items[3].path,BOOK_ROOT "/new.txt");
    shelf_cache_restore(s,&saved);
    assert(!saved && s->store.covers[0].pixels==packed && s->store.covers[0].id==101);
    for (int i=1;i<=3;i++) assert(!s->store.covers[i].pixels);
    tap(250,1160);
    tap(450,1160);
    home_trim_cache();
    assert(!active->shelf_cache);
    tap(250,1160);
    tap(450,1160);
    assert(active->shelf_cache);
    session++;
    home_process();
    assert(!active->shelf_cache);
    tap(250,1160);
    tap(424,120); tap(521,1140); tap(620,800);
    assert(s->visible==1 && !strcmp(s->prefix,"#"));
    tap(90,221);
    assert(library(active) && active->failed && s->visible==1 && s->store.items);
    shelf_go_back();
    assert(s->visible==15);
    tap(130,125); assert(s->panel==SH_FOLDERS);
    tap(220,493); assert(s->visible==1 && !strcmp(s->store.items[0].path,source));
    tap(424,120); assert(s->panel==SH_INITIALS && (s->mask&(1u<<2)) && (s->mask&(1u<<25)));
    tap(60,884); assert(!*s->prefix);
    tap(248,884); tap(248,1060); assert(!strcmp(s->prefix,"CQ") && s->visible==1);
    tap(516,800); assert(s->panel==SH_SEARCH && !strcmp(s->draft,"CQ"));
    tap(126,425); assert(!s->draft[0]);
    keyboard_active=true;
    unsigned before_hint=frames;
    assert(ui_keyboard_hint_press(300,900,shelf_keyboard_top(s)));
    home_keyboard_redraw();
    home_process();
    assert(frames==before_hint+1 && !ui_keyboard_pending() && !s->draft[0]);
    assert(ui_keyboard_hint_release(true,now));
    home_keyboard_redraw();
    home_process();
    assert(frames==before_hint+2 && !ui_keyboard_pending());
    tap(300,900);
    keyboard_active=false;
    assert(ui_keyboard_pending()); tap(575,120);
    assert(s->panel==SH_SEARCH);
    tap(126,425); assert(!ui_keyboard_pending());
    assert(ui_text_edit_insert(&s->edit,"chongqing")); tap(575,120);
    assert(s->visible==1 && !*s->prefix && !strcmp(s->query,"chongqing") && !ui_keyboard_layout_id());
    tap(90,221); assert(active->view==READING && !s->store.items);
    shelf_go_back(); assert(library(active) && s->visible==1 && s->store.items[0].recent);
    touch(N_DOWN,96,222); touch(N_HOLD,96,222); touch(N_UP,96,222);
    assert(s->panel==SH_DETAIL && picked(s)==1);
    touch(N_DOWN,260,848); touch(N_UP,320,848);
    assert(s->panel==SH_DETAIL && access(index,F_OK));
    /* Detail card bottom buttons: [0]=Close(108,848), [1]=Fav(264,848), [2]=Clear/Restore(420,848), [3]=Delete(576,848). */
    tap(264,848); assert(s->panel==SH_BOOKS && s->store.items[0].favorite && !picked(s));
    shelf_go_back(); shelf_go_back();
    assert(!*s->category && s->visible==15 && s->store.items[0].favorite);
    assert(!s->store.items[1].favorite);
    tap(608,120); assert(s->bulk);
    tap(328,182); assert(s->sort==BOOK_SHELF_SORT_RECENT && s->store.items[0].recent);
    tap(328,182); assert(s->sort==BOOK_SHELF_SORT_ADDED);
    tap(328,182); assert(s->sort==BOOK_SHELF_SORT_NAME);
    tap(548,182); assert(picked(s)==7);
    home_key(false,false); home_process(); assert(s->page==1);
    tap(125,302); assert(picked(s)==8);
    /* Bulk 4-action dock: col 0=Classify(112,1150), col 1=Clear(265,1150), col 2=Hide(418,1150), col 3=Delete(571,1150). */
    char stale[STORAGE_PATH_MAX];
    strcpy(stale,s->store.items[7].path);
    assert(!rename(stale,"removed.txt"));
    tap(418,1150); assert(s->panel==SH_CONFIRM);
    tap(491,1115); assert(s->failed && picked(s)==8);
    assert(!rename("removed.txt",stale));
    fail_card=true;
    tap(491,1115); assert(s->failed && picked(s)==8 && !s->store.items[1].hidden);
    fail_card=false;
    tap(193,1115); assert(s->panel==SH_BOOKS);
    tap(480,182); assert(picked(s)==0); /* Clear selection */
    home_key(true,false); home_process(); assert(s->page==0);
    /* Hide 1 book via Manage Shelf dock col 2 (418,1150) + confirm sheet. */
    tap(125,260); assert(picked(s)==1);
    tap(418,1150); assert(s->panel==SH_CONFIRM);
    tap(193,1115); assert(s->visible==15 && picked(s)==1);
    tap(418,1150); tap(491,1115); assert(s->visible==14 && !picked(s) && !access(source,F_OK));
    shelf_go_back();
    close_home();
    assert(!rename(index,STORAGE_SD_ROOT "/.mogo-x7p/shelf.bin.old"));
    assert(home_create()); home_process(); tap(250,1160);
    s=&active->shelf;
    assert(!s->store.damaged && s->visible==14 && !access(index,F_OK));
    tap(122,120); tap(250,392); assert(s->hidden && s->visible==1);
    assert(s->store.items[0].favorite);
    touch(N_DOWN,96,222); touch(N_HOLD,96,222); touch(N_UP,96,222);
    assert(s->panel==SH_DETAIL);
    tap(420,848); assert(s->panel==SH_CONFIRM);
    tap(491,1115); assert(s->visible==0);
    shelf_go_back(); assert(s->visible==15 && !s->hidden);
    /* Category management end-to-end: dropdown -> New category -> Add books -> Rename -> Reorder -> Delete preview & exec. */
    tap(122,120); assert(s->panel==SH_FOLDERS);
    /* Dropdown has 5 items (All, Uncat, Hidden, A, AB): box h = 16 + 5*83 + 128 = 559, y=158..717.
     * New category is at y=589..653; Manage categories is at y=653..717. */
    tap(200,620); assert(s->panel==SH_CAT_EDIT && !s->cat_renaming);
    assert(ui_text_edit_insert(&s->cat_input,"SciFi"));
    tap(620,108); /* Checkmark -> creates SciFi and opens SH_CAT_BOOKS ("Add to SciFi") */
    assert(s->panel==SH_CAT_BOOKS && !strcmp(s->cat_dest,"SciFi") && s->store.folder_count==3);
    assert(s->store.covers[0].pixels && s->store.covers[0].id==s->store.items[shelf_cat_visible_item(s,0)].art_id);
    tap(150,420); assert(picked(s)==1); /* Select first uncategorized book */
    tap(490,1148); /* Submit "Add 1" -> moves book into /books/SciFi and views SciFi! */
    assert(s->panel==SH_BOOKS && !strcmp(s->category,BOOK_ROOT "/SciFi") && s->visible==1);
    /* Open Manage categories -> Reorder -> Rename -> Delete preview & execute. */
    tap(122,120); assert(s->panel==SH_FOLDERS);
    tap(200,740); /* 6 items -> box h = 16 + 6*83 + 128 = 642, y=158..800, Manage at 736..800 */
    assert(s->panel==SH_CAT_LIST && !s->cat_picker);
    /* Row 2 is SciFi (y=224+2*104=432..536); tap ellipsis x=620 -> SH_CAT_ACTIONS. */
    tap(620,480); assert(s->panel==SH_CAT_ACTIONS && !strcmp(s->cat_source,"SciFi"));
    /* Reorder up: btn 2 (y=332+224=556..644) -> SH_CAT_ORDER -> Up (342,412). */
    tap(342,600); assert(s->panel==SH_CAT_ORDER);
    tap(342,412); assert(!strcmp(s->store.folders[1],"SciFi"));
    shelf_go_back(); assert(s->panel==SH_CAT_ACTIONS);
    /* Rename SciFi -> Novel: btn 1 (y=444..532). */
    tap(342,488); assert(s->panel==SH_CAT_EDIT && s->cat_renaming);
    s->cat_draft[0]=0; s->cat_input.cursor=0;
    assert(ui_text_edit_insert(&s->cat_input,"Novel"));
    tap(620,108); assert(s->panel==SH_CAT_LIST && !strcmp(s->store.folders[1],"Novel"));
    /* Delete Novel via preview: row 1 ellipsis (y=224+104=328..432) -> btn 3 (y=668..756) -> Move & Delete (490,890). */
    tap(620,380); assert(s->panel==SH_CAT_ACTIONS && !strcmp(s->cat_source,"Novel"));
    tap(342,712); assert(s->panel==SH_CAT_PREVIEW && s->cat_plan.moves==1 && s->cat_plan.error==FT_OK);
    tap(490,890); assert(s->panel==SH_CAT_LIST && s->store.folder_count==2);
    shelf_go_back(); assert(s->panel==SH_BOOKS && s->visible==15);
    /* Shelf multi-select ("Select") -> Review selected -> Classify picker. */
    tap(516,120); assert(s->selecting && !s->bulk);
    tap(112,322); assert(picked(s)==1);
    tap(170,1148); assert(s->panel==SH_CAT_BOOKS && s->cat_review);
    shelf_go_back(); assert(s->panel==SH_BOOKS && s->selecting);
    tap(490,1148); assert(s->panel==SH_CAT_LIST && s->cat_picker);
    shelf_go_back(); shelf_go_back(); assert(!s->selecting);
    tap(424,120); tap(516,800); assert(ui_keyboard_layout_id());
    touch(N_DOWN,174,901); session++; home_process(); touch(N_UP,174,901);
    assert(!ui_keyboard_layout_id() && s->panel==SH_BOOKS && !s->query[0]);
    tap(608,120); tap(100,260);
    session++;
    assert(!shelf_store_change(&s->store,SHELF_HIDDEN,true));
    home_process(); assert(!picked(s));
    tap(608,120); tap(100,260);
    FILE *changed=fopen(s->store.items[0].path,"ab");
    assert(changed && fputs("new",changed)>=0 && !fclose(changed));
    tap(418,1150); tap(491,1115); assert(s->failed && picked(s)==1);
    shelf_go_back(); shelf_go_back(); tap(250,1160);
    tap(608,120); tap(100,260); corrupt(index);
    tap(418,1150); tap(491,1115); assert(s->failed && picked(s)==1);
    shelf_go_back(); shelf_go_back(); tap(250,1160);
    assert(s->store.damaged && s->visible==15);
    tap(608,120); tap(100,260); tap(418,1150); tap(491,1115); assert(s->failed && picked(s)==1);
    shelf_go_back(); shelf_go_back(); tap(450,1160); assert(active->files && active->hub && !s->store.items);
    /* Books shortcut counts depth-1 (root + category subfolders), excluding depth-2 A/deep/重庆.txt. */
    assert(active->files_home.counts[0]==14);
    tap(300,1024); assert(active->count && !active->hub && active->fm.view==FM_LIST);
    close_home();
    assert(!chdir(".."));
    assert(!mkdir("large",0700) && !chdir("large") && storage_mkdirs(BOOK_ROOT));
    for (int i=0;i<1000;i++) {
        char path[64];
        snprintf(path,sizeof path,BOOK_ROOT "/书%04d.txt",i);
        shelf_book(path);
    }
    assert(home_create()); home_process(); tap(250,1160);
    s=&active->shelf;
    assert(s->visible==1000);
    tap(610,1050); assert(s->page==111);
    tap(516,120); tap(535,218); assert(picked(s)==1);
    tap(67,1050); tap(535,218); assert(!s->page && picked(s)==10);
    tap(608,120); /* Exit select, enter bulk for 1000-book check */
    shelf_go_back(); assert(!s->selecting);
    for (int i=0;i<127;i++) {
        char path[64];
        snprintf(path,sizeof path,BOOK_ROOT "/d%d",i);
        assert(storage_mkdirs(path));
    }
    tap(250,1160); assert(s->store.incomplete && s->visible==1000);
    tap(608,120); tap(100,260); tap(418,1150); tap(491,1115);
    assert(s->failed && picked(s)==1 && !s->store.items[0].hidden);
    close_home();
    assert(!chdir(".."));
    puts("PASS shelf: 1000 titles, first and last page, incomplete scan, invalid EPUB rollback");
    puts("PASS shelf: nested folders, same titles, polyphonic initials, search, multi-page changes, readback, backup recovery, corrupt index, card swap");
}


static void gallery_regression(void) {
    assert(!chdir("photos"));
    has_art=false; has_walls=true; has_recent=false;
    walls=(wallpaper_settings_t){.standby=WALL_FIT,.shutdown=WALL_CROP,.hint=1};
    assert(home_create()); home_process();
    home_t *h=active;
    assert(home_wallpaper_settings().standby==WALL_FIT && !has_art);
    assert(!gallery_path("card","card/../flash/img.png") &&
           !gallery_path("card","card/.mogo-x7p/a.png") && !gallery_path("card","card//abc.jpg"));
    assert(!gallery_path("card","card2/test.jpg") && !gallery_filename("a.gif"));
    book_wallpaper_t image={0};
    assert(!gallery_read(&image,"card/images/oversize.jpg",session));
    assert(!gallery_read(&image,"card/images/bad.png",session));
    export_in=9;
    assert(!gallery_read(&image,"card/images/wide.png",session) && exporting && !image.image.gray);
    exporting=false;
    assert(gallery_read(&image,"card/images/wide.png",session) && image.image.width==684 &&
           image.image.gray[0]==126 && image.image.gray[image.image.width*image.image.height-1]==126);
    book_wallpaper_clear(&image);
    tap(426,1160); assert(h->files && h->view==SHELF && h->hub);
    tap(252,1023);assert(!h->hub);
    unsigned row=0;
    while (row<h->fm.count && strcmp(h->fm.items[row].name,"sample.PNG")) row++;
    assert(row<h->fm.count && row<9);
    tap(320,212+94*row+47);
    gallery_t *g=&h->photos;
    assert(h->view==PHOTOS && g->photo.image.gray && g->photo.image.width==16);
    tap(300,400); assert(!g->photo.image.gray);
    tap(65,100); assert(h->view==SHELF && !g->paths);
    gallery_open(g,STORAGE_SD_ROOT,NULL,GALLERY_ALL);
    h->view=PHOTOS; h->dirty=true; home_process();
    assert(h->view==PHOTOS && g->count==5 && !*g->paths[0]);
    tap(210,256);
    assert(g->photo.image.width==684 && g->photo.image.height==1216 && !*g->photo.path);
    drag(580,415,120,411);
    assert(g->index==1 && g->photo.image.gray && strstr(g->photo.path,"Sunset.JPEG"));
    tap(44,440); assert(!g->index && g->photo.image.gray);
    tap(609,440); assert(g->index==1 && g->photo.image.gray);
    file_revision++; home_process();
    assert(h->view==SHELF && !g->photo.image.gray && !g->paths);
    gallery_open(g,"card",NULL,GALLERY_WALL);
    assert(g->count==8 && gallery_select(g,0));
    assert(gallery_input(g,true,342,1110,0,false)==PHOTO_CHOOSE);
    fail_save=true;
    assert(!home_wallpaper_set_image(&g->photo,false) && g->photo.image.gray);
    fail_save=false;
    assert(home_wallpaper_set_image(&g->photo,true) && !g->photo.image.gray);
    assert(home_wallpaper_settings().shutdown==WALL_OFF_CROP);
    assert(!gallery_select(g,1) && !g->photo.image.gray && g->error);
    assert(gallery_select(g,3) && home_wallpaper_set_image(&g->photo,false));
    gallery_close(g);
    wallpaper_settings_t prefs=home_wallpaper_settings();
    bool off=false;
    /* Standby Custom: row 0=Change image (860), row 1=Auto rotation (950), row 2=Display (1040). */
    assert(wallpaper_tap(&prefs,&off,true,400,860)==WALL_UI_PICK_IMAGE);
    assert(wallpaper_tap(&prefs,&off,true,400,950)==WALL_UI_ROTATION);
    assert(wallpaper_choose(&prefs,&off,556,1040) && prefs.standby==WALL_ART_FIT);
    assert(home_wallpaper_apply(prefs));
    wall_order_t rot=home_wallpaper_order();
    assert(wallpaper_rotation_tap(&rot,500,220) && rot.interval==1);
    assert(wallpaper_rotation_tap(&rot,36+2*125+50,470) && rot.interval==3);
    assert(wallpaper_rotation_tap(&rot,550,600) && rot.shuffle==1);
    assert(wallpaper_rotation_tap(&rot,100,220) && !rot.interval && !rot.shuffle);
    fail_save=true;
    assert(!home_wallpaper_rotate(false) && !home_wallpaper_order().interval &&
           h->art.cache[0].image.gray && !h->art.staged);
    fail_save=false;
    assert(home_wallpaper_rotate(false) && home_wallpaper_order().interval==1);
    mogo_rect_t full={0,0,684,1216};
    assert(home_wallpaper_draw(&h->c,full,WALL_ART_FIT));
    assert(mogo_gray(&h->c,0,0)==15 && mogo_gray(&h->c,230,422)<6);
    assert(home_wallpaper_draw(&h->c,full,WALL_OFF_CROP) && mogo_gray(&h->c,0,0)<6);
    assert(!native_wallpaper_render(&h->c,FACE_LOW_BATTERY,false));
    assert(native_wallpaper_render(&h->c,FACE_STANDBY,false));
    assert(!home_wallpaper_order().used); /* no display ACK */
    home_wallpaper_presented();
    assert(native_wallpaper_render(&h->c,FACE_STANDBY,false));
    home_wallpaper_presented();
    assert(home_wallpaper_order().used==1 && !art_record.order.used);
    home_wallpaper_unlocked();
    fail_save=true; home_wallpaper_idle();
    assert(h->art.dirty && strstr(h->art.cache[0].path,"a.png"));
    fail_save=false; now+=31000; home_wallpaper_idle();
    assert(!h->art.dirty && art_record.order.used==1);
    close_home(); assert(home_create()); h=active; home_process(); home_process();
    assert(h->art.staged && strstr(h->art.cache[0].path,"a.png") && h->art.saved.order.used==1);
    assert(native_wallpaper_render(&h->c,FACE_STANDBY,false));
    home_wallpaper_presented(); home_wallpaper_unlocked(); home_wallpaper_idle();
    assert(strstr(h->art.cache[0].path,"c.jpg")); /* corrupt b.png skipped */
    assert(home_wallpaper_rotate(true) && h->art.saved.order.shuffle);
    assert(home_wallpaper_rotate(false) && wall_locks(home_wallpaper_order().interval)==2);
    assert(wall_locks(3)==3 && wall_locks(4)==5 && wall_locks(5)==10);
    parked=true;
    assert(home_wallpaper_draw(&h->c,full,WALL_OFF_CROP));
    parked=false; exporting=true;
    assert(!native_wallpaper_render(&h->c,FACE_STANDBY,false));
    assert(!home_wallpaper_draw(&h->c,full,WALL_OFF_CROP));
    g=&h->photos;
    gallery_open(g,"card",NULL,GALLERY_ALL);
    assert(g->count==1 && gallery_select(g,0) && g->photo.image.gray);
    gallery_close(g);
    exporting=false; writing=true;
    assert(!home_wallpaper_draw(&h->c,full,WALL_ART_FIT));
    writing=false; session++;
    assert(!home_wallpaper_draw(&h->c,full,WALL_OFF_CROP));
    close_home();
    strcpy(art_record.paths[0],"card/../flash/foo.jpg");
    has_walls=false;
    assert(home_create() && !home_wallpaper_settings().standby);
    /* Enabling auto-rotation before picking an image activates custom wallpaper using wallpapers/. */
    assert(home_wallpaper_set_rotation_ex(1,0,false));
    assert(home_wallpaper_settings().standby==WALL_ART_FIT && strstr(home_wallpaper_path(false),"a.png"));
    assert(home_wallpaper_order().interval==1);
    /* Switching away clears cache[0]; previewing custom wallpaper again lazily reloads it. */
    assert(home_wallpaper_apply((wallpaper_settings_t){.standby=WALL_TICKET_TRANS,.hint=1}));
    assert(!active->art.cache[0].image.gray);
    assert(home_wallpaper_draw_face(&active->c,(mogo_rect_t){36,270,288,512},WALL_ART_FIT,false,true,0,false));
    /* Fast bounded thumbnail decode and immediate input cancellation. */
    {
        cover_image_t th={0};
        bool cancelled=false;
        assert(gallery_read_thumb(&th,home_wallpaper_path(false),storage_card_session(),120,214,false,NULL,NULL,&cancelled));
        assert(!cancelled && th.gray && th.width<=120 && th.height<=214);
        mogo_free(th.gray); th=(cover_image_t){0};
        assert(!gallery_read_thumb(&th,home_wallpaper_path(false),storage_card_session(),120,214,false,always_cancel,NULL,&cancelled));
        assert(cancelled && !th.gray);
        uint8_t *ag=NULL,*aa=NULL; unsigned aw=0,ah=0;
        assert(gallery_read_alpha_thumb(home_wallpaper_path(false),storage_card_session(),120,214,NULL,NULL,&cancelled,&ag,&aa,&aw,&ah));
        assert(!cancelled && ag && aa && aw<=120 && ah<=214);
        mogo_free(ag); mogo_free(aa);
        assert(!gallery_read_alpha_thumb(home_wallpaper_path(false),storage_card_session(),120,214,always_cancel,NULL,&cancelled,&ag,&aa,&aw,&ah));
        assert(cancelled && !ag && !aa);
    }
    close_home(); has_art=false;
    assert(!chdir(".."));
    puts("PASS images: TF gallery, 50 MiB cap, streaming, interruption, custom standby/shutdown, v1, rotation and handoff");
}
static void calendar_regression(void) {
    assert(!chdir("photos"));
    has_art=has_walls=false;
    assert(home_create());
    wallpaper_settings_t p=home_wallpaper_settings();
    bool off=false;
    assert(wallpaper_choose(&p,&off,460,598) && p.standby==WALL_ALMANAC);
    assert(wallpaper_choose(&p,&off,542,860) && p.standby==WALL_MONTH);
    assert(!wallpaper_choose(&p,&off,500,190) && off);
    assert(wallpaper_choose(&p,&off,420,568) && p.shutdown==WALL_ALMANAC);
    assert(home_wallpaper_apply(p));
    close_home(); assert(home_create());
    assert(home_wallpaper_settings().standby==WALL_MONTH && home_wallpaper_settings().shutdown==WALL_ALMANAC);
    sample=(lock_face_t){.valid=true,.year=2026,.month=12,.day=31,.hour=23,.minute=58,.weekday=4,
                         .charge=lock_charge_sample(true,71,false,false)};
    mogo_canvas_t *c=&active->c;
    assert(native_wallpaper_preview(c,(mogo_rect_t){36,270,288,512},WALL_MONTH));
    assert(!native_wallpaper_render(c,FACE_STANDBY,false) && native_present(c));
    native_lock_confirm(true);
    uint32_t hash=storage_crc32(c->bits,MOGO_PIXELS/2);
    unsigned start=frames;
    sample.minute++;
    assert(native_lock_tick(c,false) && frames==start);
    sample.charge=lock_charge_sample(true,71,true,true);
    assert(native_lock_tick(c,false) && frames==start+1);
    assert(damage.x>=278 && damage.y>=12 && damage.x+damage.w<=406 && damage.y+damage.h<=64);
    sample.charge=lock_charge_sample(true,71,false,false);
    assert(native_lock_tick(c,false) && storage_crc32(c->bits,MOGO_PIXELS/2)==hash);
    sample.year++; sample.month=1; sample.day=1; sample.hour=sample.minute=0; sample.weekday=5;
    assert(!native_lock_tick(c,false));
    assert(!native_wallpaper_render(c,FACE_STANDBY,false) && native_present(c));
    native_lock_confirm(true);
    assert(native_lock_tick(c,false) && storage_crc32(c->bits,MOGO_PIXELS/2)!=hash);
    sample.year++;
    assert(!native_lock_tick(c,false)); /* manual year correction */
    sample.charge=lock_charge_sample(true,74,true,true);
    assert(!native_wallpaper_render(c,FACE_SHUTDOWN,false) && !mogo_gray(c,32,69));
    hash=storage_crc32(c->bits,MOGO_PIXELS/2);
    sample.charge=lock_charge_sample(true,74,false,false);
    native_wallpaper_render(c,FACE_SHUTDOWN,false);
    assert(storage_crc32(c->bits,MOGO_PIXELS/2)==hash);
    assert(wallpaper_choose(&p,&off,500,951) && !p.hint && home_wallpaper_apply(p));
    native_wallpaper_render(c,FACE_SHUTDOWN,false);
    assert(storage_crc32(c->bits,MOGO_PIXELS/2)!=hash);
    sample.valid=false;
    native_wallpaper_render(c,FACE_SHUTDOWN,false);
    assert(mogo_gray(c,32,69)==15);
    native_lock_leave(); close_home(); has_art=false; assert(!chdir(".."));
    puts("PASS calendar: independent standby and shutdown, persistence, midnight, badge, unavailable time");
}
static void clock_regression(void) {
    assert(!chdir("photos"));
    has_art=false; has_walls=false;
    assert(home_create());
    wallpaper_settings_t prefs=home_wallpaper_settings();
    bool off=true;
    /* Shutdown has no Minimal clock style (row 3 at y=526..611 is Calendar, not clock). */
    assert(wallpaper_choose(&prefs,&off,416,568) && prefs.shutdown==WALL_ALMANAC);
    prefs.shutdown=WALL_DEFAULT;
    off=false;
    assert(wallpaper_choose(&prefs,&off,416,671) && prefs.standby==WALL_CLOCK);
    assert(wallpaper_choose(&prefs,&off,554,860) && prefs.standby==WALL_CLOCK_WIDE);
    assert(home_wallpaper_apply(prefs));
    close_home(); assert(home_create() && home_wallpaper_settings().standby==WALL_CLOCK_WIDE);
    assert(!home_wallpaper_apply((wallpaper_settings_t){.shutdown=WALL_CLOCK}));
    assert(!home_wallpaper_apply((wallpaper_settings_t){.standby=WALL_OFF_CROP}));
    assert(!home_wallpaper_rotate(false));
    assert(!lock_badge(lock_charge_sample(false,85,true,true)));
    assert(!lock_badge(lock_charge_sample(true,99,true,false)));
    assert(!lock_badge(lock_charge_sample(true,100,false,true)));
    assert(lock_charge_sample(true,101,true,true).percent==-1);
    assert(lock_charge_sample(true,100,true,true).charging);
    assert(lock_charge_sample(true,100,true,false).full);
    mogo_canvas_t *c=&active->c;
    sample=(lock_face_t){.valid=true,.hour=23,.minute=59,.month=12,.day=31,.weekday=4,
                          .charge=lock_charge_sample(true,67,false,false)};
    assert(native_wallpaper_preview(c,(mogo_rect_t){36,270,288,512},WALL_CLOCK_WIDE));
    assert(!native_wallpaper_render(c,FACE_STANDBY,false) && !c->rotation);
    assert(native_present(c)); native_lock_confirm(true);
    unsigned base=frames;
    assert(native_lock_tick(c,false) && frames==base);
    sample.hour=0; sample.minute=0; sample.month=1; sample.day=1; sample.weekday=5;
    assert(native_lock_tick(c,false) && frames==base+1 && !c->rotation);
    assert(damage.x>=128 && damage.y>=128 && damage.x+damage.w<=528 && damage.y+damage.h<=1088);
    sample.valid=false; fail_display=true;
    assert(!native_lock_tick(c,false) && c->dirty.w);
    fail_display=false;
    assert(!native_lock_tick(c,false));
    native_wallpaper_render(c,FACE_STANDBY,false);
    assert(native_present(c)); native_lock_confirm(true);
    assert(native_lock_tick(c,false));
    prefs.standby=WALL_DEFAULT;
    assert(home_wallpaper_apply(prefs));
    assert(!native_wallpaper_render(c,FACE_STANDBY,false));
    assert(native_present(c)); native_lock_confirm(true);
    uint32_t original=storage_crc32(c->bits,MOGO_PIXELS/2);
    base=frames;
    sample.charge=lock_charge_sample(true,68,true,true);
    assert(native_lock_tick(c,false) && frames==base+1);
    assert(damage.x>=524 && damage.y>=32 && damage.x+damage.w<=652 && damage.y+damage.h<=84);
    assert(storage_crc32(c->bits,MOGO_PIXELS/2)!=original);
    sample.charge.percent=76;
    now+=59999; assert(native_lock_tick(c,false) && frames==base+1);
    /* The host glyph mock may give identical pixels for equal length text. */
    sample.charge.percent=9;
    now++; assert(native_lock_tick(c,false) && frames==base+2);
    sample.charge=lock_charge_sample(true,100,true,false);
    assert(native_lock_tick(c,false) && frames==base+3);
    sample.charge=lock_charge_sample(true,100,false,false);
    assert(native_lock_tick(c,false) && frames==base+4);
    assert(storage_crc32(c->bits,MOGO_PIXELS/2)==original);
    sample.charge=lock_charge_sample(true,70,true,true);
    native_wallpaper_render(c,FACE_SHUTDOWN,true);
    uint32_t shutdown=storage_crc32(c->bits,MOGO_PIXELS/2);
    sample.charge=(lock_charge_t){.percent=-1};
    native_wallpaper_render(c,FACE_SHUTDOWN,true);
    assert(storage_crc32(c->bits,MOGO_PIXELS/2)==shutdown);
    native_lock_leave();
    assert(!native_lock_tick(c,false));
    close_home(); has_art=false; assert(!chdir(".."));
    puts("PASS clock: orientation, midnight, invalid time, retry, charge throttle, unplug and restoration");
}
static void wallpaper_regression(void) {
    assert(!chdir("art"));
    has_recent=false;
    legacy=(reading_legacy_t){0};
    assert(home_create());
    home_process();
    wallpaper_settings_t prefs=home_wallpaper_settings();
    assert(!prefs.standby && !prefs.shutdown && prefs.hint);
    bool off=false;
    assert(!wallpaper_choose(&prefs,&off,30,165) && !off);
    assert(!wallpaper_choose(&prefs,&off,600,860));
    assert(wallpaper_choose(&prefs,&off,440,745) && prefs.standby==WALL_FIT);
    assert(!wallpaper_choose(&prefs,&off,410,190) && off);
    assert(wallpaper_choose(&prefs,&off,430,653) && prefs.shutdown==WALL_FIT);
    assert(wallpaper_choose(&prefs,&off,478,860) && prefs.shutdown==WALL_CROP);
    assert(wallpaper_choose(&prefs,&off,600,951) && !prefs.hint && prefs.standby==WALL_FIT);
    /* Verify E4P Reading Ticket, Bookshelf Collage, Transparent Book Cover & Ticket Gallery taps. */
    {
        wallpaper_settings_t tprefs=prefs;
        bool toff=false;
        uint8_t tbrowse=tprefs.standby;
        assert(wallpaper_tap_ex(&tprefs,&toff,false,false,440,379)==WALL_UI_CHANGED && tprefs.standby==WALL_TICKET_TRANS);
        assert(wallpaper_tap_ex(&tprefs,&toff,false,false,440,860)==WALL_UI_TICKET_GALLERY);
        assert(wallpaper_tap_ex(&tprefs,&toff,false,false,556,950)==WALL_UI_CHANGED && tprefs.standby==WALL_TICKET_COVER);
        assert(wallpaper_tap_ex(&tprefs,&toff,false,false,440,452)==WALL_UI_CHANGED && tprefs.standby==WALL_COLLAGE);
        /* Without a saved custom/bookmark image, tapping the style stays on the overview page
         * with bottom rows (Change image / Auto rotation / Display); only tapping Change image
         * opens the album, aligned with E4P ui_lock_style.c. */
        tbrowse=tprefs.standby;
        assert(wallpaper_tap_v3(&tprefs,&tbrowse,&toff,false,false,false,true,440,306)==WALL_UI_BROWSE &&
               tbrowse==WALL_ART_CROP && tprefs.standby==WALL_COLLAGE);
        assert(wallpaper_tap_v3(&tprefs,&tbrowse,&toff,false,false,false,true,440,306)==WALL_UI_NONE);
        assert(wallpaper_tap_v3(&tprefs,&tbrowse,&toff,false,false,false,true,440,860)==WALL_UI_PICK_IMAGE);
        assert(wallpaper_tap_v3(&tprefs,&tbrowse,&toff,false,false,false,true,440,950)==WALL_UI_ROTATION);
        assert(wallpaper_tap_v3(&tprefs,&tbrowse,&toff,false,false,false,true,556,1040)==WALL_UI_BROWSE &&
               tbrowse==WALL_ART_FIT && tprefs.standby==WALL_COLLAGE);
        assert(wallpaper_tap_v3(&tprefs,&tbrowse,&toff,false,false,true,true,440,525)==WALL_UI_BROWSE &&
               tbrowse==WALL_BOOKMARK_FIT && tprefs.standby==WALL_COLLAGE);
        assert(wallpaper_tap_v3(&tprefs,&tbrowse,&toff,false,false,true,true,440,525)==WALL_UI_NONE);
        assert(wallpaper_tap_v3(&tprefs,&tbrowse,&toff,false,false,true,true,440,860)==WALL_UI_PICK_BOOKMARK);
        assert(wallpaper_tap_v3(&tprefs,&tbrowse,&toff,false,false,true,true,380,950)==WALL_UI_BROWSE &&
               tbrowse==WALL_BOOKMARK_CROP && tprefs.standby==WALL_COLLAGE);
        /* Tapping the already-saved style restores browse without clobbering saved variant. */
        assert(wallpaper_tap_v3(&tprefs,&tbrowse,&toff,false,false,true,false,440,452)==WALL_UI_BROWSE &&
               tbrowse==WALL_COLLAGE && tprefs.standby==WALL_COLLAGE);
        /* Shutdown custom without image: stays on overview with Change image / Display / Power hint. */
        toff=true; tbrowse=tprefs.shutdown;
        assert(wallpaper_tap_v3(&tprefs,&tbrowse,&toff,false,false,false,true,440,312)==WALL_UI_BROWSE &&
               tbrowse==WALL_OFF_CROP && tprefs.shutdown==WALL_CROP);
        assert(wallpaper_tap_v3(&tprefs,&tbrowse,&toff,false,false,false,true,440,860)==WALL_UI_PICK_IMAGE);
        assert(wallpaper_tap_v3(&tprefs,&tbrowse,&toff,false,false,false,true,556,950)==WALL_UI_BROWSE &&
               tbrowse==WALL_OFF_FIT && tprefs.shutdown==WALL_CROP);
        bool prev_hint=tprefs.hint;
        assert(wallpaper_tap_v3(&tprefs,&tbrowse,&toff,false,false,true,true,556,1040)==WALL_UI_CHANGED &&
               tprefs.hint==!prev_hint && tprefs.shutdown==WALL_CROP);
        toff=false;
        assert(wallpaper_tap_ex(&tprefs,&toff,false,true,440,525)==WALL_UI_CHANGED && tprefs.standby==WALL_BOOKMARK_FIT);
        uint8_t ts=0; int sc=0, pg=0;
        assert(wallpaper_ticket_gallery_tap(&tprefs,false,&ts,&sc,&pg,120,290)==1 && sc==1 && pg==0);
        assert(wallpaper_ticket_gallery_tap(&tprefs,false,&ts,&sc,&pg,280,500)==2 && ts==1);
        int apg=0, aslot=-1;
        assert(wallpaper_album_tap(&tprefs,&toff,false,&apg,5,&aslot,180,190)==WALL_ALBUM_NONE);
        assert(wallpaper_album_tap(&tprefs,&toff,false,&apg,5,&aslot,500,290)==WALL_ALBUM_EXIT);
        assert(wallpaper_album_tap(&tprefs,&toff,false,&apg,5,&aslot,150,380)==WALL_ALBUM_SCOPE);
        assert(wallpaper_album_tap(&tprefs,&toff,false,&apg,5,&aslot,620,380)==WALL_ALBUM_PAGE && apg==1);
        assert(wallpaper_album_tap(&tprefs,&toff,false,&apg,5,&aslot,120,600)==WALL_ALBUM_SELECT && aslot==0);
        assert(wallpaper_album_hit_card(300,600)==1);
        assert(wallpaper_album_tap(&tprefs,&toff,true,&apg,3,&aslot,380,940)==WALL_ALBUM_FIT && tprefs.standby==WALL_BOOKMARK_CROP);
    }
    fail_save=true;
    assert(!home_wallpaper_apply(prefs) && !home_wallpaper_settings().standby);
    fail_save=false;
    assert(!home_wallpaper_apply((wallpaper_settings_t){.standby=3}));
    assert(home_wallpaper_apply(prefs));
    close_home();
    assert(home_create()); home_process();
    assert(!memcmp(&active->art.saved.prefs,&prefs,sizeof prefs));
    mogo_canvas_t *c=&active->c;
    mogo_rect_t full={0,0,WIDTH,HEIGHT};
    assert(!home_wallpaper_draw(c,full,WALL_FIT));
    char *path=active->settings.books->path;
    strcpy(path,BOOK_ROOT "/B.epub");
    active->opening=true;
    home_process(); assert(!active->cover.image.gray);
    active->opening=false;
    active->wall_deferred=true;
    active->wall_frame=now;
    now+=1499;
    home_process(); assert(!active->cover.image.gray);
    now++;
    home_process();
    cover_image_t *im=&active->cover.image;
    assert(im->gray && im->width==16 && im->height==8);
    /* A constrained first lock used to keep the generated title forever. */
    book_wallpaper_clear(&active->cover);
    mogo_host_available=2u*1024u*1024u;
    assert(home_wallpaper_draw_face(c,full,WALL_TICKET_COVER,false,false,0,false));
    assert(im->gray && active->cover.retryable && active->cover.source!=COVER_ORIGINAL);
    now+=1600;
    (void)home_wallpaper_retry_cover();
    now+=30000;
    assert(!home_wallpaper_retry_cover() && active->cover_retries==1);
    mogo_host_available=SIZE_MAX;
    assert(home_wallpaper_retry_cover());
    assert(im->gray && !active->cover.retryable && im->width==16 && im->height==8);
    assert(home_wallpaper_draw_face(c,full,WALL_TICKET_COVER,false,false,0,false));
    uint8_t *original=im->gray;
    uint32_t ticket=storage_crc32(c->bits,MOGO_PIXELS/2);
    mogo_host_available=2u*1024u*1024u;
    home_wallpaper_preview(true);
    assert(im->gray==original && !home_wallpaper_retry_cover());
    assert(home_wallpaper_draw_face(c,full,WALL_TICKET_COVER,false,false,0,false));
    assert(storage_crc32(c->bits,MOGO_PIXELS/2)==ticket);
    mogo_host_available=SIZE_MAX;
    assert(!home_wallpaper_draw(c,full,WALL_DEFAULT));
    native_wallpaper_render(c,FACE_STANDBY,false);
    assert(mogo_gray(c,54,440)<6 && mogo_gray(c,0,0)==15);
    native_wallpaper_render(c,FACE_SHUTDOWN,false);
    assert(mogo_gray(c,0,0)<6 && mogo_gray(c,683,1215)==15);
    native_wallpaper_render(c,FACE_LOW_BATTERY,false);
    assert(mogo_gray(c,0,0)==15 && mogo_gray(c,342-8*16,540)==0);
    native_wallpaper_render(c,FACE_LOW_BATTERY,true);
    assert(mogo_gray(c,0,0)==15);
    uint32_t battery=storage_crc32(c->bits,MOGO_PIXELS/2);
    assert(!home_wallpaper_draw(c,(mogo_rect_t){-1,0,10,100},WALL_FIT));
    assert(!home_wallpaper_draw(c,(mogo_rect_t){0,0,INT_MAX,100},WALL_FIT));
    assert(home_wallpaper_draw(c,full,WALL_FIT));
    assert(mogo_gray(c,54,439)==15 && mogo_gray(c,53,440)==15);
    assert(mogo_gray(c,54,440)<6 && mogo_gray(c,54,727)<6 && mogo_gray(c,54,728)==15);
    assert(mogo_gray(c,600,570)==15);
    /* Exercise Reading Ticket (transparent & cover) and Bookshelf Collage full + preview renders. */
    assert(home_wallpaper_set_ticket_style(false,3) && home_wallpaper_ticket_style(false)==3);
    assert(home_wallpaper_draw_face(c,(mogo_rect_t){36,270,288,512},WALL_TICKET_TRANS,false,true,3,false));
    mogo_fill(c,full,14);
    assert(home_wallpaper_draw_face(c,full,WALL_TICKET_TRANS,false,false,0,false));
    assert(mogo_gray(c,4,4)==14); /* Transparent ticket preserves underlying pre-lock pixels outside card */
    assert(home_wallpaper_draw_face(c,full,WALL_TICKET_COVER,false,false,0,false));
    assert(home_wallpaper_draw_face(c,full,WALL_COLLAGE,false,false,0,false));
    assert(home_wallpaper_draw_face(c,(mogo_rect_t){36,270,288,512},WALL_COLLAGE,false,true,0,false));
    assert(home_wallpaper_apply(prefs));
    assert(home_wallpaper_draw(c,full,WALL_CROP));
    assert(mogo_gray(c,0,0)<6 && mogo_gray(c,683,1215)==15);
    // PM display uses the preserved session without locking or reopening the file.
    assert(!rename(path,"invisible.epub"));
    parked=true;
    assert(home_wallpaper_draw(c,full,WALL_CROP));
    ++file_revision;
    assert(!home_wallpaper_draw(c,full,WALL_CROP));
    parked=false;
    home_wallpaper_preview(true);
    assert(!im->gray);
    assert(!rename("invisible.epub",path));
    home_wallpaper_preview(true);
    assert(im->gray);
    exporting=true; assert(!home_wallpaper_draw(c,full,WALL_FIT));
    native_wallpaper_render(c,FACE_SHUTDOWN,false);
    assert(mogo_gray(c,342,424)==0 && mogo_gray(c,342,654)==11);
    native_wallpaper_render(c,FACE_STANDBY,false);
    uint32_t bundled=storage_crc32(c->bits,MOGO_PIXELS/2);
    assert(bundled!=battery && native_wallpaper_preview(c,full,WALL_DEFAULT));
    assert(storage_crc32(c->bits,MOGO_PIXELS/2)==bundled);
    native_wallpaper_render(c,FACE_LOW_BATTERY,true);
    assert(storage_crc32(c->bits,MOGO_PIXELS/2)==battery);
    exporting=false; writing=true; assert(!home_wallpaper_draw(c,full,WALL_FIT));
    writing=false; ++session;
    assert(!home_wallpaper_draw(c,full,WALL_CROP));
    home_process(); home_process(); assert(home_wallpaper_draw(c,full,WALL_CROP));
    strcpy(path,BOOK_ROOT "/G.azw3");
    assert(!home_wallpaper_draw(c,full,WALL_FIT));
    now+=1600; home_process();
    assert(im->gray && im->width==684 && im->height==1083*684/801);
    strcpy(path,BOOK_ROOT "/D.epub");
    home_wallpaper_preview(true);
    assert(im->gray && im->width==176 && im->height==240);
    strcpy(path,BOOK_ROOT "/No art.txt");
    FILE *f=fopen(path,"wb"); assert(f && fputs("Hello",f)>=0 && !fclose(f));
    home_wallpaper_preview(true);
    assert(im->gray && im->width==176 && home_wallpaper_draw(c,full,WALL_FIT));
    assert(home_wallpaper_apply((wallpaper_settings_t){.hint=1}));
    home_wallpaper_preview(false); assert(!im->gray);
    close_home();
    has_art=false; has_walls=true; walls.reserved=1;
    assert(home_create() && !active->art.saved.prefs.reserved && active->art.saved.prefs.hint);
    close_home();
    assert(!chdir(".."));
    puts("PASS wallpaper: fit, fill, power hint, preferences, card parking, handoff, replacement and missing art");
}

static bool keep_decoding(void *ctx) { (void)ctx; return false; }

static void cover_regression(void) {
    uint8_t data[65536],gray[164*214+2];
    FILE *photo=fopen("opaque.webp","rb");
    assert(photo);
    size_t size=fread(data,1,sizeof data,photo);
    assert(size && feof(photo) && !fclose(photo));
    cover_image_t original={0},idle={0};
    assert(cover_portrait(data,size,&original) && original.width==684 && original.height==912);
    mogo_host_available=684u*912u*3u+512u*1024u-1;
    assert(!cover_idle_webp(data,size,&idle,keep_decoding,NULL) && !idle.gray);
    mogo_host_available=2453104;
    assert(cover_idle_webp(data,size,&idle,keep_decoding,NULL));
    assert(idle.width==684 && idle.height==912 && !memcmp(original.gray,idle.gray,684u*912u));
    for (unsigned i=0;i<684u*912u;i++) assert(original.gray[i]>=74 && original.gray[i]<=78);
    mogo_free(original.gray);
    mogo_free(idle.gray);
    mogo_host_available=SIZE_MAX;
    uint8_t reference[53*67+17*19];
    const char *opaque[]={"opaque4.png","opaque3.png","opaque1.png"};
    for (unsigned i=0;i<3;i++) {
        FILE *file=fopen(opaque[i],"rb");
        assert(file);
        size_t n=fread(data,1,sizeof data,file);
        assert(n && feof(file) && !fclose(file));
        cover_image_t full={0};
        assert(cover_portrait(data,n,&full) && full.width==53 && full.height==67);
        memcpy(gray,full.gray,53*67);
        mogo_free(full.gray);
        assert(cover_thumbnail(data,n,gray+53*67,17,19));
        if (!i) memcpy(reference,gray,sizeof reference);
        else assert(!memcmp(reference,gray,sizeof reference));
    }
    const char *names[]={"adam.png","huge.png","palette.png","rgba.png","image.jpg","alpha.webp","animated.webp"};
    for (int i=0;i<7;i++) {
        FILE *file=fopen(names[i],"rb"); assert(file);
        size_t n=fread(data,1,sizeof data,file); assert(n>40 && feof(file) && !fclose(file));
        unsigned w=i==4?164:16,h=i==4?214:i==5?8:16;
        memset(gray,11,sizeof gray);
        assert(cover_thumbnail(data,n,gray+1,w,h)==(i!=1 && i!=6));
        assert(gray[0]==11 && gray[w*h+1]==11);
        assert(!cover_thumbnail(data,n/2,gray+1,w,h));
        assert(!cover_thumbnail(data,n,gray+1,321,h));
        if (i==1 || i==6) continue;
        if (i<4) {
            cover_image_t ref={0},out={0};
            assert(cover_portrait(data,n,&ref));
            for (unsigned short_read=0;short_read<2;short_read++) {
                cover_png_t *d=cover_png_begin(data,n-short_read);
                assert(d && cover_png_step(d,&out)==0 && !out.gray);
                int result;
                unsigned steps=0;
                while (!(result=cover_png_step(d,&out))) assert(!out.gray && ++steps<64);
                cover_png_discard(d);
                if (short_read) assert(result==-1 && !out.gray);
                else {
                    assert(result==1 && ref.width==out.width && ref.height==out.height);
                    assert(!memcmp(ref.gray,out.gray,ref.width*ref.height));
                    mogo_free(out.gray);
                    out=(cover_image_t){0};
                }
            }
            mogo_free(ref.gray);
        }
        assert(cover_thumbnail(data,n,gray+1,w,h));
        for (unsigned j=0;j<w*h;j++) {
            unsigned value=gray[1+j];
            if (i==0) assert(value==j);
            if (i==2) assert(value==255);
            if (i==3 || i==5) assert(value==(j%w<8?77:255));
            if (i==4) assert(value>=74 && value<=78);
        }
    }
    assert(!chdir("art") && home_create());
    home_process(); tap(250,1160);
    shelf_t *s=&active->shelf;
    assert(s->visible==8 && s->prefs.style==SH_ACRYLIC && s->prefs.progress==3);
    unsigned before=frames;
    for (int i=0;i<8;i++) {
        assert(!s->store.covers[i].ready);
        home_process();
        assert(s->store.covers[i].ready && frames==before);
    }
    home_process();
    assert(frames==before && active->background_pending);
    now+=SHELF_SETTLE_MS-1;
    home_process();
    assert(frames==before && active->background_pending);
    ++now;
    home_process();
    assert(frames==before+1 && !active->background_pending);
    for (int i=0;i<8;i++) {
        assert(s->store.covers[i].embedded==(i<3 || i==5 || i==6));
        assert(!strcmp(s->store.items[i].author,i<5?"张三 & 李四":i<7?"Jane":""));
    }
    assert(s->store.covers[0].pixels[0]==0x44 && s->store.covers[1].pixels[0]==0x55);
    uint8_t *embedded=s->store.covers[0].pixels;
    tap(450,1160);
    assert(active->shelf_cache && !s->store.items);
    tap(250,1160);
    assert(s->store.covers[0].pixels==embedded && s->store.covers[0].embedded);
    assert(!strcmp(s->store.items[0].author,"张三 & 李四") && !s->store.covers[7].ready);
    tap(450,1160);
    file_revision++;
    tap(250,1160);
    assert(!s->store.covers[0].embedded && !s->store.covers[0].ready && !*s->store.items[0].author);
    char cache[128];
    snprintf(cache,sizeof cache,"card/.mogo-x7p/covers/%08lx.bin",
             (unsigned long)storage_crc32(BOOK_ROOT "/A.epub",strlen(BOOK_ROOT "/A.epub")));
    assert(!access(cache,F_OK));
    book_wallpaper_t fallback={0};
    mogo_host_available=2u*1024u*1024u;
    book_wallpaper_prepare(&fallback,BOOK_ROOT "/A.epub",STORAGE_SD_ROOT);
    assert(fallback.image.gray && fallback.image.width==COVER_W &&
           fallback.source==COVER_CACHED && fallback.retryable &&
           fallback.image.gray[0]==4*17 && fallback.image.gray[1]==4*17);
    uint8_t *prior=fallback.image.gray;
    assert(!rename(cache,"saved-thumbnail"));
    book_wallpaper_prepare(&fallback,BOOK_ROOT "/A.epub",STORAGE_SD_ROOT);
    assert(fallback.image.gray==prior && fallback.source==COVER_CACHED);
    assert(!rename("saved-thumbnail",cache));
    mogo_host_available=SIZE_MAX;
    book_wallpaper_prepare(&fallback,BOOK_ROOT "/A.epub",STORAGE_SD_ROOT);
    assert(fallback.image.gray && fallback.source==COVER_ORIGINAL && !fallback.retryable);
    book_wallpaper_clear(&fallback);
    puts("PASS ticket: verified shelf fallback, no downgrade and source recovery");
    tap(250,1160); home_process();
    assert(s->store.covers[0].cached && !s->store.covers[1].cached);
    corrupt(cache); tap(250,1160);
    fail_card=true; home_process();
    assert(s->store.covers[0].embedded && !s->store.covers[0].cached);
    fail_card=false; tap(250,1160); home_process(); assert(!s->store.covers[0].cached);
    tap(250,1160); home_process(); assert(s->store.covers[0].cached);
    for (int i=0;i<9;i++) home_process();
    // An unavailable book cannot block the following thumbnails.
    tap(250,1160);
    assert(!rename(BOOK_ROOT "/A.epub","absent.epub"));
    home_process(); home_process();
    assert(!s->store.covers[0].embedded && s->store.covers[1].cached);
    assert(!rename("absent.epub",BOOK_ROOT "/A.epub"));
    tap(250,1160);
    for (int i=0;i<9;i++) home_process();
    touch(N_DOWN,552,620); touch(N_HOLD,552,620); touch(N_UP,552,620);
    assert(s->panel==SH_DETAIL);
    tap(264,848);
    assert(s->panel==SH_BOOKS && s->store.items[0].favorite && !strcmp(s->store.items[0].name,"F"));
    for (int i=0;i<8;i++) assert(s->store.covers[i].id==s->store.items[i].art_id);
    shelf_settings_t prefs=home_shelf_settings();
    prefs.style=4; assert(!home_shelf_apply(prefs));
    prefs.style=SH_LIST; fail_save=true;
    assert(!home_shelf_apply(prefs) && home_shelf_settings().style==SH_ACRYLIC);
    fail_save=false; assert(home_shelf_apply(prefs)); home_process();
    assert(shelf_rows(s)==4 && s->page==0);
    home_key(false,false); home_process();
    assert(s->page==1 && !s->store.covers[0].ready);
    home_process(); assert(s->store.covers[0].ready);
    ++session; home_process();
    assert(!s->store.covers[0].ready && !s->store.covers[0].embedded && s->prefs.style==SH_LIST && !s->page);
    prefs.style=SH_NOTEPAD; assert(home_shelf_apply(prefs));
    close_home();
    assert(home_create()); home_process(); tap(250,1160);
    s=&active->shelf;
    assert(s->prefs.style==SH_NOTEPAD && shelf_rows(s)==10 && !s->store.covers[0].pixels);
    for (int i=0;i<10;i++) home_process();
    assert(!strcmp(s->store.items[0].author,"Jane") && !s->store.covers[0].pixels);
    tap(520,121); tap(548,224); assert(picked(s)==8);
    shelf_go_back(); assert(!picked(s));
    touch(N_DOWN,180,344); touch(N_HOLD,180,344); touch(N_UP,180,344);
    assert(s->panel==SH_DETAIL);
    shelf_go_back();
    prefs.style=SH_RAIL; prefs.titles=1;
    assert(home_shelf_apply(prefs)); home_process();
    assert(shelf_rows(s)==9 && s->prefs.titles==1);
    /* Verify EPUB reading progress persists to bookshelf (all views & bulk manage) and SH_CAT_BOOKS warms embedded covers. */
    open_at(BOOK_ROOT "/A.epub");
    assert(active->view==READING && active->book);
    home_navigate(false); home_process();
    assert(active->view==SHELF && !active->files);
    bool found_epub_prog=false;
    for (int i=0;i<s->store.count;i++)
        if (!strcmp(s->store.items[i].path,BOOK_ROOT "/A.epub")) found_epub_prog=s->store.items[i].has_progress;
    assert(found_epub_prog);
    shelf_cat_open_books(s,"",false);
    active->dirty=true; home_process();
    for (int i=0;i<6;i++) home_process();
    int first_cat=shelf_cat_visible_item(s,0);
    assert(first_cat>=0 && s->store.covers[0].pixels && s->store.covers[0].id==s->store.items[first_cat].art_id &&
           s->store.covers[0].ready);
    close_home();
    assert(!chdir(".."));
    puts("PASS covers: JPEG, RGBA, indexed PNG, Adam7, limits, EPUB 2/3 and guide, MOBI/KF8, styles, fallback, resort and card changes");
}


static void grid_regression(void) {
    app_home_grid_t g={0},check={0},plan;
    char repr[APP_HOME_GRID_STR_CAP];
    for (int preset=0;preset<4;preset++) {
        app_home_grid_preset((app_home_preset_t)preset,&g);
        assert(app_home_grid_encode(&g,repr));
        if (!preset) assert(!strcmp(repr,"B10O1C3647"));
        assert(app_home_grid_decode(repr,&check) && app_home_grid_mask_except(&check,-1)==255);
        for (unsigned i=0;i<g.count;i++) {
            for (unsigned k=0;k<8;k++) {
                bool ok=app_home_grid_plan_move(&g,i,k%2,k/2,&plan);
                assert(ok==app_home_grid_plan_move(&g,i,k%2,k/2,NULL));
                if (ok) assert(app_home_grid_valid(&plan) && app_home_grid_item_at_cell(&plan,k%2,k/2)==(int)i);
            }
            for (unsigned k=0;k<4;k++) {
                if (app_home_grid_plan_resize(&g,i,k%2+1,k/2+1,&plan))
                    assert(app_home_grid_valid(&plan) && plan.items[i].w==k%2+1 && plan.items[i].h==k/2+1);
            }
            assert(app_home_grid_plan_remove(&g,i,&plan) && app_home_grid_valid(&plan));
            app_home_grid_item_t it=g.items[i];
            assert(app_home_grid_plan_add(&plan,it.widget,it.col,it.row,it.w,it.h,&plan));
            assert(app_home_grid_valid(&plan));
        }
    }
    assert(!app_home_grid_can_place(&g,-1,UINT_MAX,0,1,1));
    assert(!app_home_grid_plan_add(&g,APP_HOME_WIDGET_EMPTY,0,0,1,1,NULL));
    assert(!app_home_grid_decode("B10O1O",&g) && !app_home_grid_decode("B10001",&g));
    assert(!app_home_grid_decode("B10P",&g) && !app_home_grid_decode("B2",&g));
    for (unsigned i=0;i<256;i++) {
        assert(app_home_grid_from_legacy_value(i,&g)==app_home_components_value_valid(i));
        if (app_home_components_value_valid(i)) assert(app_home_grid_valid(&g));
    }
    dashboard_record_t corrupt={.layout="B1"};
    dashboard_t d;
    assert(dashboard_init(&d,&corrupt) && !d.grid.count);
    corrupt.layout[9]=1;
    assert(!dashboard_init(&d,&corrupt) && d.grid.count==4);
    memset(&corrupt,42,sizeof corrupt);
    assert(!dashboard_init(&d,&corrupt));
}
static void wait_deck(void) {
    now+=300;
    for (unsigned i=0;i<11 && !active->deck.ready;i++) home_process();
    assert(active->deck.ready);
}
#include "journal_fixture.h"
static void assert_bytes(const char *name,const unsigned char *bytes,size_t n) {
    FILE *f=fopen(name,"rb");
    assert(f);
    for (size_t i=0;i<n;i++) assert(fgetc(f)==bytes[i]);
    assert(fgetc(f)==EOF && !fclose(f));
}
static void journal_regression(void) {
    assert(!mkdir("journal",0700) && !chdir("journal"));
    const char *seed="card/.readpico/reading-stats/index.bin";
    const char *dec="card/.readpico/reading-stats/m202612.bin";
    const char *state="card/.mogo-x7p/reading-stats/state.bin";
    const char *path=BOOK_ROOT "/Journey.txt";
    assert(storage_mkdirs(BOOK_ROOT));
    shelf_book(path);
    reading_owner_t owner={0};
    int64_t modified;
    assert(reading_identify(path,&owner,&modified));
    reading_journal_date_t d;
    for (int32_t day=19723;day<=47481;day++) {
        assert(reading_stats_date_from_serial(day,&d));
        reading_journal_date_t start;
        assert(reading_stats_month_info(d.year*100+d.month,&start));
        assert(start.serial+d.day-1==day && d.day<=d.days && d.weekday==(day-19723)%7);
    }
    assert(d.year==2099 && d.month==12 && d.day==31 && !reading_stats_date_from_serial(47482,&d));
    assert(reading_stats_month_info(202701,&d));
    assert(replace(seed,journal_seed_index,sizeof journal_seed_index));
    assert(replace(dec,journal_seed_month,sizeof journal_seed_month));
    journal_store_t j={0};
    assert(journal_sync(&j,"card",session,d.serial-1));
    assert(!j.model.book_count && !j.model.day_count && !j.published);
    reading_owner_t first_owner={.path=BOOK_ROOT "/First.txt",.bytes=1200};
    assert(journal_record(&j,&first_owner,"First",1,1800000,26,35));
    assert(journal_flush(&j));
    journal_release(&j);
    assert(journal_sync(&j,"card",session,d.serial));
    assert(j.model.book_count==1 && j.model.day_count==1 && j.published);
    assert(j.model.books[0].total_ms==1800000 && j.model.books[0].total_turns==26);
    uint64_t first=j.model.books[0].book;
    assert(journal_detail(&j,first) && !j.detail.file_exists && j.detail.day_count==1);
    assert(j.detail.days[0].day==31 && j.detail.days[0].end_pct==35 && j.detail.days[0].chapters==1);
    assert(reading_journal_streak_view(&j.model,&j.today).days==1);
    assert(journal_record(&j,&owner,"Journey",1,1800000,10,50));
    assert(journal_flush(&j) && j.published);
    assert(journal_record(&j,&owner,"Journey",2,2000,1,55));
    fail_catalog=true;
    assert(!journal_flush(&j) && j.dirty && j.write_failed);
    journal_store_t disk={0};
    assert(journal_sync(&disk,"card",session,d.serial));
    assert(disk.model.book_count==2 && reading_journal_totals(&disk.model,1).turns==10);
    journal_release(&disk);
    fail_catalog=false;
    assert(journal_flush(&j) && !j.dirty);
    for (int i=1;i<=35;i++) {
        fail_catalog=i==31;
        assert(journal_sync(&j,"card",session,d.serial+i));
        assert(journal_record(&j,&owner,"Journey",i,1800000,1,56));
        if (i==31) {
            assert(j.tail.month==202701 && j.model.active.month==202702 && j.write_failed);
            assert(!journal_flush(&j));
            assert(journal_sync(&disk,"card",session,d.serial+31));
            assert(disk.model.month_count==2 && !disk.model.active.count);
            journal_release(&disk);
            fail_catalog=false;
            assert(journal_flush(&j) && !j.tail.month);
        }
    }
    assert(journal_flush(&j));
    assert(j.model.month_count==3 && reading_journal_streak_view(&j.model,&j.today).days==37);
    journal_release(&j);
    assert(journal_sync(&j,"card",session,d.serial+35));
    assert(journal_select(&j,202701));
    assert(reading_stats_month_totals(journal_month(&j,202701),0).turns==41);
    uint64_t id=reading_journal_book_id(path,owner.bytes);
    assert(journal_detail(&j,id) && j.detail.day_count==36 && j.detail.book.total_turns==46);
    assert(j.detail.days[0].start_pct==50 && j.detail.days[0].end_pct==55 && j.detail.days[0].chapters==2);
    assert(journal_path(&j) && !strcmp(journal_path(&j),path));
    exporting=true;
    assert(!journal_path(&j) && !journal_select(&j,202612));
    exporting=false;
    assert(journal_path(&j));
    assert(journal_record(&j,&owner,"Journey",4,1000,1,57));
    ++session;
    assert(!journal_flush(&j));
    journal_release(&j);
    assert_bytes(seed,journal_seed_index,sizeof journal_seed_index);
    assert_bytes(dec,journal_seed_month,sizeof journal_seed_month);

    int32_t prev=test_day;
    test_day=d.serial+35;
    has_recent=has_layout=false;
    assert(home_create()); home_process();
    journal_screen_t *screen=&active->journal;
    tap(120,111);
    assert(active->dashboard.panel==DASH_STATS && screen->ui.cal_month==202702);
    drag(150,480,428,480);
    assert(screen->ui.cal_month==202701 && screen->ui.cal_selected_day==31);
    tap(595,690); assert(screen->ui.cal_show_month_books);
    tap(208,771); assert(screen->ui.book_detail_open && screen->ui.detail_month==202702);
    tap(429,415); assert(screen->ui.detail_month==202701 && screen->ui.detail_day==31);
    tap(50,110); assert(!screen->ui.book_detail_open);
    tap(498,108); tap(313,191); tap(618,194); tap(284,255);
    assert(screen->ui.chart_style==READING_STATS_STYLE_CURVE &&
           screen->ui.chart_metric==READING_STATS_METRIC_TURNS && screen->ui.chart_range==READING_STATS_RANGE_12M);
    tap(608,110); tap(610,190);
    assert(screen->ui.tab==READING_STATS_TAB_BOOKS && screen->ui.book_sort==READING_STATS_SORT_TURNS);
    tap(186,315); assert(screen->ui.book_detail_open && screen->store.detail.book.book==id);
    tap(581,104); assert(active->view==READING && !strcmp(active->settings.books[0].path,path));
    uint64_t saved_ms=screen->store.detail.book.total_ms;
    home_process(); now+=1000; home_process();
    home_navigate(false); home_process();
    assert(active->view==DASHBOARD && active->dashboard.panel==DASH_STATS);
    assert(screen->ui.book_detail_open && screen->store.detail.book.total_ms==saved_ms+1000);
    assert(journal_job.copy && screen->store.dirty);
    collect_journal(active,true);
    assert(!journal_job.copy && screen->store.model.book_count==2 && !screen->store.dirty);
    assert(journal_record(&screen->store,&owner,"Journey",0,1000,1,1));
    fail_catalog=true;
    assert(start_journal(active));
    collect_journal(active,true);
    assert(screen->store.dirty && screen->store.write_failed && !start_journal(active));
    fail_catalog=false;
    assert(journal_flush(&screen->store));
    tap(509,1164); assert(active->dashboard.panel==DASH_NORMAL);
    const char *other=BOOK_ROOT "/Next.txt";
    shelf_book(other);
    assert(journal_record(&screen->store,&owner,"Journey",0,1000,1,1));
    assert(start_journal(active));
    assert(load(active,other,(mogo_position_t){0},true));
    assert(!journal_job.copy && !screen->store.dirty && !screen->store.write_failed);
    /* Async journal publish also works while reading and preserves concurrent deltas. */
    assert(active->book && journal_record(&screen->store,&owner,"Journey",0,1000,1,1));
    assert(start_journal(active));
    assert(journal_job.copy && journal_record(&screen->store,&owner,"Journey",0,500,1,1));
    collect_journal(active,true);
    assert(!journal_job.copy && screen->store.dirty && screen->store.active_dirty && !screen->store.write_failed);
    assert(start_journal(active));
    collect_journal(active,true);
    assert(!journal_job.copy && !screen->store.dirty && !screen->store.write_failed);
    assert(journal_sync(&disk,"card",session,test_day));
    assert(journal_detail(&disk,id) && disk.detail.book.total_ms==saved_ms+4500);
    journal_release(&disk);
    close_home();
    test_day=prev;
    corrupt("card/.mogo-x7p/reading-stats/m202612-a.bin");
    assert(journal_sync(&j,"card",session,d.serial+35));
    assert(journal_detail(&j,id) && j.detail.day_count==36);
    assert(!journal_detail(&j,first) && j.history_error && !j.detail.valid);
    assert(!journal_select(&j,202612) && j.history_error);
    journal_release(&j);
    corrupt(state);
    assert(!journal_sync(&j,"card",session,d.serial+35) && j.error);
    assert(!journal_record(&j,&owner,"Journey",0,1000,1,1));
    journal_release(&j);
    assert(!chdir(".."));
    puts("PASS monthly journal: X7P-only files, 2024-2099, 37-day streak, rollover, catalog failure, session, calendar, tabs, detail and reopen");
}


static void quote_page(dash_excerpt_t *s,int page,const char *text,bool forward) {
    dash_excerpt_observe(s,(mogo_position_t){0,page*100},(page+1)*100,page,
                         text,strlen(text),page==0,page==0,forward);
}
static void quote_regression(void) {
    dash_excerpt_t s={0};
    quote_page(&s,0,"版权所有禁止转载。HTTPS://example.com! too.",false);
    assert(!*s.value.excerpt);
    quote_page(&s,1,"\n山川之美，",true);
    quote_page(&s,2,"古来共谈。",true);
    assert(!strcmp(s.value.excerpt,"山川之美，古来共谈。"));
    for (int i=3;i<=5;i++) quote_page(&s,i,"高峰入云，清流见底。",true);
    assert(s.value.pages==3 && !strcmp(s.value.excerpt,"山川之美，古来共谈。"));
    quote_page(&s,6,"山川之美，古来共谈。",true);
    assert(s.value.pages==4);
    quote_page(&s,7,"高峰入云，清流见底。",true);
    assert(s.value.pages==0 && !strcmp(s.value.excerpt,"高峰入云，清流见底。"));
    quote_page(&s,8,"两岸石壁，五色交辉。",true);
    quote_page(&s,7,"两岸石壁，五色交辉。",false);
    assert(s.value.pages==0 && !strcmp(s.value.excerpt,"高峰入云，清流见底。"));

    const char *file=BOOK_ROOT "/Book5.txt";
    reading_state_t book={.session=session,.has_progress=true};
    reading_owner_t *owner=&book.progress.owner;
    assert(reading_identify(file,owner,&book.modified));
    dash_excerpt_load(&s,owner,session,"card");
    assert(s.slot==-1);
    quote_page(&s,0,"山川之美，古来共谈。",false);
    dash_excerpt_flush(&s,&book,"card");
    assert(!s.dirty && s.slot==0);
    for (int i=1;i<=4;i++) quote_page(&s,i,"两岸石壁，五色交辉。",true);
    fail_card=true;
    dash_excerpt_flush(&s,&book,"card");
    fail_card=false;
    assert(s.dirty && s.slot==0 && s.value.sequence==1);
    dash_excerpt_t old;
    dash_excerpt_load(&old,owner,session,"card");
    assert(old.slot==0 && !strcmp(old.value.excerpt,"山川之美，古来共谈。"));
    ++session;
    dash_excerpt_flush(&s,&book,"card");
    assert(s.dirty && s.slot==0);
    --session;
    dash_excerpt_flush(&s,&book,"card");
    dash_excerpt_load(&old,owner,session,"card");
    assert(old.slot==1 && old.value.sequence==2 && !strcmp(old.value.excerpt,"两岸石壁，五色交辉。"));
    char path[128];
    uint32_t hash=2166136261u;
    for (const unsigned char *at=(const unsigned char *)file;*at;at++) hash=(hash^*at)*16777619u;
    snprintf(path,sizeof path,"card/.mogo-x7p/excerpts/%08x-%08x-b.bin",hash,owner->sample);
    corrupt(path);
    dash_excerpt_load(&old,owner,session,"card");
    assert(old.slot==0 && !strcmp(old.value.excerpt,"山川之美，古来共谈。"));
    assert(replace(path,"foreign",7));
    quote_page(&old,1,"高峰入云，清流见底。",true);
    dash_excerpt_flush(&old,&book,"card");
    struct stat st;
    assert(old.dirty && !stat(path,&st) && st.st_size==7);
    puts("PASS confirmed excerpts: filters, split sentence, cadence, repeated quote, reverse, A/B, I/O, CRC, foreign slot");
}

static void dashboard_regression(void) {
    grid_regression();
    assert(!mkdir("dashboard",0700) && !chdir("dashboard"));
    assert(storage_mkdirs(BOOK_ROOT));
    has_recent=has_walls=has_layout=false;
    recent=(settings_t){0}; legacy=(reading_legacy_t){0};
    for (int i=0;i<6;i++) {
        char path[80];
        snprintf(path,sizeof path,BOOK_ROOT "/Book%d.txt",i);
        FILE *f=fopen(path,"wb");
        assert(f && fputs("第一章\n山川之美，古来共谈。高峰入云，清流见底。\n",f)>=0 && !fclose(f));
    }
    quote_regression();
    assert(home_create()); home_process();
    dashboard_t *d=&active->dashboard;
    dash_books_t *b=&active->deck;
    assert(d->panel==DASH_NORMAL && d->grid.count==4);
    assert(mogo_gray(&active->c,90,180)==9 && !b->scanned);
    wait_deck();
    assert(b->count==5);
    for (unsigned i=1;i<=b->count;i++) {
        assert(b->titles[i].art.pixels);
        for (unsigned j=1;j<i;j++) assert(strcmp(b->titles[i].book.path,b->titles[j].book.path));
    }
    wifi_online=!wifi_online;
    now+=1100; home_process();
    assert(active->status.wifi==wifi_online && damage.y+damage.h<=70);
    wifi_online=!wifi_online;
    now+=1100; home_process();
    assert(active->status.wifi==wifi_online && damage.y+damage.h<=70);
    opened_page=N_HOME_VIEW;
    for (int i=0;i<4;i++) { tap(369+i*76,35); assert(opened_page==N_HOME_VIEW); }
    tap(138,942); assert(d->panel==DASH_STATS);
    tap(485,109); assert(active->journal.ui.tab==READING_STATS_TAB_CHART);
    tap(326,190); assert(active->journal.ui.chart_style==READING_STATS_STYLE_CURVE);
    tap(132,1160); assert(d->panel==DASH_NORMAL && !d->prefs.chart);
    touch(N_DOWN,136,302); touch(N_HOLD,136,302); touch(N_UP,136,302);
    assert(d->panel==DASH_EDIT && d->selected==0);
    fail_save=true; tap(72,1160);
    assert(d->failed && d->grid.items[0].w==2 && d->grid.items[0].h==2);
    fail_save=false; tap(72,1160);
    assert(!d->failed && d->grid.items[0].w==1 && d->grid.items[0].h==1);
    tap(470,1160); assert(d->panel==DASH_MOVE);
    tap(105,730); assert(d->panel==DASH_MOVE && !d->grid.items[0].row);
    tap(416,941); assert(d->panel==DASH_EDIT && d->grid.items[0].row==3 && d->grid.items[3].row==0);
    tap(470,1160); tap(481,483);
    assert(d->grid.items[0].row==1 && d->grid.items[0].col==1);
    tap(606,1160); assert(d->grid.count==3 && d->selected==-1);
    tap(398,489); assert(d->panel==DASH_ADD);
    tap(205,742); assert(d->grid.count==4 && d->selected==3);
    tap(358,122); assert(d->panel==DASH_PRESETS);
    tap(163,875); assert(d->panel==DASH_EDIT && d->grid.items[0].w==1 && d->grid.items[0].h==2);
    tap(480,111); assert(d->panel==DASH_APPEAR);
    /* Full-screen Home Components page (E4P View 1): edit layout entry, segments, toggle, subpages, dual nav. */
    tap(342,190); assert(d->panel==DASH_EDIT);
    tap(480,111); assert(d->panel==DASH_APPEAR);
    tap(456,326); /* 卡片边框: 墨框纸影 (1) */
    tap(500,410); /* 最近阅读: 画廊 (1) */
    tap(500,494); /* 阅读统计: 柱状 (1) */
    tap(590,720); /* 题头打卡: 隐藏 (1) */
    assert(d->prefs.border==1 && d->prefs.reading==1 && d->prefs.chart==1 && d->prefs.hide_streak);
    /* Weather settings subpage returns back to DASH_APPEAR via left capsule, and Home via right capsule. */
    tap(342,578); assert(d->panel==DASH_WEATHER_PANEL);
    tap(183,1160); assert(d->panel==DASH_APPEAR);
    tap(342,578); assert(d->panel==DASH_WEATHER_PANEL);
    tap(500,1160); assert(d->panel==DASH_NORMAL);
    /* Set mini-library recent mode via home_set_widget and verify persistence across restart. */
    assert(home_set_widget(PREF_WIDGET_RECENT,1) && d->prefs.recent);
    close_home();
    assert(home_create()); home_process();
    d=&active->dashboard; b=&active->deck;
    assert(d->prefs.recent && d->prefs.border==1 && d->grid.items[0].w==1);
    assert(mogo_gray(&active->c,90,180)==2);
    wait_deck(); assert(!b->count);
    open_at(BOOK_ROOT "/Book2.txt");
    assert(active->last.value.excerpt[0]);
    home_navigate(true); home_process();
    assert(active->view==DASHBOARD);
    assert(b->primed && !b->scanned && !b->ready && b->excerpt && b->titles[0].book.has_progress);
    assert(b->titles[0].art.pixels && !strcmp(b->titles[0].book.name,"Book2"));
    uint8_t *reading_pixels=b->titles[0].art.pixels;
    /* Re-entering reading, turning a page, and exiting back to Home must keep
     * cover pixels and author warm in-place without reloading. */
    strcpy(b->titles[0].book.author,"Test Author");
    tap(150,350); assert(active->view==READING);
    tap(560,600); /* turn forward one page */
    home_navigate(true); home_process();
    assert(active->view==DASHBOARD && b->primed);
    assert(b->titles[0].art.pixels==reading_pixels);
    assert(!strcmp(b->titles[0].book.author,"Test Author"));
    assert(b->titles[0].book.has_progress);
    tap(250,1160); assert(library(active));
    tap(85,1160);
    assert(active->view==DASHBOARD && b->primed && b->titles[0].art.pixels==reading_pixels);
    wait_deck();
    assert(b->titles[0].art.pixels==reading_pixels);
    tap(450,1160); assert(active->files);
    tap(85,1160);
    assert(b->ready && b->excerpt && b->titles[0].art.pixels==reading_pixels);
    home_pause(); home_resume(); home_process();
    assert(b->ready && b->titles[0].art.pixels==reading_pixels);
    directory_revision++;
    assert(!dash_books_current(b));
    home_process(); wait_deck();
    assert(b->count==1 && b->excerpt && b->titles[0].book.has_progress);
    assert(!strcmp(b->titles[1].book.path,BOOK_ROOT "/Book2.txt"));
    tap(478,318); assert(active->view==READING && !b->ready);
    shelf_go_back(); wait_deck();
    unsigned before_tap=frames;
    touch(N_DOWN,124,414);
    assert(frames==before_tap);
    touch(N_UP,124,414);
    assert(active->view==READING);
    shelf_go_back(); wait_deck();
    ++file_revision;
    assert(!dash_books_current(b));
    home_process(); wait_deck();
    ++session; home_process();
    /* The mock reinserts the same files. Re-read the excerpt for the
     * new card session on the first frame, before the library is ready. */
    assert(!b->ready && b->primed && b->excerpt && active->last.session==session);
    assert(!strcmp(active->last.value.excerpt,"高峰入云，清流见底。"));
    exporting=true; home_process();
    assert(!active->available && !b->ready);
    exporting=false; home_process(); wait_deck();
    assert(b->excerpt && !strcmp(active->last.value.excerpt,"高峰入云，清流见底。"));
    close_home();
    assert(home_create()); home_process(); wait_deck();
    assert(active->deck.excerpt && active->last.slot==0);
    shelf_book(BOOK_ROOT "/Book2.txt");
    ++session; home_process();
    assert(!active->deck.excerpt && !active->last.value.excerpt[0]);
    wait_deck();
    assert(!active->deck.excerpt && !active->last.value.excerpt[0]);
    close_home();
    layout_record.border=255;
    assert(home_create() && !active->dashboard.prefs.border);
    close_home();
    assert(!chdir(".."));
    puts("PASS dashboard: B1 layout, presets, editor, appearance, book deck, tap, progress, media change and save failure");
}

#include "screenshot_cases.h"
#include "reader_input_cases.h"
#include "replay_cases.h"
#include "chrome_cases.h"
#include "nav_cases.h"
#include "weather_cases.h"
#include "theme_cases.h"
#include "file_hub_ui.h"
#include "reading_exchange_cases.h"
#include "typography_cases.h"
#include "reader_engine_cases.h"
void energy_regression(void);
void frontlight_cases(uint32_t *clock);
static void reader_refresh_regression(void) {
    const char *book_path=BOOK_ROOT "/refresh.txt";
    FILE *fp=fopen(book_path,"wb");
    assert(fp);
    for (int i=0;i<600;i++)
        assert(fprintf(fp,"Section %03d. %.*s\n",i,12+i%55,
                       "Every confirmed reader page turn counts toward periodic full cleanup.")>0);
    assert(!fclose(fp));

    assert(home_create()); home_process();
    unsigned before=full_completed;
    assert(load(active,book_path,(mogo_position_t){0},true));
    home_process();
    assert(active->view==READING && active->reader_turns==0 && full_completed==before+1);

    /* Standalone reader status_repaint waits >= 4 s after user input so minute ticks don't cut in. */
    active->typography.current.bars.visible[0]=1;
    active->typography.current.bars.items[0]=SLOT_CLOCK;
    active->bar_checked=now-6000;
    active->last_input=now;
    active->bar_status.face.minute=(active->bar_status.face.minute+1)%60;
    unsigned guard_p0=partial_frames;
    now+=3999; home_process();
    assert(partial_frames==guard_p0);
    now+=1; home_process();
    assert(partial_frames==guard_p0+1 && active->reader_turns==0);
    active->typography.current.bars.visible[0]=0;

    /* Non-turn repaints (status bar, toolbar open/close) never accrue turn cleanup. */
    full_count=5;
    unsigned ref0=refreshes, partial0=partial_frames;
    status_repaint(active); home_process();
    assert(partial_frames==partial0+1 && active->reader_turns==0 && refreshes==ref0);
    drag(342,1190,342,960); assert(active->controls.panel==RC_TOOLS);
    tap(342,200); assert(active->controls.panel==RC_BODY);
    assert(active->reader_turns==0 && refreshes==ref0);

    /* Turn 1..4 use ripple when enabled; turn 5 triggers full refresh and overrides ripple. */
    active->typography.current.turn_effect=1;
    unsigned rip0=reader_ripples;
    for (int i=0;i<4;i++) {
        tap(620,600);
        assert(active->reader_turns==(unsigned)(i+1) && refreshes==ref0 && reader_ripples==rip0+(unsigned)(i+1));
    }
    tap(620,600);
    assert(refreshes==ref0+1 && active->reader_turns==0 && reader_ripples==rip0+4);

    /* External full refresh mid-cycle resets reader_turns. */
    ref0=refreshes;
    tap(620,600); tap(620,600);
    assert(active->reader_turns==2 && refreshes==ref0);
    ++full_completed;
    tap(620,600);
    assert(active->reader_turns==1 && refreshes==ref0);

    /* Off (0) disables periodic full refresh completely; manual full refresh still works. */
    full_count=0;
    ref0=refreshes;
    for (int i=0;i<8;i++) tap(620,600);
    assert(refreshes==ref0 && active->reader_turns==0);
    control(active,RC_REFRESH); active->dirty=true; home_process();
    assert(refreshes==ref0+1);

    /* Changing refresh interval in RC_REFRESH_SETTINGS resets reader_turns. */
    full_count=5;
    tap(620,600); tap(620,600);
    assert(active->reader_turns==2);
    active->controls.panel=RC_REFRESH_SETTINGS;
    home_process();
    tap(342,660);
    assert(full_count==6 && active->reader_turns==0);
    active->controls.panel=RC_BODY;
    /* Compare a real turn against a fresh redraw after poisoning the canvas. */
    full_count=15;
    control(active,RC_NIGHT); home_process();
    assert(home_reader_night_body());
    unsigned turns0=night_turns,cleans0=night_cleans;
    rip0=reader_ripples;
    before=full_completed;
    static uint8_t target[MOGO_PIXELS/2];
    memcpy(target,active->c.bits,sizeof target);
    for (int i=0;i<30;i++) {
        control(active,i%2?RC_PREVIOUS:RC_NEXT);
        home_process();
        assert(active->reader_turns==(unsigned)(i+1)%15);
        if (i<2) {
            assert(memcmp(target,active->c.bits,sizeof target));
            memcpy(target,active->c.bits,sizeof target);
            memset(active->c.bits,0xff,sizeof target);
            active->dirty=true; home_process();
            assert(!memcmp(target,active->c.bits,sizeof target));
            if (!i) {
                for (unsigned seconds=1;seconds<=5;seconds+=2) {
                    now+=seconds==1?1000:2000;
                    home_process();
                    assert(!memcmp(target,active->c.bits,sizeof target));
                }
            }
        }
    }
    assert(night_turns==turns0+28 && reader_ripples==rip0);
    assert(full_completed==before+2 && night_cleans==cleans0);
    active->controls.input.keys[0][RC_SINGLE]=RC_REFRESH;
    assert(home_reader_gesture(2,RC_SINGLE,now)); home_process();
    assert(night_cleans==cleans0+1 && full_completed==before+3);
    fail_display=true;
    control(active,RC_REFRESH); active->dirty=true; home_process();
    assert(active->display_failed && night_cleans==cleans0+2 && full_completed==before+3);
    fail_display=false; home_process();
    assert(!active->display_failed && night_cleans==cleans0+2);
    active->controls.panel=RC_TOOLS;
    assert(!home_reader_night_body());
    active->controls.panel=RC_BODY;
    control(active,RC_NIGHT); home_process();
    assert(!home_reader_night_body());
    active->typography.current.turn_effect=0;
    full_count=0;
    before=full_completed;
    home_identity(NULL,NULL,true);
    home_navigate(true); home_process();
    assert(active->view==DASHBOARD && full_completed==before+1);
    active->dirty=true; home_process();
    assert(full_completed==before+1);
    home_identity(NULL,NULL,false);
    home_select_tab(1); home_process();
    assert(load(active,book_path,(mogo_position_t){0},true)); home_process();
    assert(full_completed==before+2);
    home_navigate(false); home_process();
    assert(active->view==SHELF && full_completed==before+3);
    assert(load(active,book_path,(mogo_position_t){0},true)); home_process();
    drag(342,1190,342,960); tap(342,1030);
    assert(active->controls.panel==RC_SEEK);
    touch(N_DOWN,535,1150); touch(N_UP,545,1150);
    assert(active->view==READING && active->controls.panel==RC_SEEK);
    tap(610,1150);
    assert(active->view==SHELF && !active->book && full_completed==before+5);
    close_home();
    unlink(book_path);
    puts("PASS reader periodic full refresh: turn-only cadence, ripple override, external reset, off mode and interval change");
}

int main(void) {
    frontlight_cases(&now);
    now=500;
    char fixture_root[PATH_MAX];
    assert(getcwd(fixture_root,sizeof fixture_root));
    energy_regression();
    assert(mogo_track_percent(INT_MIN)==0 && mogo_track_percent(342)==50 && mogo_track_percent(INT_MAX)==100);
    geometry();
    assert(home_create()); home_process();
    home_t *h=active;
    rc_state_t *s=&h->controls;
    tap(250,1160); assert(h->view==SHELF && h->shelf.visible==1);
    tap(90,221); assert(h->view==READING && writes==1);
    tap(500,420); uint32_t page2=active->book->progress.pos.offset;
    assert(page2 && writes==1 && active->book->pending_turns==1);
    drag(300,540,460,540); assert(active->book->progress.pos.offset==0);
    touch(N_DOWN,500,500); touch(N_MOVE,540,500); touch(N_UP,500,500);
    assert(active->book->progress.pos.offset==0);
    drag(340,1190,340,958); assert(s->panel==RC_TOOLS);
    tap(210,1150); assert(reading_mark_count(active->book)==1);
    tap(342,1030); assert(s->panel==RC_SEEK);
    unsigned before=writes;
    unsigned xfers=test_slider_transfers(), stopped=test_slider_stops(), rendered=frames;
    touch(N_DOWN,342,1036);
    assert(frames==rendered && test_slider_transfers()==xfers+2);
    assert(test_slider_strip().y>=RC_SEEK_Y && test_slider_strip().y+test_slider_strip().h<=RC_FLOAT_END);
    touch(N_MOVE,344,1040); touch(N_MOVE,346,1040);
    assert(frames==rendered && test_slider_transfers()==xfers+2 && s->anchor==346 && s->percent==51);
    now+=22; touch(N_HOLD,346,1040);
    assert(frames==rendered && test_slider_transfers()==xfers+4 && writes==before && s->dragging);
    fail_display=true;
    touch(N_UP,349,1040); assert(h->position_pending && writes==before && test_slider_stops()==stopped+1);
    fail_display=false; home_process();
    assert(writes==before+1 && !h->position_pending && s->panel==RC_SEEK);
    assert(active->book->progress.pos.offset==(h->src.source_size-1)*51/100);
    /* Cold-panel fallback still commits final position on release. */
    test_slider_set_cold(true);
    xfers=test_slider_transfers();
    touch(N_DOWN,342,1036); assert(s->preview_fallback && test_slider_transfers()==xfers);
    now+=30; touch(N_MOVE,420,1036); assert(test_slider_transfers()==xfers);
    touch(N_UP,420,1036);
    test_slider_set_cold(false);
    assert(active->book->progress.pos.offset>(h->src.source_size-1)*51/100);
    tap(570,960); assert(!active->book->progress.pos.offset);
    tap(342,1036); /* restore 50% before steppers */
    tap(598,1038); tap(598,1038); assert(s->settled==52);
    tap(86,1038); assert(s->settled==51);
    tap(570,960); assert(!active->book->progress.pos.offset);
    touch(N_DOWN,300,1040); touch(N_CANCEL,300,1040); touch(N_UP,540,1040);
    assert(!active->book->progress.pos.offset && !s->dragging);
    tap(100,959); assert(s->panel==RC_TOOLS);
    tap(342,1150); assert(s->panel==RC_LAYOUT);
    /* Font size slider right 'A' increments font_px; open Title Style, Spacing & Book Display. */
    uint8_t base_px=menu_format(h)->font_px;
    unsigned saved_formats=format_writes;
    uint32_t initial_style=h->engine.style_sig;
    tap(620,546); assert(menu_format(h)->font_px==base_px+1);
    assert(h->format_pending && h->typography.current.font_px==base_px && h->engine.style_sig==initial_style);
    tap(60,546); assert(menu_format(h)->font_px==base_px);
    assert(!h->format_pending && format_writes==saved_formats);
    tap(620,546); now+=200; tap(620,546);
    now+=FORMAT_IDLE_MS-1; home_process();
    assert(h->format_pending && menu_format(h)->font_px==base_px+2 && format_writes==saved_formats);
    assert(h->engine.style_sig==initial_style);
    now++; home_process();
    assert(!h->format_pending && h->typography.current.font_px==base_px+2 && format_writes==saved_formats+1);
    assert(h->engine.style_sig!=initial_style);
    tap(60,546); fail_save=true; now+=FORMAT_IDLE_MS; home_process(); fail_save=false;
    assert(!h->format_pending && menu_format(h)->font_px==base_px+2 && format_writes==saved_formats+2);
    tap(60,546); tap(60,546);
    /* Open Title Style (row 2 at y=784..860) and verify card bottom rounded corners are intact. */
    tap(340,822); assert(s->panel==RC_TITLE_STYLE);
    assert(!h->format_pending && h->typography.current.font_px==base_px && format_writes==saved_formats+3);
    /* Active card (slot 1 at y=743..957): bottom-left and bottom-right rounded corner arcs must have border ink, not white. */
    {
        unsigned bl_ink=0, br_ink=0;
        for (int dy=0;dy<20;dy++) for (int dx=0;dx<20;dx++) {
            if (mogo_gray(&h->c,36+dx,743+214-1-dy)<15) bl_ink++;
            if (mogo_gray(&h->c,36+612-1-dx,743+214-1-dy)<15) br_ink++;
        }
        assert(bl_ink>=30 && br_ink>=30);
    }
    tap(580,620); assert(menu_format(h)->title_size==READER_TITLE_SIZE_DEFAULT+READER_TITLE_SIZE_STEP);
    tap(420,620); assert(menu_format(h)->title_size==READER_TITLE_SIZE_DEFAULT);
    tap(340,1040); assert(menu_format(h)->title_style==READER_TITLE_EMBLEM);
    tap(603,462); assert(s->title_scroll==1);
    tap(64,462); assert(s->panel==RC_LAYOUT);
    /* Open Spacing (row 3 at y=868..944) and verify fast pipe slider drag. */
    tap(340,906); assert(s->panel==RC_SPACING);
    {
        unsigned x0=test_slider_transfers(), st0=test_slider_stops(), f0=frames;
        touch(N_DOWN,180,578);
        assert(test_slider_transfers()==x0+1 && frames==f0);
        now+=22; touch(N_MOVE,230,578);
        assert(test_slider_transfers()==x0+2 && frames==f0);
        touch(N_UP,230,578);
        assert(test_slider_stops()==st0+1 && frames>f0);
    }
    uint8_t ml0=menu_format(h)->margin_left, lp0=menu_format(h)->line_pct;
    tap(305,578); assert(menu_format(h)->margin_left==ml0+6);
    tap(305,770); assert(menu_format(h)->line_pct==lp0+10);
    tap(480,992); assert(menu_format(h)->indent==2);
    tap(580,1112); assert(menu_format(h)->indent_adjust==1);
    tap(420,1112); assert(menu_format(h)->indent_adjust==0);
    assert(h->format_pending);
    now+=FORMAT_IDLE_MS; home_process();
    assert(!h->format_pending && h->map.cells[0].x>=h->typography.current.margin_left);
    /* Back to Layout, open Book Display (row 4 at y=952..1028), toggle switches. */
    tap(64,477); assert(s->panel==RC_LAYOUT);
    tap(340,990); assert(s->panel==RC_BOOK_DISPLAY);
    tap(340,630); assert(menu_format(h)->book_styles==0);
    tap(340,630); assert(menu_format(h)->book_styles==1);
    tap(340,870); assert(menu_format(h)->compact_punct==0);
    tap(340,870); assert(menu_format(h)->compact_punct==1);
    tap(340,1110); assert(menu_format(h)->hide_images==1);
    tap(340,1110); assert(menu_format(h)->hide_images==0);
    tap(64,525); assert(s->panel==RC_LAYOUT);
    /* Cycle AA (row 6 at y=1120..1196), back to Tools, open Settings. */
    tap(340,1158); assert(menu_format(h)->aa==READER_AA_WEAK);
    tap(340,1158); assert(menu_format(h)->aa==READER_AA_OFF);
    tap(340,1158); assert(h->typography.current.aa==READER_AA_STANDARD);
    tap(64,445); tap(475,1150); assert(s->panel==RC_SETTINGS);
    /* Horizontal swipe switches Settings tabs; Page tab row 5 toggles Vertical text. */
    drag(520,700,140,700); assert(s->panel==RC_PAGE_SETTINGS);
    tap(340,900); assert(h->typography.current.vertical==1 && h->engine.valid && h->engine.vertical);
    tap(340,900); assert(h->typography.current.vertical==0 && h->engine.valid && !h->engine.vertical);
    drag(520,700,140,700); assert(s->panel==RC_REFRESH_SETTINGS);
    /* Row 1 (y=728..840) toggles reader turn ripple effect. */
    tap(340,780); assert(h->typography.current.turn_effect==1);
    drag(140,700,520,700); drag(140,700,520,700); assert(s->panel==RC_SETTINGS);
    tap(310,665); assert(s->panel==RC_TURN);
    /* 9-grid: tap cell 0 -> opens 10-action picker -> pick Next (choice 1) -> cancel at top-left. */
    tap(310,695); assert(s->panel==RC_GRID && !s->grid_pick);
    tap(109,275); assert(s->grid_pick==1);
    tap(490,675); assert(!s->grid_pick && s->draft.cells[0]==RC_NEXT);
    tap(74,50); assert(s->panel==RC_TURN && s->prefs.mode==RC_HORIZONTAL);
    /* Open again, pick Next for cell 0, test save failure then save success at top-right. */
    tap(310,695); tap(109,275); tap(490,675);
    fail_save=true; tap(610,50);
    assert(*notice_text && s->panel==RC_GRID && s->prefs.mode==RC_HORIZONTAL);
    fail_save=false; tap(610,50);
    assert(s->panel==RC_TURN && s->prefs.mode==RC_CUSTOM && persisted.cells[0]==RC_NEXT);
    tap(64,242); tap(310,784); assert(s->panel==RC_KEYS);
    tap(310,663); tap(476,680); assert(s->input.keys[0][RC_SINGLE]==RC_NEXT);
    tap(466,470); tap(310,663); tap(144,680); assert(s->input.keys[1][RC_SINGLE]==RC_PREVIOUS);
    tap(64,352); tap(64,468); tap(345,510); assert(s->panel==RC_BODY);
    unsigned before_ripples=reader_ripples;
    tap(90,260); assert(active->book->progress.pos.offset && reader_ripples==before_ripples+1);
    assert(home_reader_gesture(3,RC_SINGLE,now)); home_process(); assert(!active->book->progress.pos.offset);
    tap(341,610); tap(80,1150); tap(342,192); assert(s->panel==RC_MARKS);
    tap(300,337); assert(s->panel==RC_BODY);
    drag(342,1190,342,960); tap(80,1140); assert(s->panel==RC_TOC);
    tap(330,325); assert(s->panel==RC_BODY);
    drag(342,1190,342,960); tap(342,1030); touch(N_DOWN,369,1040);
    session++; home_process(); touch(N_UP,470,1040);
    assert(h->view==SHELF && s->panel==RC_BODY && !s->dragging);
    close_home(); assert(home_create());
    assert(active->controls.prefs.mode==RC_CUSTOM && active->settings.books->path[0]);
    close_home(); persisted.mode=255; assert(home_create());
    assert(active->controls.prefs.mode==RC_HORIZONTAL && active->settings.books->path[0]);
    home_process();
    assert(rename("chapters.epub",BOOK_ROOT "/chapters.epub")==0);
    assert(load(active,BOOK_ROOT "/chapters.epub",(mogo_position_t){0},true));
    home_process();
    assert(active->src.chapters==12);
    char spoken[128]={0};
    reader_text_t first={.bytes=spoken,.cap=sizeof spoken-1};
    mogo_type_t speech_type=book_type(active);
    assert(reader_engine_text(&active->engine,&speech_type,&active->typography.current,false,&first));
    assert(strstr(spoken,"Chapter 1") && !first.more);
    char chapter[128]={0};
    reader_text_t next_chapter={.bytes=chapter,.cap=sizeof chapter-1};
    reader_engine_clear_images(&active->engine);
    assert(reader_engine_chapter_text(&active->engine,&active->src,&speech_type,&active->typography.current,
                                      &next_chapter,never_stop,NULL));
    assert(!next_chapter.more && !strcmp(chapter,"Chapter 2") && !active->engine.chapter_index);
    char bytes[8];
    reader_text_t slice={.bytes=bytes,.cap=4};
    reader_text_append(&slice,"你好",6);
    assert(slice.length==3 && slice.more && !memcmp(bytes,"你",3));
    slice=(reader_text_t){.bytes=bytes,.cap=4,.skip=3};
    reader_text_append(&slice,"你好",6);
    assert(slice.length==3 && !slice.more && !memcmp(bytes,"好",3));
    drag(342,1190,342,960); tap(80,1150); tap(530,1120);
    assert(active->controls.first==9);
    tap(82,1106); assert(!active->controls.first);
    tap(598,1106); assert(active->controls.first==9);
    drag(300,360,300,530); assert(!active->controls.first);
    before=writes;
    tap(340,1106); assert(active->controls.panel==RC_PAGE_JUMP);
    drag(110,600,592,600); tap(105,520); tap(544,520);
    assert(active->controls.percent==100 && !active->controls.first && writes==before);
    tap(486,850); assert(active->controls.first==9 && writes==before);
    tap(300,325);
    assert(active->controls.panel==RC_BODY && active->book->progress.pos.chapter==9);
    drag(342,1190,342,960); tap(210,1150);
    tap(555,1030); assert(active->book->progress.pos.chapter==10);
    before=writes;
    tap(555,1030);
    assert(active->failed && writes==before && active->book->progress.pos.chapter==10);
    assert(strstr(active->src.bytes,"Chapter 11"));
    tap(80,1150); tap(342,192); tap(300,337);
    assert(active->controls.panel==RC_BODY && active->book->progress.pos.chapter==9);
    drag(342,1190,342,960); tap(210,1150); assert(reading_mark_count(active->book)==0);
    close_home();
    const char *path=BOOK_ROOT "/volumes.txt";
    const char *part1="\xef\xbb\xbf第一卷 星光\n";
    const char *part2="第一章 月光\n正文\n";
    FILE *f=fopen(path,"wb");
    assert(f && fprintf(f,"%s%s第二章 春天\n晴天\n第二卷 秋天\n第三章 落叶\n末尾",part1,part2)>0 && !fclose(f));
    reading_legacy_book_t *old=legacy.books;
    *old=(reading_legacy_book_t){.pos={0,strlen(part1)+strlen(part2)},.marked=1,.depth=1};
    strcpy(old->path,path);
    old->marks[0]=old->history[0]=(mogo_position_t){0,strlen(part1)};
    assert(home_create()); home_process();
    assert(load(active,path,old->pos,true)); home_process();
    assert(active->book->progress.pos.chapter==2 && active->book->marks->items[0].chapter==1 && active->book->progress.history[0].chapter==1);
    assert(active->book->progress.pos.offset==strlen(part1)+strlen(part2) && active->book->marks->items[0].offset==strlen(part1));
    assert(active->toc.visible==5 && !strcmp(mogo_chapter_title(&active->src,2),"第二章 春天"));
    drag(342,1190,342,960); tap(80,1150); tap(85,325);
    assert(active->controls.panel==RC_TOC && active->toc.visible==3);
    tap(300,411);
    assert(active->controls.panel==RC_BODY && active->book->progress.pos.chapter==3);
    turn(active,false); home_process();
    assert(active->book->progress.pos.chapter==2);
    drag(342,1190,342,960); tap(80,1150);
    assert(active->controls.panel==RC_TOC && active->toc.visible==5);
    tap(300,411); assert(active->book->progress.pos.chapter==1 && marked(active));
    tap(500,520); assert(active->book->progress.pos.chapter==2);
    drag(342,1190,342,960); tap(80,1150); tap(342,193);
    assert(active->controls.panel==RC_MARKS);
    drag(180,620,390,620); assert(active->controls.panel==RC_TOC);
    tap(580,112); assert(active->controls.panel==RC_BOOK_JUMP);
    before=writes;
    {
        unsigned x0=test_slider_transfers(), st0=test_slider_stops(), f0=frames;
        touch(N_DOWN,220,610);
        assert(test_slider_transfers()==x0+3 && frames==f0);
        now+=22; touch(N_MOVE,592,610);
        assert(test_slider_transfers()==x0+6 && frames==f0);
        touch(N_UP,592,610);
        assert(test_slider_stops()==st0+1 && frames>f0);
    }
    assert(active->controls.percent==100 && writes==before);
    tap(145,852); assert(active->controls.panel==RC_TOC && active->book->progress.pos.chapter==2 && writes==before);
    tap(580,112); tap(592,610); tap(478,852);
    assert(active->book->progress.pos.chapter==4 && active->controls.panel==RC_BODY && writes==before+1);
    close_home();
    assert(rename("authored.epub",BOOK_ROOT "/authored.epub")==0);
    assert(home_create()); home_process();
    assert(load(active,BOOK_ROOT "/authored.epub",(mogo_position_t){0},true));
    home_process();
    drag(342,1190,342,960); tap(80,1150); tap(300,325);
    assert(active->toc.visible==1 && active->controls.panel==RC_TOC);
    tap(85,325); tap(300,497);
    assert(!active->book->progress.pos.chapter && active->book->progress.pos.offset==strlen("序言\n") && active->controls.panel==RC_BODY);
    drag(342,1190,342,960); tap(80,1150); tap(300,583);
    assert(active->book->progress.pos.chapter==1 && !strcmp(active->src.bytes+active->book->progress.pos.offset,"月光"));
    drag(342,1190,342,960); tap(80,1150); before=writes; tap(300,669);
    assert(active->failed && writes==before && active->controls.panel==RC_TOC && active->book->progress.pos.chapter==1);
    close_home();
    assert(legacy.books->marks[0].chapter==0 && legacy.books->pos.chapter==0);
    durable_books();
    timing();
    recovery();
    paper_previews();
    stats_and_paper();
    annotations();
    annotation_formats();
    shelf_regression();
    cover_regression();
    wallpaper_regression();
    dashboard_regression();
    journal_regression();
    gallery_regression();
    clock_regression();
    calendar_regression();
    screenshot_regression();
    weather_regression();
    typography_regression();
    reader_input_regression();
    replay_regression();
    chrome_regression();
    nav_regression();
    theme_regression();
    file_hub_regression();
    assert(!chdir(fixture_root));
    reader_engine_alignment_regression(fixture_root);
    assert(!chdir(fixture_root));
    rx_regression();
    rx_network_regression();
    reader_refresh_regression();
    {
        /* Global gesture routing hooks: capture, horizontal zones, and edge_back unwind. */
        assert(home_create()); home_process();
        assert(active->view==DASHBOARD && active->dashboard.panel==DASH_NORMAL);
        assert(!home_edge_back());
        assert(home_horizontal_zone((point_t){100,200})==HOME_ZONE_ROOT);
        assert(home_horizontal_zone((point_t){100,UI_NAV_TOUCH_TOP+10})==HOME_ZONE_LOCAL);
        dashboard_edit(&active->dashboard,0,0);
        assert(home_horizontal_zone((point_t){100,200})==HOME_ZONE_BLOCK);
        assert(home_edge_back());
        home_process();
        assert(active->dashboard.panel==DASH_NORMAL && !home_edge_back());
        /* File Hub is a root page; File Manager unwinds to File Hub. */
        home_select_tab(2); home_process();
        assert(active->view==SHELF && active->files && active->hub);
        assert(home_horizontal_zone((point_t){300,400})==HOME_ZONE_ROOT);
        assert(!home_edge_back());
        active->hub=false;
        fm_open(&active->fm,STORAGE_SD_ROOT,HUB_ALL);
        assert(home_horizontal_zone((point_t){300,400})==HOME_ZONE_LOCAL);
        assert(home_edge_back());
        home_process();
        assert(active->hub);
        /* Shelf root rejects edge_back; sub-panel/selection accepts and unwinds. */
        home_select_tab(1); home_process();
        assert(library(active) && shelf_at_root(&active->shelf));
        assert(!home_edge_back());
        active->shelf.selecting=true;
        assert(home_edge_back());
        home_process();
        assert(!active->shelf.selecting && !home_edge_back());
        /* Reader: slider drag capture beats edges; edge_back unwinds panels then exits reader. */
        assert(load(active,BOOK_ROOT "/authored.epub",(mogo_position_t){0},true));
        home_process();
        assert(active->view==READING && active->controls.panel==RC_BODY);
        assert(!home_gesture_capture((point_t){20,400}));
        active->controls.panel=RC_LAYOUT;
        mogo_rect_t sr=rc_slider_rect(0);
        assert(home_gesture_capture((point_t){sr.x+120,sr.y+sr.h/2}));
        assert(home_edge_back()); home_process();
        assert(active->controls.panel==RC_TOOLS);
        assert(home_edge_back()); home_process();
        assert(active->controls.panel==RC_BODY);
        active->controls.input.locked=true;
        assert(!home_edge_back());
        active->controls.input.locked=false;
        assert(home_edge_back()); home_process();
        assert(active->view!=READING);
        close_home();
        puts("PASS global gesture hooks: slider capture, root/local/block zones and edge_back unwind");
    }
    puts("PASS reader gestures, toolbar, seek, display retry, preferences, 25 marks, 6 books, card replacement, retry, 30-day stats and paper");
}
