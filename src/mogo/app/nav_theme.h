// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reader_paint.h"
#include "ui/ui_nav_layout.h"

enum { NAV_STYLES=15, NAV_NONE=16 };
unsigned nav_theme_of(unsigned style);
unsigned nav_background_of(unsigned style);
unsigned nav_with_theme(unsigned style,unsigned theme);
const char *nav_bg_name(unsigned bg,bool english);
void nav_art(mogo_canvas_t *,unsigned style,unsigned active,const uint8_t *art);
void nav_paint(mogo_canvas_t *,unsigned style,unsigned active);
int nav_tab(int x,int y,int end_x,int end_y);
unsigned nav_with_background(unsigned style,unsigned bg);
void nav_builtin_preview(mogo_canvas_t *,unsigned bg,int x,int y,int w);
void nav_live_preview(mogo_canvas_t *,unsigned style,const uint8_t *art,int x,int y,int w,int active);
