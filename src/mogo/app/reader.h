// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "book/document.h"
#include "display/canvas.h"
#include "book/reader_selection.h"

typedef int (*mogo_glyph_fn)(mogo_canvas_t *canvas, int x, int y, uint32_t scalar,
                             unsigned size, int ink, int paper);
enum {
    MOGO_GLYPHS=2048, READER_TOP=142, READER_BOTTOM=1114,
    READER_PX_MIN=18, READER_PX_MAX=90, READER_PX_DEFAULT=38,
    READER_MARGIN_X_MAX=96, READER_MARGIN_Y_MAX=138, READER_MARGIN_STEP=6,
    READER_LINE_PCT_MIN=100, READER_LINE_PCT_MAX=200, READER_LINE_PCT_STEP=10,
    READER_PARA_STOPS=11,
    READER_TRACK_MIN=-15, READER_TRACK_MAX=15,
    READER_INDENT_MAX=3, READER_INDENT_ADJ_MIN=-100, READER_INDENT_ADJ_MAX=100,
    READER_TITLE_SIZE_MIN=36, READER_TITLE_SIZE_MAX=108, READER_TITLE_SIZE_STEP=6, READER_TITLE_SIZE_DEFAULT=48,
};
typedef enum {
    READER_TITLE_EMBLEM=0, READER_TITLE_FRAME=1, READER_TITLE_MARK=2,
    READER_TITLE_PLAIN=3, READER_TITLE_ORIGINAL=4, READER_TITLE_DIAMOND=5,
    READER_TITLE_COUNT=6
} reader_title_style_t;
typedef enum { READER_AA_STANDARD=0, READER_AA_WEAK=1, READER_AA_OFF=2 } reader_aa_t;
static inline int reader_margin(unsigned preset) { return 18+16*(int)preset; }
static inline uint8_t reader_legacy_px(unsigned size) { return size==0?30:size==2?48:38; }
static inline uint8_t reader_para_pct(unsigned idx) {
    static const uint8_t stops[READER_PARA_STOPS]={0,5,10,15,20,25,30,40,50,75,100};
    return idx<READER_PARA_STOPS?stops[idx]:25;
}
static inline int reader_para_index(unsigned pct) {
    for (unsigned i=0;i<READER_PARA_STOPS;i++) if (reader_para_pct(i)==pct) return (int)i;
    return -1;
}
typedef struct { int top,bottom; } mogo_body_t;
typedef struct {
    unsigned size, margin, spacing;
    bool dark;
    mogo_body_t body;
    /* Extended typography fields; font_px==0 preserves legacy 3-step presets. */
    uint8_t font_px;
    uint8_t margin_left, margin_right;
    uint8_t margin_top, margin_bottom;
    uint8_t line_pct, para_pct;
    int8_t tracking;
    uint8_t indent;
    int8_t indent_adjust;
    uint8_t aa;
    uint8_t title_style, title_size;
    bool vertical, book_styles, book_fonts, compact_punct, text_ink, hide_images;
} mogo_type_t;
typedef struct {
    book_layout_glyph_t cells[MOGO_GLYPHS];
    // Source offsets include encoded CRLFs and multi-scalar source units.
    struct { uint32_t start,end; } source[MOGO_GLYPHS];
    char utf8[MOGO_GLYPHS*4+1];
    size_t len,count;
    mogo_body_t body;
} mogo_page_map_t;
typedef struct {
    mogo_position_t next;
    bool more;
} mogo_page_result_t;
mogo_page_result_t mogo_draw_text_page(mogo_canvas_t *canvas, const mogo_page_source_t *s,
                                     mogo_position_t pos, mogo_type_t style,
                                     mogo_glyph_fn draw, mogo_page_map_t *map);

/* Logical page text, independent of selection capacity. A slice ends at a
 * UTF-8 boundary and may be followed by another slice of the same page. */
typedef struct {
    char *bytes;
    size_t cap,skip,length,seen;
    bool more;
} reader_text_t;
void reader_text_append(reader_text_t *text,const char *src,size_t size);
mogo_page_result_t reader_plain_text(const mogo_page_source_t *src,mogo_position_t pos,
    mogo_type_t style,mogo_glyph_fn draw,reader_text_t *text);
