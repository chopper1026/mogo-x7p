// SPDX-License-Identifier: GPL-3.0-only
#include <assert.h>
#include <stddef.h>
#include "app/reader_resample.h"

/* Original 64-bit formula is the pixel oracle for both filter modes. */
static inline uint8_t sample_l8(const uint8_t *gray, unsigned sw, unsigned sh,
                                unsigned x, unsigned y, unsigned dw, unsigned dh) {
    if (sw == dw && sh == dh) return gray[(size_t)y * sw + x];
    if (sw > dw * 2u || sh > dh * 2u) {
        unsigned sx0 = (unsigned)((uint64_t)x * sw / dw);
        unsigned sx1 = (unsigned)((uint64_t)(x + 1u) * sw / dw);
        unsigned sy0 = (unsigned)((uint64_t)y * sh / dh);
        unsigned sy1 = (unsigned)((uint64_t)(y + 1u) * sh / dh);
        if (sx1 <= sx0) sx1 = sx0 + 1u;
        if (sy1 <= sy0) sy1 = sy0 + 1u;
        uint32_t sum = 0;
        for (unsigned sy = sy0; sy < sy1; ++sy) {
            const uint8_t *row = gray + (size_t)sy * sw;
            for (unsigned sx = sx0; sx < sx1; ++sx) sum += row[sx];
        }
        uint32_t area = (uint32_t)(sx1 - sx0) * (uint32_t)(sy1 - sy0);
        return (uint8_t)((sum + (area >> 1)) / area);
    }
    int64_t px = ((int64_t)(2u * x + 1u) * (int64_t)sw * 128) / (int64_t)dw - 128;
    int64_t py = ((int64_t)(2u * y + 1u) * (int64_t)sh * 128) / (int64_t)dh - 128;
    int64_t max_px = (int64_t)(sw - 1u) * 256;
    int64_t max_py = (int64_t)(sh - 1u) * 256;
    if (px < 0) px = 0; else if (px > max_px) px = max_px;
    if (py < 0) py = 0; else if (py > max_py) py = max_py;
    unsigned x0 = (unsigned)(px >> 8), fx = (unsigned)(px & 255);
    unsigned y0 = (unsigned)(py >> 8), fy = (unsigned)(py & 255);
    unsigned x1 = (fx && x0 + 1u < sw) ? x0 + 1u : x0;
    unsigned y1 = (fy && y0 + 1u < sh) ? y0 + 1u : y0;
    const uint8_t *r0 = gray + (size_t)y0 * sw;
    const uint8_t *r1 = gray + (size_t)y1 * sw;
    uint32_t top = (uint32_t)r0[x0] * (256u - fx) + (uint32_t)r0[x1] * fx;
    uint32_t bot = (uint32_t)r1[x0] * (256u - fx) + (uint32_t)r1[x1] * fx;
    return (uint8_t)((top * (256u - fy) + bot * fy + 32768u) >> 16);
}

int main(void) {
    static uint8_t pixels[684*1216];
    for (unsigned i=0;i<sizeof pixels;i++) pixels[i]=(uint8_t)((i*131u)^(i>>4));
    static const unsigned cases[][4]={
        {1,1,11,23},{1,27,43,1},{684,1216,1,1},{684,1216,684,1216},
        {684,1216,683,1215},{343,609,684,1216},{684,1216,342,608},
        {684,1216,341,608},{19,47,29,12},{31,4,8,47},{256,1,513,1}
    };
    for (size_t i=0;i<sizeof cases/sizeof *cases;i++) {
        const unsigned *s=cases[i];
        int area=s[0]>2*s[2] || s[1]>2*s[3];
        for (unsigned y=0;y<s[3];y++) for (unsigned x=0;x<s[2];x++) {
            reader_axis_t sx=reader_axis(x,s[0],s[2],area);
            reader_axis_t sy=reader_axis(y,s[1],s[3],area);
            assert(reader_sample(pixels,s[0],sx,sy,area)==sample_l8(pixels,s[0],s[1],x,y,s[2],s[3]));
        }
    }
    return 0;
}
