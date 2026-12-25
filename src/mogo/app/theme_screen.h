// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reader_paint.h"
#include "services/theme_service.h"

typedef struct {
    theme_service_t service;
    theme_gallery_t gallery;
    unsigned pack,page,list;
    bool nav,detail,confirm,builtin,visible,pending,presented,home;
    unsigned style,last_bg;
    theme_request_t request;
    char item[THEME_BG_CODE_MAX];
    bool (*set_style)(unsigned);
    uint32_t media;
} theme_screen_t;
void theme_enter(theme_screen_t *,bool menu);
void theme_leave(theme_screen_t *);
bool theme_tick(theme_screen_t *,int32_t day);
void theme_draw(painter_t,const theme_screen_t *,bool english);
void theme_presented(theme_screen_t *);
bool theme_action(theme_screen_t *,bool back,int swipe,int x,int y);
static inline unsigned theme_page_size(const theme_screen_t *s) {
    if (!s->detail) return 3;
    if (s->nav) return 4;
    return s->service.header.catalog.packs[s->pack].rotation==THEME_BG_ROTATION_SOLAR_TERM?12:6;
}
static inline unsigned theme_pages(const theme_screen_t *s) {
    const theme_layer_t *l=s->nav?&s->service.menu:&s->service.header;
    unsigned count=s->detail?s->gallery.count:l->catalog.pack_count+s->nav;
    return count?(count-1)/theme_page_size(s)+1:1;
}

