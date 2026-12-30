// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "mogo_native.h"
#include "services/reader_presets.h"

typedef enum { FONT_SYSTEM, FONT_READER, FONT_SAMPLE } font_role_t;
typedef enum { FONT_OK, FONT_BAD, FONT_GONE, FONT_NO_SPACE, FONT_SAVE_ERROR } font_result_t;
void fonts_snapshot(reader_face_t *);
font_result_t fonts_restore(const reader_face_t *);

/* UI thread only. The empty name is the built-in font, always at index 0. */
void fonts_init(void);
void fonts_release(void);
void fonts_end_frame(void);
void fonts_trim_masks(void);
void fonts_reclaim_masks(size_t floor);
void fonts_trim_index(void);
bool fonts_warm_index(void); /* UI idle only, under the storage lock. */
bool fonts_resume_index(void); /* Same lock, no new index allocation. */
unsigned fonts_index_percent(void);
bool fonts_poll(void);
void fonts_scan(void);
void fonts_close_list(void);
unsigned fonts_count(void);
unsigned fonts_selected(font_role_t role);
bool fonts_same(void);
bool fonts_missing(font_role_t role);
bool fonts_partial(void);
const char *fonts_name(font_role_t role);
const char *fonts_item(unsigned index);
font_result_t fonts_choose(font_role_t role,unsigned index,bool both);
font_result_t fonts_recommended(void);
int fonts_weight(void);
bool fonts_set_weight(int steps);
void fonts_set_aa(uint8_t mode);
uint8_t fonts_aa(void);
bool fonts_sample(unsigned index);
void fonts_sample_end(void);
int reader_glyph(mogo_canvas_t *,int,int,uint32_t,unsigned,int,int);
int sample_glyph(mogo_canvas_t *,int,int,uint32_t,unsigned,int,int);
void reader_fonts_draw(mogo_canvas_t *,unsigned page,bool english,bool weight);
const char *fonts_error(font_result_t,bool english);
int reader_fonts_hit(int x,int y,bool weight);
unsigned reader_fonts_per_page(void);
