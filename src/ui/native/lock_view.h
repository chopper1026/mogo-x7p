// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "mogo_native.h"
#include "app/home_header.h"

lock_face_t native_lock_sample(bool need_time);
static inline home_status_t native_status_sample(void) {
    return (home_status_t){native_lock_sample(true),native_wifi_connected(),native_bluetooth_enabled()};
}
void native_lock_paint(mogo_canvas_t *c,unsigned mode,bool english);
void native_lock_confirm(bool success);
void native_lock_leave(void);
bool native_lock_tick(mogo_canvas_t *c,bool english);
