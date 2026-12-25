// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "book/book_reading_line.h"
#include "app/reader_chrome.h"
#include <stdbool.h>
#include <stddef.h>

enum { PRESET_SLOTS=5,PRESET_NAME=48, FONT_PATH_BYTES=288, FONT_WEIGHT_LIMIT=32 };
typedef struct {
    char path[FONT_PATH_BYTES];
    int8_t weight;
    uint8_t present;
    uint8_t reserved[2];
} reader_face_t;
typedef struct {
    uint8_t size,spacing,margin,paper;
    uint8_t line,follow;
    int8_t offset;
    book_guide_t guide;
    chrome_config_t bars;
    /* Extended typography & refresh fields (format v3 / preset v5). */
    uint8_t font_px;
    uint8_t margin_left,margin_right,margin_top,margin_bottom;
    uint8_t line_pct,para_pct;
    int8_t tracking;
    uint8_t indent;
    int8_t indent_adjust;
    uint8_t aa,turn_effect;
    /* Title style, vertical flow & rich display fields (format v4 / preset v6). */
    uint8_t title_style,title_size;
    uint8_t vertical,book_styles,book_fonts,compact_punct,text_ink,hide_images;
} reader_format_t;
typedef struct {
    reader_format_t format;
    char name[PRESET_NAME];
    uint8_t used,reserved[3];
    reader_face_t face;
} preset_slot_t;
typedef struct {
    preset_slot_t slots[PRESET_SLOTS];
    uint32_t session,revision;
    const char *root;
    bool loaded;
} preset_store_t;

static inline void reader_format_fill_extended(reader_format_t *f) {
    if (!f) return;
    static const uint8_t margins[3]={18,36,48};
    static const uint8_t lines[3]={120,130,150};
    f->font_px=reader_legacy_px(f->size);
    f->margin_left=f->margin_right=margins[f->margin<3?f->margin:1];
    f->margin_top=f->margin_bottom=0;
    f->line_pct=lines[f->spacing<3?f->spacing:1];
    f->para_pct=0;
    f->tracking=0;
    f->indent=0;
    f->indent_adjust=0;
    f->aa=READER_AA_STANDARD;
    f->turn_effect=0;
}
static inline void reader_format_fill_display(reader_format_t *f) {
    if (!f) return;
    f->title_style=READER_TITLE_ORIGINAL;
    f->title_size=READER_TITLE_SIZE_DEFAULT;
    f->vertical=0;
    f->book_styles=1;
    f->book_fonts=1;
    f->compact_punct=1;
    f->text_ink=1;
    f->hide_images=0;
}
bool reader_format_valid(const reader_format_t *);
bool preset_decode(const void *,size_t,preset_slot_t out[PRESET_SLOTS]);
bool presets_open(preset_store_t *,const char *root,uint32_t session);
bool presets_current(const preset_store_t *);
bool presets_change(preset_store_t *,unsigned slot,const preset_slot_t *next);

