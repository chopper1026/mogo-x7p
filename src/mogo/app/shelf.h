// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "services/shelf_store.h"
#include "ui_keyboard.h"

typedef enum {
    SH_BOOKS, SH_FOLDERS, SH_INITIALS, SH_SEARCH, SH_DETAIL, SH_CONFIRM,
    SH_CAT_LIST, SH_CAT_ACTIONS, SH_CAT_EDIT, SH_CAT_ORDER,
    SH_CAT_BOOKS, SH_CAT_FILTER, SH_CAT_BOOK_INFO, SH_CAT_SEL_ACTIONS, SH_CAT_PREVIEW
} shelf_panel_t;

typedef enum {
    SH_STAY, SH_OPEN, SH_WRITE, SH_CLEAR_PROGRESS, SH_DELETE_BOOKS,
    SH_CAT_CREATE, SH_CAT_RENAME, SH_CAT_MOVE, SH_CAT_UNCLASSIFY,
    SH_CAT_REORDER, SH_CAT_PREP_DELETE, SH_CAT_EXEC_DELETE,
    SH_OPEN_FILE_MGR, SH_EXIT, SH_RESCAN
} shelf_action_t;

typedef enum {
    SH_CONF_HIDE = 0,
    SH_CONF_CLEAR = 1,
    SH_CONF_DELETE = 2,
} shelf_confirm_t;

typedef struct { uint8_t style,titles,progress,reserved; } shelf_settings_t;
enum { SH_RAIL=1, SH_ACRYLIC=2, SH_LIST=5, SH_NOTEPAD=6 };

typedef struct {
    shelf_settings_t prefs;
    shelf_store_t store;
    shelf_panel_t panel;
    int visible,page,category_page,index;
    int sort;
    char category[STORAGE_PATH_MAX],query[65],prefix[65],draft[65];
    bool uncategorized,hidden,selecting,bulk,failed,repeated;
    uint32_t mask;
    ui_text_edit_t edit;
    unsigned flag;
    bool value;
    shelf_confirm_t confirm_kind;
    /* Category management sub-UI state (aligned with E4P book_category_ui). */
    shelf_panel_t cat_parent, cat_edit_parent, cat_preview_parent, search_parent;
    bool cat_picker, cat_renaming, cat_review, cat_selecting_only, cat_bulk_parent;
    int cat_page, cat_book_page, cat_preview_parent_page, cat_book_info, cat_order_delta;
    int cat_filter; /* -1 = All, 0 = Uncategorized, >=1 = folder index + 1 */
    char cat_source[97], cat_dest[97], cat_draft[97], cat_notice[128], cat_query[65];
    ui_text_edit_t cat_input;
    shelf_plan_t cat_plan;
} shelf_t;

void shelf_filter(shelf_t *s);
void shelf_cancel(shelf_t *s);
void shelf_turn(shelf_t *s,int delta);
void shelf_draw(painter_t p,const shelf_t *s,bool available,bool english);
int shelf_hit(const shelf_t *s,int x,int y);
bool shelf_point_on_book(const shelf_t *s,int x,int y);
bool shelf_at_root(const shelf_t *s);
shelf_action_t shelf_back(shelf_t *s);
shelf_action_t shelf_tap(shelf_t *s,int x,int y,bool hold,uint32_t now);
void shelf_written(shelf_t *s,bool ok);
int shelf_keyboard_top(const shelf_t *s);
bool shelf_is_category_panel(const shelf_t *s);
void shelf_cat_open(shelf_t *s,bool picker,bool from_bulk,bool start_create);
void shelf_cat_open_books(shelf_t *s,const char *dest_folder,bool selecting_only);
void shelf_cat_finish(shelf_t *s,shelf_action_t cmd,file_tree_err_t err,unsigned changed,bool english);
int shelf_cat_visible_item(const shelf_t *s,int row);

int shelf_rows(const shelf_t *s);
void shelf_prepare(shelf_t *s);

/* Packed column writes are safe only inside existing portrait damage. */
static inline bool shelf_direct(const mogo_canvas_t *c,int x,int y,int w,int h) {
    if (!c || !c->bits || c->rotation || x<0 || y<0 || x>MOGO_WIDTH-w || y>MOGO_HEIGHT-h) return false;
    mogo_rect_t d=c->dirty;
    return x>=d.x && y>=d.y && x+w<=d.x+d.w && y+h<=d.y+d.h;
}
bool shelf_warm(shelf_t *s);
typedef struct shelf_cache shelf_cache_t;
shelf_cache_t *shelf_cache_take(shelf_t *s);
void shelf_cache_park_store(shelf_cache_t *cache,shelf_store_t *store,
                            const reading_recent_t recent[READING_RECENT]);
bool shelf_cache_restore_store(shelf_t *s,shelf_cache_t **cache,
                               const reading_recent_t recent[READING_RECENT]);
void shelf_cache_restore(shelf_t *s,shelf_cache_t **cache);
void shelf_cache_clear(shelf_cache_t **cache);
/* May sort the retiring mini-library scan. Keep only first-page identities. */
void shelf_cache_seed(shelf_cache_t **cache,const shelf_t *layout,shelf_store_t *scan);
bool shelf_cache_prime(shelf_cache_t *cache,const char *card);
void shelf_paper(painter_t p,bool selecting,bool english);
void shelf_notepad_thumbnail(painter_t p,mogo_rect_t bounds);
void shelf_acrylic_guard(painter_t p,mogo_rect_t r);
void shelf_rail(painter_t p,bool dark,int top);
void shelf_pack_cover(shelf_cover_t *slot,const uint8_t *gray);

shelf_settings_t home_shelf_settings(void);
bool home_shelf_apply(shelf_settings_t prefs);
