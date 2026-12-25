// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "display/canvas.h"
#include "ui_nav_layout.h"
#include "../../../assets/mogo/tabs.inc"

#include "app/nav_theme.h"
_Static_assert(sizeof mogo_tabs==4*44*44/2,"tab dimensions");
static inline void mogo_nav_draw(mogo_canvas_t *c,unsigned active) {
    nav_paint(c,0,active);
}
