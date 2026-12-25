// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "journal_draw.h"
#include "services/journal_store.h"

typedef struct {
    journal_store_t store;
    reading_stats_ui_state_t ui;
    uint32_t attempted;
} journal_screen_t;
typedef enum { JOURNAL_STAY, JOURNAL_EXIT, JOURNAL_OPEN } journal_command_t;
const char *journal_notice(const journal_store_t *,bool available,bool english);
void journal_enter(journal_screen_t *,unsigned style);
journal_command_t journal_input(journal_screen_t *,bool available,bool back,int swipe,
                                int x,int y,int x0,int y0);
void journal_draw(mogo_canvas_t *,const journal_screen_t *,bool available,bool english);

