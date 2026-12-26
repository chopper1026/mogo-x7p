// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "display/canvas.h"

enum { HUB_SHORTCUT_COUNT = 6 };

typedef enum {
    HUB_NONE,HUB_WIFI,HUB_AP,HUB_USB,HUB_SYNC,
    HUB_BOOKS,HUB_FONTS,HUB_WALLS,HUB_COVERS,HUB_BACKGROUNDS,HUB_IMAGES,HUB_ALL
} hub_action_t;

typedef struct {
    uint64_t total,used;
    bool mounted;
    int counts[HUB_SHORTCUT_COUNT];
} file_hub_t;

enum {
    FILE_IC_WIFI=0, FILE_IC_AP=1, FILE_IC_USB=2, FILE_IC_DOWNLOAD=3,
    FILE_IC_BOOK_OPEN=4, FILE_IC_TYPE=5, FILE_IC_TICKET=6, FILE_IC_BOOKMARK=7,
    FILE_IC_CONTRAST=8, FILE_IC_FOLDER=9, FILE_IC_FOLDER_OPEN=10,
    FILE_IC_FOLDER_INPUT=11, FILE_IC_FOLDER_SYNC=12, FILE_IC_FILE=13,
    FILE_IC_PAGER_FIRST=14, FILE_IC_LEFT=15, FILE_IC_RIGHT=16, FILE_IC_PAGER_LAST=17
};

const char *file_hub_directory(hub_action_t choice);
hub_action_t file_hub_hit(int x,int y);
void file_sync_icon(mogo_canvas_t *c,int x,int y,bool join);
void file_icon_draw(mogo_canvas_t *c,unsigned k,int cx,int cy,int size,int ink);
typedef struct { unsigned line,offset; } hub_warm_t;
bool file_hub_warm_glyph(hub_warm_t *cursor,bool english);
/* On interruption the caller must discard all six candidate counts. */
bool file_hub_probe_counts(const char *sd_root,int counts[HUB_SHORTCUT_COUNT],
                           bool (*stop)(void *),void *ctx);
bool file_hub_scan_counts(const char *sd_root,int counts[HUB_SHORTCUT_COUNT]);
void file_hub_draw(mogo_canvas_t *c,const file_hub_t *h,bool english);
