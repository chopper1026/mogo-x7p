// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reader.h"
#include "services/reader_presets.h"

enum { RC_TOOLS_Y=MOGO_HEIGHT-120, RC_FLOAT_END=RC_TOOLS_Y-18,
       RC_BAR_Y=RC_FLOAT_END-84, RC_SEEK_Y=RC_FLOAT_END-152,
       RC_TRACK_X=144, RC_TRACK_W=MOGO_WIDTH-2*RC_TRACK_X,
       RC_SLOP=24, RC_SWIPE=120, RC_PREVIEW_MS=22, RC_ROWS=7, RC_EDIT_ROWS=6, RC_TOC_ROWS=9, RC_HL_ROWS=5, RC_HL_EDIT_ROWS=4 };
typedef enum { RC_BODY, RC_TOOLS, RC_SEEK, RC_TOC, RC_LAYOUT, RC_SPACING, RC_SETTINGS,
               RC_PAPER, RC_MARKS, RC_MARK_EDIT, RC_MARK_CONFIRM, RC_PAGE_JUMP, RC_BOOK_JUMP, RC_HL, RC_HL_EDIT, RC_HL_CONFIRM,
               RC_PAGE_SETTINGS, RC_REFRESH_SETTINGS, RC_TURN, RC_KEYS, RC_BIND, RC_AUTO, RC_GRID, RC_TYPOGRAPHY, RC_CHROME, RC_FONTS, RC_WEIGHT,
               RC_TITLE_STYLE, RC_BOOK_DISPLAY } rc_panel_t;
typedef enum { RC_HORIZONTAL, RC_VERTICAL, RC_CUSTOM, RC_SWIPE_ONLY } rc_mode_t;
/* Stable cell values match the product settings. Retired IDs stay unused. */
typedef enum { RC_PREVIOUS=0, RC_NEXT=1, RC_SHOW=2, RC_RETURN=4, RC_REFRESH=5,
               RC_NONE=6, RC_LIGHT=8, RC_TOUCH, RC_BACK, RC_CHAPTER_UP, RC_CHAPTER_DOWN,
               RC_CONTENTS=13, RC_BOOKMARK=14, RC_CAPTURE, RC_NIGHT=17, RC_INHERIT,RC_TTS=19,
               RC_TYPE=20, RC_CONFIG, RC_EXIT, RC_COLLAPSE, RC_ORIGIN, RC_MINUS,
               RC_PLUS, RC_TRACK, RC_EXPAND, RC_PREV_CH, RC_NEXT_CH, RC_CLOSE,
               RC_PAGE_UP, RC_PAGE_DOWN, RC_SAVE, RC_CANCEL, RC_TEN_UP, RC_TEN_DOWN, RC_SELECT_PAGE,
               RC_SELECT_BOOK, RC_LIST_MARKS, RC_EDIT, RC_SELECT_ALL, RC_DELETE, RC_DISMISS, RC_LIST_HL,
               RC_PRESETS, RC_BG_SCOPE, RC_BG_PREV, RC_BG_NEXT, RC_INDENT_MINUS, RC_INDENT_RESET, RC_INDENT_PLUS,
               RC_TITLE_MINUS, RC_TITLE_RESET, RC_TITLE_PLUS,
               RC_ROW=60, RC_FOLD=80, RC_CHROME_ACTION=100, RC_BG_ITEM=140, RC_GRID_PICK=150,
               RC_INDENT=170, RC_SLIDER_MINUS=180, RC_SLIDER_PLUS=190, RC_SLIDER_TRACK=200 } rc_action_t;
typedef struct {
    uint8_t mode, cells[9], margin, spacing, reverse_keys;
} rc_preferences_t;
typedef struct {
    uint8_t seconds, locked, keys[2][3];
} rc_input_t;
typedef struct {
    bool active,armed;
    uint32_t start,last,interacted;
} rc_timer_t;
typedef struct {
    rc_panel_t panel;
    rc_input_t input;
    rc_timer_t timer;
    unsigned binding;
    rc_preferences_t prefs, draft;
    unsigned first, percent, settled;
    int anchor;
    bool dragging, preview, preview_submitted, preview_fallback;
    uint32_t preview_at;
    mogo_position_t origin;
    uint8_t origin_percent;
    /* Active 9-grid cell picker (0 = closed, 1..9 = cell index + 1). */
    uint8_t grid_pick;
    /* Active typography pill slider drag (0 = none, 1 = font size, 2..8 = spacing sliders 1..7). */
    uint8_t slider_drag;
    int slider_val;
    /* Title style sheet scroll slot (0..4). */
    uint8_t title_scroll;
} rc_state_t;
typedef struct {
    bool tts_busy;
    bool english, marked, dark, seekable, marks_error, can_undo;
    bool status;
    const char *book_title;
    const char *font_name;
    int weight;
    unsigned refresh_count;
    unsigned size, progress, chapters, chapter, mark_count, guide;
    unsigned page_cur, page_total;
    unsigned selected_count, paper;
    const reader_format_t *format;
    struct {
        bool offline, show_all;
        unsigned count, page, pages;
        const char *active_name, *notice;
        struct {
            const char *name;
            const uint8_t *pixels;
            unsigned w, h;
            bool active;
        } items[3];
    } bg;
    struct {
        const char *title,*quote,*note;
        unsigned chapter;
        bool current,selected;
    } marks[RC_ROWS];
    const char *title;
    unsigned visible,toc_total,book_progress,target;
    const char *preview;
    struct {
        const char *title;
        unsigned chapter,level;
        bool parent,closed;
    } entries[RC_TOC_ROWS];
} rc_view_t;

rc_preferences_t rc_defaults(void);
bool rc_valid(const rc_preferences_t *p);
void rc_cycle_cell(rc_preferences_t *p, unsigned cell);
void rc_set_cell(rc_preferences_t *p, unsigned cell, unsigned choice_index);
int rc_cell_choice(unsigned action);
rc_action_t rc_body_tap(const rc_preferences_t *,mogo_body_t,int x,int y);
rc_action_t rc_body_swipe(mogo_body_t,int x,int y,int end_x,int end_y);
rc_action_t rc_tap(const rc_preferences_t *p, int x, int y);
rc_action_t rc_swipe(int x, int y, int end_x, int end_y);
rc_action_t rc_hit(rc_panel_t panel, int x, int y);
rc_action_t rc_hit_state(const rc_state_t *s, int x, int y);
mogo_rect_t rc_slider_rect(unsigned slider);
unsigned rc_preview_rects(const rc_state_t *s, mogo_rect_t out[3]);
int rc_slider_value_at(unsigned slider, int x);
unsigned mogo_track_percent(int x);
void rc_drag(rc_state_t *state, int x, bool begin);
void rc_cancel_drag(rc_state_t *state);
void rc_paper_thumb(mogo_canvas_t *,unsigned slot,const uint8_t *pixels,unsigned w,unsigned h,bool active);
void rc_paint(mogo_canvas_t *c,const rc_state_t *s,const rc_view_t *v,mogo_glyph_fn draw);
void rc_preview(mogo_canvas_t *c,unsigned percent,mogo_glyph_fn draw);
void rc_slider_preview(mogo_canvas_t *c,unsigned slider,int value,bool english,mogo_glyph_fn draw);

static inline bool rc_jumping(rc_panel_t p) { return p==RC_PAGE_JUMP || p==RC_BOOK_JUMP; }
static inline int rc_indent(unsigned level) { return level<3?level*24:72; }
unsigned rc_jump_page(unsigned pct,unsigned pages);
void rc_jump_preview(mogo_canvas_t *c,const rc_state_t *s,const rc_view_t *v,mogo_glyph_fn draw);
void rc_jump_drag_preview(mogo_canvas_t *c,const rc_state_t *s,const rc_view_t *v,mogo_glyph_fn draw);

static inline bool rc_marks(rc_panel_t p) { return p==RC_MARKS || p==RC_MARK_EDIT || p==RC_MARK_CONFIRM; }

static inline bool rc_highlights(rc_panel_t p) { return p==RC_HL || p==RC_HL_EDIT || p==RC_HL_CONFIRM; }
static inline int rc_rows(rc_panel_t p) {
    if (rc_highlights(p)) return p==RC_HL?RC_HL_ROWS:RC_HL_EDIT_ROWS;
    if (rc_marks(p)) return p==RC_MARKS?RC_ROWS:RC_EDIT_ROWS;
    return RC_TOC_ROWS;
}
