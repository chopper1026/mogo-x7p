// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "canvas.h"

enum { RIPPLE_BANDS=8, RIPPLE_LIMIT=64, RIPPLE_LUT_BYTES=64 };
typedef enum { RIPPLE_OFF, RIPPLE_RTL, RIPPLE_LTR } ripple_direction_t;
typedef struct {
    ripple_direction_t direction;
    bool shelf_exit;
} ripple_request_t;

/* The LCD worker owns this allocation until scan completion. The ordinary
 * old/new shadow remains in its original encoding throughout the transfer. */
typedef struct {
    uint8_t pixels[MOGO_PIXELS];
    uint8_t phases[RIPPLE_LIMIT][RIPPLE_LUT_BYTES];
    uint32_t frequency[RIPPLE_BANDS][256];
    uint8_t sequence[256][RIPPLE_LIMIT],representative[256];
    uint8_t index[RIPPLE_BANDS][256];
    uint8_t delay[256],pair[256];
} home_ripple_t;

typedef void (*ripple_fill_t)(uint32_t *,uint32_t);
unsigned home_ripple_build(home_ripple_t *,const uint8_t *mixed,ripple_request_t,
                           unsigned frames,ripple_fill_t fill,uint32_t *lut);
/* One synchronous draw_rect only. */
void epd_home_ripple_stage(ripple_request_t);
/* Only this pointer may be interpreted as a full column-major GRAY4 canvas. */
void epd_home_columns_stage(const uint8_t *bits);
