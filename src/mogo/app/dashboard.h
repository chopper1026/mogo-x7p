// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "home_components.h"
#include "home_header.h"
#include "weather_draw.h"
#include "reader_paint.h"
#include "journal_draw.h"
#include "shelf.h"
#include "services/dashboard_excerpt.h"

typedef struct {
    char layout[APP_HOME_GRID_STR_CAP];
    uint8_t border,reading,chart,recent,hide_streak,reserved[3];
} dashboard_record_t;
typedef enum { DASH_NORMAL,DASH_EDIT,DASH_MOVE,DASH_PRESETS,DASH_ADD,DASH_APPEAR,DASH_STATS,DASH_WEATHER_PANEL,DASH_THEME } dash_panel_t;
typedef struct {
    app_home_grid_t grid;
    dashboard_record_t prefs;
    dash_panel_t panel;
    int selected;
    unsigned col,row;
    bool failed;
} dashboard_t;
typedef struct {
    book_shelf_entry_t book;
    shelf_cover_t art;
    uint32_t revision;
} dash_title_t;
enum { DASH_MINI=5 };
typedef struct {
    dash_title_t titles[DASH_MINI+1]; /* 0 reserved for continue reading. */
    unsigned count,selected,next;
    uint32_t session,revision;
    const char *root,*index_file;
    uint32_t directory_revision,index_revision;
    char reading_path[STORAGE_PATH_MAX];
    mogo_position_t position;
    bool primed,scanned,ready,excerpt;
} dash_books_t;
typedef struct {
    const app_weather_view_t *weather;
    int64_t utc;
    const dash_books_t *books;
    const dash_title_t *reading;
    const char *excerpt;
    const reading_journal_model_t *model;
    const reading_journal_date_t *today;
    const char *notice;
    home_status_t status;
    bool english,available,pressed;
} dash_view_t;

typedef struct {
    home_status_t status;
    unsigned nav_theme;
    const char *weather_summary;
    const char *theme_summary;
    const char *nav_bg_summary;
    const char *notice;
    bool english;
} dash_appear_view_t;
typedef enum {
    APPEAR_NONE = 0,
    APPEAR_EDIT_LAYOUT,
    APPEAR_BORDER,
    APPEAR_READING,
    APPEAR_CHART,
    APPEAR_WEATHER,
    APPEAR_STREAK,
    APPEAR_THEME,
    APPEAR_NAV_THEME,
    APPEAR_NAV_BG,
    APPEAR_BACK,
    APPEAR_HOME,
} dash_appear_hit_t;

bool dashboard_init(dashboard_t *d,const dashboard_record_t *record);
void dashboard_edit(dashboard_t *d,int x,int y);
void dashboard_back(dashboard_t *d);
bool dashboard_change(dashboard_t *d,int x,int y,bool (*save)(const dashboard_record_t *));
int dashboard_draw(painter_t p,const dashboard_t *d,const dash_view_t *view);
void dashboard_overlay(painter_t p,const dashboard_t *d,bool english);
void dashboard_appear_draw(painter_t p,const dashboard_t *d,const dash_appear_view_t *v);
dash_appear_hit_t dashboard_appear_hit(const dashboard_t *d,unsigned nav_theme,int x,int y,unsigned *value);
typedef enum { DASH_NONE,DASH_READ,DASH_OPEN_SHELF,DASH_JOURNAL,DASH_WEATHER,
               DASH_SHUFFLE,DASH_SELECT,DASH_BOOK,DASH_CUSTOMIZE,DASH_PREFERENCES,
               DASH_MODE,DASH_CHART } dash_action_t;
dash_action_t dashboard_hit(const dashboard_t *d,const dash_books_t *books,int x,int y,unsigned *index);
void dash_books_release(dash_books_t *b);
/* Drop only mini-library slots 1..5 while keeping the current reading book's
 * cover and author warm across reading; promote mini index when >= 0. */
void dash_books_drop_mini(dash_books_t *b,int promote_mini);
/* Prime just the reading card. The mini-library and embedded art run at idle. */
void dash_books_prime(dash_books_t *,const dashboard_t *,const reading_recent_t *,
                      dash_excerpt_t *,const char *card);
bool dash_books_step(dash_books_t *b,const dashboard_t *d,const reading_recent_t *recent,
                     dash_excerpt_t *last,const char *card,const char *root,const char *file,uint32_t seed,
                     const shelf_t *layout,shelf_cache_t **cache);
bool dash_books_current(const dash_books_t *books);
unsigned dashboard_icon_pixel(unsigned i,unsigned x,unsigned y);
void dashboard_bounds(uint32_t,unsigned,int *,int *);
int dashboard_glyph(mogo_canvas_t *,int,int,uint32_t,unsigned,int,int);
