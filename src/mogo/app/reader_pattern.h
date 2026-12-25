// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "display/canvas.h"

enum { PAPER_WHITE, PAPER_GRID, PAPER_DOTS };
/* Draw only the black samples. White samples leave the existing ink intact. */
void reader_pattern(mogo_canvas_t *c,unsigned paper,mogo_rect_t bounds);
