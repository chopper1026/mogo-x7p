// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "display/canvas.h"

typedef struct {
    int percent; /* -1 means unavailable */
    bool charging,full;
} lock_charge_t;
typedef struct {
    bool valid;
    int hour,minute,month,day,weekday,year;
    lock_charge_t charge;
} lock_face_t;
static inline bool lock_badge(lock_charge_t charge) { return charge.charging || charge.full; }
lock_charge_t lock_charge_sample(bool valid,int percent,bool usb,bool charging);
void lock_charge_draw(mogo_canvas_t *c,int x,int y,lock_charge_t charge,bool english);
void lock_clock_draw(mogo_canvas_t *c,lock_face_t face,bool wide,bool english);
typedef void (*lock_draw_fn)(mogo_canvas_t *,lock_face_t,bool,bool);
bool lock_face_preview(mogo_canvas_t *c,mogo_rect_t area,lock_face_t face,bool variant,bool english,lock_draw_fn draw);
