// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "gallery.h"

typedef struct {
    uint32_t seed,position;
    uint8_t interval,shuffle,used,reserved;
} wall_order_t;
typedef struct {
    wallpaper_settings_t prefs;
    wall_order_t order;
    gallery_path_t paths[2];
} wall_record_v2_t;
typedef struct {
    wallpaper_settings_t prefs;
    wall_order_t order;
    gallery_path_t paths[2];
    gallery_path_t bookmark_path;
    uint8_t ticket_style;
    uint8_t off_ticket_style;
    uint8_t reserved[2];
} wall_record_t;
typedef struct {
    uint8_t *gray;
    uint8_t *alpha;
    unsigned width,height;
} bookmark_image_t;
typedef struct {
    char path[STORAGE_PATH_MAX];
    uint32_t session,revision;
    bookmark_image_t image;
} bookmark_art_t;
typedef struct {
    wall_record_t saved;
    book_wallpaper_t cache[2];
    bookmark_art_t bookmark;
    wall_order_t pending;
    bool staged,shown,dirty;
    uint32_t attempt;
} wall_art_t;
static inline unsigned wall_locks(unsigned preset) {
    static const uint8_t counts[]={0,1,2,3,5,10};
    return preset<sizeof counts?counts[preset]:0;
}
bool wall_record_valid(const wall_record_t *record,const char *root);
void wall_art_release(wall_art_t *art);
bool wall_art_rotate(wall_art_t *art,const char *root);
void wall_art_prepare(wall_art_t *art,const char *root);
bool wall_art_draw(wall_art_t *art,mogo_canvas_t *c,mogo_rect_t area,uint8_t mode);
void wall_art_presented(wall_art_t *art);
bool home_wallpaper_set_image(book_wallpaper_t *choice,bool off);
bool home_wallpaper_set_bookmark(const char *path,uint32_t session);
const char *home_wallpaper_path(bool off);
const char *home_wallpaper_bookmark_path(void);
uint8_t home_wallpaper_ticket_style(bool off);
bool home_wallpaper_set_ticket_style(bool off,uint8_t style);
wall_order_t home_wallpaper_order(void);
bool home_wallpaper_set_rotation_ex(uint8_t interval,uint8_t shuffle,bool crop);
bool home_wallpaper_set_rotation(uint8_t interval,uint8_t shuffle);
bool home_wallpaper_rotate(bool shuffle);
void home_wallpaper_presented(void);
void home_wallpaper_unlocked(void);
void home_wallpaper_idle(void);
bool home_wallpaper_draw_face(mogo_canvas_t *canvas,mogo_rect_t area,uint8_t mode,
                              bool off,bool preview,uint8_t ticket_style,bool english);
