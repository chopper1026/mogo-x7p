// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "book_txt_codec.h"
#include "mogo_result.h"
#include <stdio.h>

enum { MOGO_PARTS_MAX=2048, MOGO_TOC_MAX=4096, MOGO_TITLE_BYTES=128 };
typedef struct {
    uint32_t source, part, text_offset;
    uint8_t level, reserved[3];
    char title[MOGO_TITLE_BYTES];
} mogo_heading_t;

/* TXT keeps the original encoded byte offset and the E4P layout position.
 * This layout is private to the X7P TXT cache. */
typedef struct {
    uint32_t magic, version, path_hash, total;
    int64_t modified;
    uint32_t sample, count, parts, encoding, bom, crc;
    uint32_t part_start[MOGO_PARTS_MAX];
    mogo_heading_t items[];
} mogo_index_t;

mogo_result_t mogo_txt_index(FILE *file,const char *path,uint32_t total,mogo_index_t **out);
bool mogo_index_matches(const mogo_index_t *index,const char *path,uint32_t total);
unsigned mogo_txt_chapter(const mogo_index_t *index,uint32_t offset);
bool mogo_txt_boundary(const mogo_index_t *index,FILE *file,uint32_t *offset,uint32_t lower,bool trim);
