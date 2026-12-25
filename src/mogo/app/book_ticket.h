/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：10 款阅读票根矢量样式渲染接口（邮票、火漆信封、横腰封、竖腰封）。
 * English: Ten vector reading-ticket styles (stamps, wax-sealed envelope, horizontal/vertical obis).
 */
#pragma once

#include "display/canvas.h"
#include "services/book_wallpaper.h"
#include "services/dashboard_excerpt.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    TICKET_STYLE_STAMP_CLASSIC = 0,
    TICKET_STYLE_STAMP_SHEET = 1,
    TICKET_STYLE_STAMP_STUB = 2,
    TICKET_STYLE_ENVELOPE_WAX = 3,
    TICKET_STYLE_OBI_H_CLASSIC = 4,
    TICKET_STYLE_OBI_H_CENTER = 5,
    TICKET_STYLE_OBI_H_SLIM = 6,
    TICKET_STYLE_OBI_V_CLASSIC = 7,
    TICKET_STYLE_OBI_V_CENTER = 8,
    TICKET_STYLE_OBI_V_SPLIT = 9,
} book_ticket_style_t;

typedef struct {
    char title[256];
    char author[128];
    char excerpt[BOOK_EXCERPT_CAP];
    bool has_progress;
    unsigned chapter;
    unsigned pct;
    bool has_date;
    int year;
    int month;
    int mday;
    char date_str[16];
    char date_compact[16];
    bool has_today;
    unsigned long long today_min;
    unsigned today_turns;
    unsigned long long total_hours;
    unsigned long long total_min;
    unsigned total_turns;
    bool has_days;
    uint32_t recent_days[30];
    const uint8_t *cover_gray;
    unsigned cover_w;
    unsigned cover_h;
    bool cover_background;
    uint8_t contrast;
} book_ticket_data_t;

const char *book_ticket_style_name(uint8_t style, bool english);
bool book_ticket_style_uses_inset(uint8_t style);
void book_ticket_cover_bg_draw(mogo_canvas_t *c, const uint8_t *gray, unsigned w, unsigned h);
void book_ticket_style_draw(mogo_canvas_t *c, uint8_t style, const book_ticket_data_t *data, bool english);
