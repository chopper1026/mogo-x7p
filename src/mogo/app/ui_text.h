// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reader.h"

enum chart_align { ALIGN_LEFT, ALIGN_RIGHT, ALIGN_CENTER };
enum { UI_FIT=0, UI_VALUE=1, UI_READER=2, UI_BOLD=4 };

/* Measured relative to the line origin. Measurement and paint use the
 * same fallback chain, including when only one face has a character. */
typedef struct { int left,top,right,bottom; } ui_ink_t;
typedef struct {
    int advance, ascent, descent;
    ui_ink_t ink;
} ui_glyph_metrics_t;
enum { UI_GLYPH_BOLD=1, UI_GLYPH_ITALIC=2, UI_GLYPH_ROTATE_CW=4, UI_GLYPH_BASELINE=8 };
int ui_text_glyph(mogo_canvas_t *,int,int,uint32_t,unsigned,int,int,bool,ui_ink_t *);
int ui_text_glyph_styled(mogo_canvas_t *,int x,int y,uint32_t cp,unsigned px,int ink,int paper,
                         bool reader,int extra_weight,unsigned flags,ui_glyph_metrics_t *metrics);
/* Bounded in-memory embedded book font registry (EPUB @font-face / WOFF1). */
bool ui_text_book_font_add(uint32_t family_key,const uint8_t *sfnt,size_t len);
void ui_text_book_font_select(uint32_t family_key);
void ui_text_book_fonts_clear(void);
unsigned ui_text_book_font_count(void);
unsigned ui_zoom(void);
int ui_px(int base);
int ui_fixed_run_n(mogo_canvas_t *,int x,int cy,int px,const char *,size_t bytes,int ink,int paper,bool reader);
int ui_fixed_run(mogo_canvas_t *,int x,int cy,int px,const char *,int ink,int paper,bool reader);
int ui_fit_px(int px,int width,int height,const char *text);
/* x anchors the specified edge or center. Pass already scaled pixels here.
 * UI_VALUE keeps long values readable and elides only whole codepoints. */
int ui_line_px(mogo_canvas_t *,int x,int cy,int width,int height,int px,const char *,
               enum chart_align,int ink,int paper,unsigned flags);
void ui_wrap(mogo_canvas_t *,mogo_rect_t,int base,const char *,int lines,enum chart_align,int ink);
static inline int ui_line(mogo_canvas_t *c,int x,int cy,int w,int h,int base,const char *s,
                          enum chart_align align,int ink,int paper) {
    return ui_line_px(c,x,cy,w,h,ui_px(base),s,align,ink,paper,UI_FIT);
}
