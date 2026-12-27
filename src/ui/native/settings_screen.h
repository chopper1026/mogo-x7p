// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "mogo_native.h"
#include "app/settings_view.h"

void settings_init(void);
bool settings_signature(char text[64],bool save);
unsigned settings_shot_key(void);
bool settings_body_changed(unsigned tab);
void settings_body(mogo_canvas_t *,unsigned tab,bool english,const char *shelf);
void settings_select(pref_action_t);
void settings_start_oobe(void);
bool native_oobe_complete(void);
void settings_detail_draw(mogo_canvas_t *,bool english);
void settings_detail_scope(touch_scope_t *);
void settings_detail_touch(point_t first,point_t last);
bool settings_detail_back(void);
void settings_detail_close(void);
bool settings_detail_changed(void);
bool settings_paper_step(mogo_canvas_t *);
bool settings_guide_connected(void);
bool settings_guide_meter(mogo_canvas_t *);
