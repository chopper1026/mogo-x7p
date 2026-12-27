// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "gallery.h"

enum { READER_BG_SLOTS=3, READER_BG_RECENT=3*READER_BG_SLOTS, READER_BG_THUMB_W=136, READER_BG_THUMB_H=242,
       READER_BG_THUMB_BYTES=(READER_BG_THUMB_W*READER_BG_THUMB_H)/2 };

typedef struct {
    char active_path[STORAGE_PATH_MAX];
    char notice[96];
    uint8_t *full; /* 684x1216 column-major 4bpp matching mogo_canvas_t.bits for full_rotation */
    uint32_t full_session, full_revision;
    uint8_t full_rotation;
    char full_path[STORAGE_PATH_MAX];
    /* Sheet gallery state (allocated only while RC_PAPER / PREF_PAPER is open). */
    gallery_path_t *paths;
    uint32_t session, revision;
    unsigned count, page;
    bool open, offline, show_all;
    /* Visible slots borrow from the most recently used previews, newest first. */
    struct reader_bg_thumb *recent[READER_BG_RECENT];
    const uint8_t *thumbs[READER_BG_SLOTS];
    bool failed[READER_BG_SLOTS];
} reader_bg_t;

void reader_bg_init(reader_bg_t *bg, const char *saved_path);
void reader_bg_release_cache(reader_bg_t *bg);
void reader_bg_release_full(reader_bg_t *bg);
void reader_bg_sheet_open(reader_bg_t *bg, const char *root);
void reader_bg_sheet_close(reader_bg_t *bg);
bool reader_bg_sheet_toggle_scope(reader_bg_t *bg, const char *root);
bool reader_bg_sheet_page(reader_bg_t *bg, int delta);
/* Newly decoded slot, or -1 when no pixels changed. */
int reader_bg_sheet_warm(reader_bg_t *bg, cover_cancel_fn cancel);
bool reader_bg_select(reader_bg_t *bg, unsigned slot, unsigned rotation, bool english,
                      char *out_path, size_t out_cap);
void reader_bg_clear_active(reader_bg_t *bg);
bool reader_bg_ensure(reader_bg_t *bg, uint32_t session, unsigned rotation);
void reader_bg_composite(mogo_canvas_t *c, const reader_bg_t *bg);
const char *reader_bg_basename(const char *path);
