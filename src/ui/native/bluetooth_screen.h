// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "mogo_native.h"
typedef enum { BT_PREVIOUS, BT_NEXT, BT_BACK, BT_LIGHT, BT_LOCK, BT_REFRESH, BT_CAPTURE, BT_NONE } bt_action_t;
void bluetooth_open(void);
void bluetooth_close(void);
bool bluetooth_back(void);
bool bluetooth_changed(void);
unsigned bluetooth_layout(void);
void bluetooth_draw(mogo_canvas_t *,bool english);
void bluetooth_tap(point_t,point_t);
bt_action_t bluetooth_poll(void);
