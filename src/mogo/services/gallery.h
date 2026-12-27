// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "book_wallpaper.h"

enum { GALLERY_LIMIT=96, GALLERY_ROWS=8 };
typedef char gallery_path_t[STORAGE_PATH_MAX];
typedef enum {
    GALLERY_ALL, GALLERY_FOLDER, GALLERY_WALL, GALLERY_ROTATE,
    GALLERY_COVERS, GALLERY_WALL_DIR, GALLERY_COVERS_DIR
} gallery_kind_t;
typedef struct {
    gallery_path_t *paths;
    uint32_t session,revision;
    unsigned count,index,page;
    bool error,limited,mounted;
    book_wallpaper_t photo;
} gallery_t;

bool gallery_filename(const char *name);
bool gallery_path(const char *root,const char *path);
void gallery_close(gallery_t *g);
void gallery_open(gallery_t *g,const char *root,const char *selected,gallery_kind_t kind);
bool gallery_current(const gallery_t *g);
bool gallery_select(gallery_t *g,unsigned index);
bool gallery_read(book_wallpaper_t *photo,const char *path,uint32_t session);
bool gallery_read_thumb(cover_image_t *out,const char *path,uint32_t session,
                        unsigned max_w,unsigned max_h,bool crop,
                        cover_cancel_fn cancel,void *cancel_ctx,bool *cancelled_out);
bool gallery_read_alpha(const char *path,uint32_t session,
                        uint8_t **out_gray,uint8_t **out_alpha,unsigned *out_w,unsigned *out_h,
                        uint32_t *out_rev);
bool gallery_read_alpha_thumb(const char *path,uint32_t session,
                              unsigned max_w,unsigned max_h,
                              cover_cancel_fn cancel,void *cancel_ctx,bool *cancelled_out,
                              uint8_t **out_gray,uint8_t **out_alpha,unsigned *out_w,unsigned *out_h);
bool gallery_render(const cover_image_t *image,mogo_canvas_t *c,mogo_rect_t area,bool crop,bool wallpaper);
