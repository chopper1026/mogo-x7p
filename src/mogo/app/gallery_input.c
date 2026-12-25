// SPDX-License-Identifier: GPL-3.0-only
#include "gallery_view.h"
#include "ui/ui_nav_layout.h"

gallery_result_t gallery_input(gallery_t *g,bool picker,int x,int y,int step,bool back) {
    if (!gallery_current(g)) return PHOTO_EXIT;
    if (g->photo.image.gray) {
        if (!step && !back) {
            if (picker) {
                if (x>=168 && x<516 && y>=1072 && y<1148) return PHOTO_CHOOSE;
                if (x>=134 || y>=160) return PHOTO_STAY;
            } else step=x<228?-1:x>456?1:0;
        }
        if (back || !step) book_wallpaper_clear(&g->photo);
        else if (step>0?g->index+1<g->count:g->index>0) gallery_select(g,g->index+step);
    } else if (back) return PHOTO_EXIT;
    else if (step) {
        if (step>0?(g->page+1)*GALLERY_ROWS<g->count:g->page>0) g->page+=step;
    } else if (y<160 && x<134) return PHOTO_EXIT;
    else if (y>=UI_NAV_TOUCH_TOP && !picker) return PHOTO_NAV;
    else if (x>=36 && x<648 && y>=214 && y<214+101*GALLERY_ROWS && (y-214)%101<84)
        gallery_select(g,g->page*GALLERY_ROWS+(y-214)/101);
    return PHOTO_STAY;
}
