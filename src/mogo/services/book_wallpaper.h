// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "cover/thumbnail.h"
#include "display/canvas.h"
#include "storage.h"

enum {
    WALL_DEFAULT = 0,
    WALL_FIT = 1,
    WALL_CROP = 2,
    WALL_ART_FIT = 3,
    WALL_ART_CROP = 4,
    WALL_OFF_FIT = 5,
    WALL_OFF_CROP = 6,
    WALL_CLOCK = 7,
    WALL_CLOCK_WIDE = 8,
    WALL_ALMANAC = 9,
    WALL_MONTH = 10,
    WALL_TICKET_TRANS = 11,
    WALL_TICKET_COVER = 12,
    WALL_COLLAGE = 13,
    WALL_BOOKMARK_FIT = 14,
    WALL_BOOKMARK_CROP = 15,
};
enum { TICKET_STYLE_COUNT = 10 };
static inline bool calendar_wall(unsigned mode) { return mode==WALL_ALMANAC || mode==WALL_MONTH; }
static inline bool clock_wall(unsigned mode) { return mode==WALL_CLOCK || mode==WALL_CLOCK_WIDE; }
static inline bool custom_wall(unsigned mode) { return mode>=WALL_ART_FIT && mode<=WALL_OFF_CROP; }
static inline bool bookmark_wall(unsigned mode) { return mode==WALL_BOOKMARK_FIT || mode==WALL_BOOKMARK_CROP; }
static inline bool ticket_wall(unsigned mode) { return mode==WALL_TICKET_TRANS || mode==WALL_TICKET_COVER; }
static inline bool collage_wall(unsigned mode) { return mode==WALL_COLLAGE; }
static inline bool fit_wall(unsigned mode) { return mode==WALL_FIT || mode==WALL_ART_FIT || mode==WALL_OFF_FIT || mode==WALL_BOOKMARK_FIT; }
static inline bool book_wall(unsigned mode) { return mode==WALL_FIT || mode==WALL_CROP; }
static inline bool overlay_wall(unsigned mode) { return mode==WALL_TICKET_TRANS || bookmark_wall(mode); }
typedef struct { uint8_t standby,shutdown,hint,reserved; } wallpaper_settings_t;
typedef struct {
    char path[STORAGE_PATH_MAX];
    uint32_t session,revision;
    cover_image_t image;
    /* Runtime only, never written to the wallpaper preferences. */
    enum { COVER_ORIGINAL, COVER_CACHED, COVER_TITLE } source;
    bool retryable;
} book_wallpaper_t;

void book_wallpaper_clear(book_wallpaper_t *wall);
void book_wallpaper_prepare(book_wallpaper_t *wall,const char *path,const char *card);
bool book_wallpaper_ready(const book_wallpaper_t *wall,const char *path);
bool book_wallpaper_draw(const cover_image_t *image,mogo_canvas_t *canvas,mogo_rect_t area,bool crop);
bool bookmark_cover_draw(const uint8_t *gray,const uint8_t *alpha,unsigned w,unsigned h,
                         mogo_canvas_t *canvas,mogo_rect_t area,bool crop);
wallpaper_settings_t home_wallpaper_settings(void);
bool home_wallpaper_apply(wallpaper_settings_t prefs);
bool home_wallpaper_draw(mogo_canvas_t *canvas,mogo_rect_t area,uint8_t mode);
void home_wallpaper_preview(bool enter);
bool home_wallpaper_retry_cover(void);
