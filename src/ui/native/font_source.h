// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "font_library.h"
#include "font_prefetch.h"
#include "compute_reader_font.h"

typedef struct {
    crf_context *context;
    crf_font_identity id;
} font_source_t;
/* Storage lock held, source validated. No borrowed pointers leave this call. */
bool fonts_table_copy(const crf_font_identity *id,uint32_t pos,void *dst,size_t n);
#ifdef MOGO_ACPU_FONT
bool fonts_verify_glyph(const font_source_t *,unsigned px,crf_glyph glyph,int baseline,const uint8_t *pixels);
/* Both block functions run under the storage lock after source validation. */
bool font_block_copy(const crf_font_identity *,uint32_t pos,void *dst,size_t n);
void font_block_store(const crf_font_identity *,uint32_t pos,const void *data,size_t n);
bool fonts_snapshot_reader(char path[FONT_PATH_BYTES],uint32_t *session_out,crf_font_identity *id);
bool fonts_reader_cached(uint32_t cp,unsigned px,uint32_t generation);
bool font_prefetch_take(const crf_font_identity *,uint32_t cp,unsigned px,crf_glyph *,int *,uint8_t *,size_t);
#endif
const font_source_t *fonts_source(font_role_t role);
