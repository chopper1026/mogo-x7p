/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：D 版书架拼贴渲染：原比例圆角封面共用 15° 旋转与柔和投影，叠白色贴纸描边书架标题与藏书数。
 * English: D-style bookshelf collage: aspect-preserved rounded covers rotated 15 deg with soft shadows and white-edged captions.
 */
#pragma once

#include "display/canvas.h"
#include <stdbool.h>
#include <stdint.h>

enum { COLLAGE_MAX_BOOKS = 15 };

typedef struct {
    const char *path;
    const char *title;
    const char *author;
    uint32_t recent;
    uint32_t size;
} collage_book_entry_t;

typedef bool (*collage_load_cover_fn)(const collage_book_entry_t *book,
                                      uint8_t **out_gray, unsigned *out_w, unsigned *out_h,
                                      void *ctx);

bool book_lock_collage_render(mogo_canvas_t *c,
                              const collage_book_entry_t *books, unsigned count,
                              unsigned total_books,
                              const char *device_name, bool english,
                              collage_load_cover_fn loader, void *ctx);
