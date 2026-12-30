// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "mogo_native.h"
#include "app/settings_view.h"

void wifi_screen_open(void);
void wifi_screen_scope(touch_scope_t *);
void wifi_screen_draw(mogo_canvas_t *,bool english);
bool wifi_screen_back(void);
bool wifi_screen_tap(point_t first,point_t last);
void wifi_password_open(void);
void wifi_password_scope(touch_scope_t *);
void wifi_password_close(void);
void wifi_password_draw(mogo_canvas_t *,bool english);
bool wifi_password_tap(point_t first,point_t last);
