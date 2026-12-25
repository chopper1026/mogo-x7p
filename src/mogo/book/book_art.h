// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    char author[128];
    uint8_t *data;
    size_t size;
} book_art_t;
/* Output is initially empty. Caller releases data with mogo_free. */
bool epub_art(const char *path,book_art_t *out,size_t limit);
bool palm_art(const char *path,book_art_t *out,size_t limit);
