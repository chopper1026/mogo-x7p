// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>

/* Both the portrait decoder and the layout box are bounded by the panel.
 * At 1216 pixels per axis the largest numerator is 378,380,288 or less.
 * Preserve center alignment and rounding without software 64-bit divides. */
typedef struct {
    unsigned start, end, fraction;
} reader_axis_t;

static inline reader_axis_t reader_axis(unsigned i, unsigned src, unsigned dst, int area) {
    if (area) {
        unsigned start = i * src / dst;
        unsigned end = (i + 1u) * src / dst;
        return (reader_axis_t){start, end > start ? end : start + 1u, 0};
    }
    unsigned center = (2u * i + 1u) * src * 128u / dst;
    unsigned pos = center > 128u ? center - 128u : 0;
    if (pos > (src - 1u) * 256u) pos = (src - 1u) * 256u;
    unsigned start = pos >> 8, frac = pos & 255u;
    return (reader_axis_t){start, start + (frac != 0), frac};
}

static inline uint8_t reader_sample(const uint8_t *gray, unsigned sw, reader_axis_t x,
                                    reader_axis_t y, int area) {
    if (area) {
        unsigned sum = 0;
        for (unsigned sy = y.start; sy < y.end; ++sy) {
            const uint8_t *row = gray + sy * sw;
            for (unsigned sx = x.start; sx < x.end; ++sx) sum += row[sx];
        }
        unsigned count = (x.end - x.start) * (y.end - y.start);
        return (uint8_t)((sum + (count >> 1)) / count);
    }
    const uint8_t *r0 = gray + y.start * sw;
    const uint8_t *r1 = gray + y.end * sw;
    unsigned top = r0[x.start] * (256u - x.fraction) + r0[x.end] * x.fraction;
    unsigned bot = r1[x.start] * (256u - x.fraction) + r1[x.end] * x.fraction;
    return (uint8_t)((top * (256u - y.fraction) + bot * y.fraction + 32768u) >> 16);
}
