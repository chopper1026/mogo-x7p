// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "display/canvas.h"
#include "services/reading_sync.h"

typedef struct {
    sync_status_t view;
    uint32_t card,selected,refreshed;
    unsigned page;
    bool host,hotspot,invalid,active;
    char entry[SYNC_DIGITS+1];
} sync_screen_t;
typedef enum { SYNC_STAY,SYNC_EXIT,SYNC_WIFI_SETTINGS,SYNC_AP_SETTINGS } sync_action_t;
void sync_screen_close(sync_screen_t *s);
bool sync_screen_tick(sync_screen_t *s,uint32_t now);
sync_action_t sync_screen_input(sync_screen_t *s,bool back,int swipe,int a,int b,int x,int y);
void sync_screen_progress(mogo_canvas_t *c,const sync_status_t *v,bool english);
void sync_screen_draw(mogo_canvas_t *c,const sync_screen_t *s,bool english);
