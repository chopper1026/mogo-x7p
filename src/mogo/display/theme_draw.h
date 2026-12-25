// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "canvas.h"
void theme_pack_gray8(const uint8_t *gray,int width,int height,uint8_t *packed);
void theme_header(mogo_canvas_t *,const uint8_t *art,int bottom,bool home,int spine_x);
void theme_preview(mogo_canvas_t *,const uint8_t *art,int height,mogo_rect_t dest);
bool theme_live_preview(mogo_canvas_t *,const uint8_t *,mogo_rect_t,int radius,int fade_px);
