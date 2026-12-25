// SPDX-FileCopyrightText: 2026 chopper1026
// SPDX-License-Identifier: GPL-3.0-only
// 中文：离线查词半屏抽屉（分页、中文逐字查词、英汉/英英切换），对齐 E4P 布局。
// English: Offline dictionary bottom sheet (pagination, Chinese per-char lookup, EN-ZH/EN-EN tabs) aligned with E4P.
#pragma once
#include "book/book_dictionary.h"
#include "reader_paint.h"
#include <stdbool.h>
#include <stddef.h>

enum { DICT_VIEW_HISTORY = 16, DICT_VIEW_HEIGHT = 584, DICT_VIEW_TOP = MOGO_HEIGHT - DICT_VIEW_HEIGHT };

typedef enum {
    DICT_ACT_NONE = 0,
    DICT_ACT_CLOSE,
    DICT_ACT_PREV,
    DICT_ACT_NEXT,
    DICT_ACT_EN_ZH,
    DICT_ACT_EN_EN,
    DICT_ACT_CHAR,
} dict_action_t;

typedef struct {
    bool open;
    bool can_char;
    bool char_mode;
    book_dictionary_kind_t kind;
    size_t offset;
    size_t next_offset;
    size_t history[DICT_VIEW_HISTORY];
    size_t depth;
    char query[128];
} dict_view_t;

void dict_view_reset(dict_view_t *v);
void dict_view_ready(dict_view_t *v, const book_dictionary_result_t *r, const char *query,
                     book_dictionary_kind_t kind, bool char_mode);
bool dict_view_step(dict_view_t *v, const book_dictionary_result_t *r, dict_action_t act);
dict_action_t dict_view_hit(const dict_view_t *v, int x, int y);
void dict_view_draw(mogo_canvas_t *c, const dict_view_t *v, const book_dictionary_result_t *r,
                    bool english_ui);
