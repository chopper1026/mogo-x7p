// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "mogo_native.h"
#include "app/home_header.h"

/* X7P v1 ordering. Cellular and haptics have no native service here. */
typedef enum {
    Q_WIFI,Q_BLUETOOTH,Q_REFRESH,Q_LIGHT,Q_MEMORY,Q_LOCK,Q_CAPTURE,Q_ROTATION,
    Q_NONE,Q_BRIGHTNESS,Q_TEMPERATURE
} quick_action_t;
typedef struct { uint8_t count,order[Q_NONE]; } quick_layout_t;
#define QUICK_DEFAULT {7,{Q_WIFI,Q_BLUETOOTH,Q_REFRESH,Q_LIGHT,Q_ROTATION,Q_MEMORY,Q_LOCK,Q_CAPTURE}}
typedef struct {
    home_status_t status;
    quick_layout_t layout;
    bool wifi,frontlight,light,expanded,mode_available,english;
    uint8_t brightness,temperature;
    int shown_height;
    const char *notice;
} quick_status_t;

bool quick_layout_valid(const quick_layout_t *);
bool quick_edit(quick_layout_t *,int row,int x);
bool quick_allowed(native_page_t page);
bool quick_pull(point_t start,point_t end);
int quick_height(const quick_status_t *);
int quick_level(quick_action_t,int x);
quick_action_t quick_hit(const quick_status_t *,point_t);
void quick_draw(mogo_canvas_t *,const quick_status_t *);
/* Only the panel receives the overlay. Restore the canvas before returning. */
bool quick_show(mogo_canvas_t *c,quick_status_t *menu,const char *message);
bool quick_update_slider(mogo_canvas_t *,quick_status_t *,quick_action_t);
bool quick_hide(mogo_canvas_t *c,int shown_height);

/* A NULL menu selects the dedicated brightness page, which also allows 0%. */
typedef struct {
    const quick_status_t *menu;
    quick_action_t item;
    int x,applied,painted;
    uint32_t frame_at;
    bool active,submitted,fallback;
} light_drag_t;
bool quick_preview_slider(const quick_status_t *,quick_action_t,int x);
void light_drag_start(light_drag_t *,const quick_status_t *,quick_action_t,int x);
bool light_drag_process(light_drag_t *);
bool light_drag_finish(light_drag_t *,bool commit,uint8_t *previous);
