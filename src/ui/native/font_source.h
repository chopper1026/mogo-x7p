// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "font_library.h"
#include "compute_reader_font.h"

typedef struct {
    crf_context *context;
    crf_font_identity id;
} font_source_t;
const font_source_t *fonts_source(font_role_t role);
