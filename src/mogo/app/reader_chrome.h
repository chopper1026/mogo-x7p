// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reader_paint.h"
#include "home_header.h"

enum { SLOT_BLANK,SLOT_TITLE,SLOT_CHAPTER,SLOT_PAGE,SLOT_BOTH,SLOT_PERCENT,SLOT_CLOCK,
       SLOT_BATTERY,SLOT_DATE,SLOT_ICON,SLOT_COMBINED,SLOT_COUNT };
typedef struct {
    uint8_t items[6],height[2],visible[2],status,progress;
} chrome_config_t;
typedef struct {
    const char *title,*chapter;
    unsigned page,total,percent;
    home_status_t status;
    bool english,dark;
} chrome_data_t;
enum { CH_BACK,CH_DEFAULT,CH_PROGRESS,CH_VISIBLE,CH_HEIGHT=5,CH_SELECT=9,CH_SET=15,CH_NONE=26 };
chrome_config_t chrome_defaults(bool reset);
bool chrome_valid(const chrome_config_t *);
mogo_body_t chrome_body(const chrome_config_t *);
int chrome_hit(int x,int y);
bool chrome_update(chrome_config_t *,int action,unsigned slot);
bool chrome_needs_pages(const chrome_config_t *,bool editing);
void chrome_draw_header(painter_t,const chrome_config_t *,const chrome_data_t *);
void chrome_draw_footer(painter_t,const chrome_config_t *,const chrome_data_t *);
static inline void chrome_draw(painter_t p,const chrome_config_t *c,const chrome_data_t *d) {
    chrome_draw_header(p,c,d);
    chrome_draw_footer(p,c,d);
}
void chrome_editor(painter_t,const chrome_config_t *,const chrome_data_t *,unsigned slot);
