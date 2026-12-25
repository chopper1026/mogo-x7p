// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "canvas.h"

/* Both the ink and the theme's white mask follow the measured number and unit. */
static inline mogo_rect_t streak_spine(int x,int i) {
    static const int widths[]={18,19,17,20,18,19,20};
    int h=44+i*5;
    return (mogo_rect_t){x,144-h,widths[i],h};
}
