// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "canvas.h"
void theme_pack_gray8(const uint8_t *gray,int width,int height,uint8_t *packed);
void theme_header(mogo_canvas_t *,const uint8_t *art,int bottom,bool home,int spine_x);
/* One UI-owned slot per root tab. The generation changes whenever art is replaced. */
typedef struct header_entry header_entry_t;
typedef struct { header_entry_t *slot[4]; } header_cache_t;
typedef enum { HEADER_BYPASS, HEADER_MISS, HEADER_HIT, HEADER_PATCH } header_result_t;
header_result_t theme_header_cached(header_cache_t *,unsigned tab,uint32_t generation,
                                    mogo_canvas_t *,const uint8_t *art,int bottom,int spine_x);
void theme_header_clear(header_cache_t *);
void theme_preview(mogo_canvas_t *,const uint8_t *art,int height,mogo_rect_t dest);
bool theme_live_preview(mogo_canvas_t *,const uint8_t *,mogo_rect_t,int radius,int fade_px);
