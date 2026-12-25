// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "mogo_native.h"

void time_screen_open(void);
bool time_screen_back(void);
bool time_screen_changed(void);
unsigned time_screen_layout(void);
void time_screen_draw(mogo_canvas_t *,bool english);
void time_screen_tap(point_t first,point_t last);
