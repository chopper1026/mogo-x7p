// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "mogo_native.h"
static inline bool file_transfer_page(native_page_t p) {
    return p==N_HOTSPOT || p==N_WIFI_TRANSFER || p==N_USB;
}
void transfer_screen_open(native_page_t page);
void transfer_screen_close(void);
void transfer_screen_resume(void);
void transfer_screen_draw(mogo_canvas_t *c,bool english);
bool transfer_screen_changed(void);
bool transfer_screen_input(point_t from,point_t to,bool back,bool english);
bool transfer_screen_back(bool english);
