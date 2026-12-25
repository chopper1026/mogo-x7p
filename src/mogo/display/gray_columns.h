// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "canvas.h"
#include "../../boards/epd_e0470a03_57x/epd_gray_pixels.h"

/* Portrait canvas columns already run along the panel scanline. Reverse
 * column order only. Each source byte contains even y in its low nibble. */
static inline EPD_GRAY_HOT int32_t gray_columns_merge(const uint8_t *bits,uint8_t *mixed,
    epd_gray_dirty_t *dirty,uint8_t *coverage,epd_gray_dirty_t *covered,epd_gray_area_t area)
{
    _Static_assert(MOGO_HEIGHT==EPD_GRAY_NATIVE_WIDTH && MOGO_WIDTH==EPD_GRAY_NATIVE_HEIGHT &&
                   MOGO_HEIGHT%4==0,"X7pro column geometry");
    int32_t delta=0;
    const unsigned end=area.y1+1u;
    bool whole=!area.x0 && !area.y0 && area.x1==MOGO_WIDTH-1 && end==MOGO_HEIGHT;
    if (whole) epd_gray_cover_span(coverage,covered,0,MOGO_PIXELS);
    for (unsigned row=MOGO_WIDTH-1-area.x1;row<(unsigned)MOGO_WIDTH-area.x0;row++) {
        const uint8_t *src=bits+(MOGO_WIDTH-1-row)*(MOGO_HEIGHT/2);
        unsigned base=row*MOGO_HEIGHT,y=area.y0;
        if (!whole) epd_gray_cover_span(coverage,covered,base+y,end-y);
        /* Never cross a dirty-block boundary with a four-pixel store. */
        for (;y<end && (y&3u);y++)
            delta+=epd_gray_store(mixed,dirty,base+y,(src[y/2]>>((y&1)*4))&15);
        for (;y+4<=end;y+=4) {
            uint32_t v=src[y/2]|((uint32_t)src[y/2+1]<<8);
            v=(v|(v<<8))&0x00ff00ffu;
            v=(v|(v<<4))&0x0f0f0f0fu;
            delta+=epd_gray_store_word(mixed,dirty,base+y,v);
        }
        for (;y<end;y++)
            delta+=epd_gray_store(mixed,dirty,base+y,(src[y/2]>>((y&1)*4))&15);
    }
    return delta;
}
