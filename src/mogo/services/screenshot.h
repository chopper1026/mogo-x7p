// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "display/canvas.h"
#include <time.h>

/* UI thread owns the clean canvas. A NULL local time selects sequential names. */
bool screenshot_save(const mogo_canvas_t *canvas,const char *card,const struct tm *local);
