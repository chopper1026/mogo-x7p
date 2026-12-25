// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "services/reader_presets.h"
#include "ui_keyboard.h"

enum { TYPE_KEY_TOP=560 };
typedef enum { TYPE_CLOSED,TYPE_GUIDE,TYPE_SLOTS,TYPE_ACTIONS,TYPE_REPLACE,TYPE_DELETE,TYPE_NAME } type_panel_t;
typedef struct {
    reader_format_t current;
    reader_face_t face;
    preset_store_t store;
    type_panel_t panel;
    unsigned slot;
    bool error,repeated;
    char draft[PRESET_NAME];
    ui_text_edit_t edit;
} typography_t;

void reading_guides(mogo_canvas_t *,const mogo_page_map_t *,const reader_format_t *,bool dark);
void typography_draw(painter_t,const typography_t *,bool dark,bool english);
void typography_close(typography_t *);
bool typography_input(typography_t *,bool dark,int x,int y,int sx,int sy,bool back,uint32_t ms,
                      bool (*save)(const reader_format_t *),bool (*restore)(const preset_slot_t *));
