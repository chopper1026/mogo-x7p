// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reader_paint.h"
#include "services/gallery.h"

typedef enum { PHOTO_STAY, PHOTO_EXIT, PHOTO_CHOOSE, PHOTO_NAV } gallery_result_t;
void gallery_draw(painter_t p,const gallery_t *g,bool picker,bool crop,bool english);
gallery_result_t gallery_input(gallery_t *g,bool picker,int x,int y,int step,bool back);
