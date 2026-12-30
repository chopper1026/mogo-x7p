// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "canvas.h"
#include "../../boards/epd_e0470a03_57x/epd_gray_pixels.h"

/* Borrowed for one synchronous selection dismissal, in portrait coordinates. */
/* Unstaging returns true only if a saturated LUT deferred the polish. */
bool epd_reader_polish_stage(const mogo_rect_t *spans,size_t count);

/* Selection dismissal supplies explicit spans independently of the prepared
 * L8 erase mask. Probe with slot zero, then tag unchanged white pixels
 * after reserving a white-target transition. Keep the low nibble white. */
static inline EPD_GRAY_HOT unsigned reader_polish_apply(const mogo_rect_t *spans,size_t count,
        uint8_t *mixed,epd_gray_dirty_t *dirty,uint8_t slot) {
    unsigned tagged=0;
    for (size_t i=0;i<count;i++) {
        mogo_rect_t r=spans[i];
        if ((unsigned)r.x>=MOGO_WIDTH || (unsigned)r.y>=MOGO_HEIGHT ||
            r.w<=0 || r.h<=0 || r.w>MOGO_WIDTH-r.x || r.h>MOGO_HEIGHT-r.y) continue;
        for (int x=r.x;x<r.x+r.w;x++) {
            unsigned start=(MOGO_WIDTH-1-x)*MOGO_HEIGHT+r.y;
            for (unsigned p=start;p<start+(unsigned)r.h;p++) {
                if (mixed[p]!=0xffu) continue;
                if (!slot) return 1u;
                mixed[p]=slot;
                epd_gray_mark(dirty,p);
                ++tagged;
            }
        }
    }
    return tagged;
}

/* A menu can use every gray-to-white index. Reuse one only if another
 * white-target index gives exactly the same drive on every phase. */
static inline EPD_GRAY_HOT uint8_t reader_polish_reserve(uint8_t *mixed,
        const epd_gray_dirty_t *dirty,unsigned frames,
        void (*fill)(uint32_t *,uint32_t),uint32_t *lut) {
    unsigned candidates=0x3fffu;
    for (unsigned f=0;f<frames && candidates;f++) {
        fill(lut,f);
        for (unsigned g=0;g<14;g++)
            if (lut[16*g+15]!=lut[16*g+31]) candidates&=~(1u<<g);
    }
    if (!candidates || !frames) return 0;
    uint8_t slot=(uint8_t)(16u*__builtin_ctz(candidates)+31u);
    unsigned next=0,offset,length;
    while (epd_gray_next_span(dirty,&next,&offset,&length))
        for (unsigned i=offset;i<offset+length;i++)
            if (mixed[i]==slot) mixed[i]=(uint8_t)(slot-16u);
    return slot;
}
