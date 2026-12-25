/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：D 版书架拼贴：原比例圆角封面共用 15° 旋转，原生系统字形叠白色描边。
 * English: D-style bookshelf collage: aspect-preserved rounded covers share a 15-degree rotation,
 * with native system glyphs and a white sticker edge.
 */
#include "book_lock_collage.h"
#include "book_cover_auto.h"
#include "book/book_txt_codec.h"
#include "display/image_tone.h"
#include "mogo_memory.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LOCK_COVER_HEIGHT 334.f
#define LOCK_GAP          18.f
#define LOCK_RADIUS       14.f
#define LOCK_COS          0.9659258263f
#define LOCK_SIN          0.2588190451f

typedef struct {
    uint8_t *gray;
    unsigned w, h;
} collage_cover_t;

typedef struct {
    float x, y, w;
    unsigned index;
} collage_place_t;

static unsigned make_placements(const collage_cover_t *covers, unsigned used, collage_place_t out[30]) {
    if (!used) return 0;
    static const unsigned starts[6] = {10, 5, 0, 10, 5, 0};
    unsigned count = 0;
    for (unsigned row = 0; row < 6; ++row) {
        float width = LOCK_GAP * 4.f;
        for (unsigned col = 0; col < 5; ++col) {
            const collage_cover_t *cv = &covers[(starts[row] + col) % used];
            width += LOCK_COVER_HEIGHT * (float)cv->w / (float)cv->h;
        }
        float x = -width / 2.f + (row == 1 ? 35.f : row == 2 ? -18.f : row == 3 ? 36.f : 0.f);
        for (unsigned col = 0; col < 5; ++col) {
            unsigned i = (starts[row] + col) % used;
            float w = LOCK_COVER_HEIGHT * (float)covers[i].w / (float)covers[i].h;
            out[count++] = (collage_place_t){x, -794.f + row * (LOCK_COVER_HEIGHT + LOCK_GAP), w, i};
            x += w + LOCK_GAP;
        }
    }
    return count;
}

static bool inside_cover(float x, float y, float width) {
    if (x < 0.f || y < 0.f || x >= width || y >= LOCK_COVER_HEIGHT) return false;
    float radius = fminf(LOCK_RADIUS, width / 2.f);
    float cx = fmaxf(radius - x, x - (width - radius));
    float cy = fmaxf(radius - y, y - (LOCK_COVER_HEIGHT - radius));
    return cx <= 0.f || cy <= 0.f || cx * cx + cy * cy <= radius * radius;
}

static uint8_t sample_cover(const collage_cover_t *cv, float sx, float sy) {
    if (sx < 0.f) sx = 0.f;
    if (sy < 0.f) sy = 0.f;
    if (sx > (float)cv->w - 1.f) sx = (float)cv->w - 1.f;
    if (sy > (float)cv->h - 1.f) sy = (float)cv->h - 1.f;
    unsigned x = (unsigned)sx, y = (unsigned)sy;
    unsigned nx = x + 1 < cv->w ? x + 1 : x, ny = y + 1 < cv->h ? y + 1 : y;
    float fx = sx - (float)x, fy = sy - (float)y;
    float a = cv->gray[y * cv->w + x] * (1.f - fx) + cv->gray[y * cv->w + nx] * fx;
    float b = cv->gray[ny * cv->w + x] * (1.f - fx) + cv->gray[ny * cv->w + nx] * fx;
    return (uint8_t)(a * (1.f - fy) + b * fy + .5f);
}

static bool pale_cover(const collage_cover_t *cv) {
    unsigned sum = 0;
    for (unsigned i = 0; i < 32; ++i) {
        unsigned x = i * (cv->w - 1) / 31, y = i * (cv->h - 1) / 31;
        sum += cv->gray[x] + cv->gray[(cv->h - 1) * cv->w + x] +
               cv->gray[y * cv->w] + cv->gray[y * cv->w + cv->w - 1];
    }
    return sum >= 128u * 200u;
}

static bool cover_edge(float x, float y, float width) {
    const float inset = 1.3f;
    if (x < inset || y < inset || x >= width - inset || y >= LOCK_COVER_HEIGHT - inset) return true;
    float radius = fminf(LOCK_RADIUS, width / 2.f);
    float cx = fmaxf(radius - x, x - (width - radius));
    float cy = fmaxf(radius - y, y - (LOCK_COVER_HEIGHT - radius));
    return cx > 0.f && cy > 0.f && cx * cx + cy * cy >= (radius - inset) * (radius - inset);
}

static void cover_shadow_draw(mogo_canvas_t *c, collage_place_t p) {
    const float offset_x = 3.f, offset_y = 6.f, spread = 11.f;
    float x0 = 342.f + LOCK_COS * p.x - LOCK_SIN * p.y + offset_x;
    float y0 = 608.f + LOCK_SIN * p.x + LOCK_COS * p.y + offset_y;
    int left = (int)fminf((float)MOGO_WIDTH, fmaxf(0.f, floorf(x0 - LOCK_SIN * LOCK_COVER_HEIGHT - spread)));
    int right = (int)fminf((float)MOGO_WIDTH, fmaxf(0.f, ceilf(x0 + LOCK_COS * p.w + spread)));
    int top = (int)fminf((float)MOGO_HEIGHT, fmaxf(0.f, floorf(y0 - spread)));
    int bottom = (int)fminf((float)MOGO_HEIGHT, fmaxf(0.f, ceilf(y0 + LOCK_SIN * p.w + LOCK_COS * LOCK_COVER_HEIGHT + spread)));
    float radius = fminf(LOCK_RADIUS, p.w / 2.f);
    for (int y = top; y < bottom; ++y) {
        for (int x = left; x < right; ++x) {
            float dx = (float)x + .5f - x0, dy = (float)y + .5f - y0;
            float u = LOCK_COS * dx + LOCK_SIN * dy, v = -LOCK_SIN * dx + LOCK_COS * dy;
            float qx = fabsf(u - p.w / 2.f) - (p.w / 2.f - radius);
            float qy = fabsf(v - LOCK_COVER_HEIGHT / 2.f) - (LOCK_COVER_HEIGHT / 2.f - radius);
            float ax = fmaxf(qx, 0.f), ay = fmaxf(qy, 0.f);
            float distance = sqrtf(ax * ax + ay * ay) + fminf(fmaxf(qx, qy), 0.f) - radius;
            if (distance >= spread) continue;
            float fade = distance <= 0.f ? 1.f : (spread - distance) / spread;
            uint8_t tone = (uint8_t)(255.f - 46.f * fade * fade);
            uint8_t cur = mogo_gray(c, x, y);
            uint8_t out = ui_image_dither_gray(tone, x, y) >> 4;
            if (out < cur) mogo_pixel(c, x, y, out);
        }
    }
}

static void cover_draw(mogo_canvas_t *c, const collage_cover_t *cv, collage_place_t p) {
    bool outline = pale_cover(cv);
    float x0 = 342.f + LOCK_COS * p.x - LOCK_SIN * p.y;
    float y0 = 608.f + LOCK_SIN * p.x + LOCK_COS * p.y;
    int left = (int)fminf((float)MOGO_WIDTH, fmaxf(0.f, floorf(x0 - LOCK_SIN * LOCK_COVER_HEIGHT)));
    int right = (int)fminf((float)MOGO_WIDTH, fmaxf(0.f, ceilf(x0 + LOCK_COS * p.w)));
    int top = (int)fminf((float)MOGO_HEIGHT, fmaxf(0.f, floorf(y0)));
    int bottom = (int)fminf((float)MOGO_HEIGHT, fmaxf(0.f, ceilf(y0 + LOCK_SIN * p.w + LOCK_COS * LOCK_COVER_HEIGHT)));
    for (int y = top; y < bottom; ++y) {
        for (int x = left; x < right; ++x) {
            float dx = (float)x + .5f - x0, dy = (float)y + .5f - y0;
            float u = LOCK_COS * dx + LOCK_SIN * dy, v = -LOCK_SIN * dx + LOCK_COS * dy;
            if (!inside_cover(u, v, p.w)) continue;
            uint8_t tone = sample_cover(cv, u * (float)cv->w / p.w - .5f,
                                        v * (float)cv->h / LOCK_COVER_HEIGHT - .5f);
            tone = outline && cover_edge(u, v, p.w) ? 112 : ui_image_cover_tone(tone, 100);
            mogo_pixel(c, x, y, ui_image_dither_gray(tone, x, y) >> 4);
        }
    }
}

static int run_mask(uint8_t *mask, unsigned w, unsigned h, int x, int y, unsigned px, const char *s) {
    int adv = 0;
    for (size_t n = strlen(s); n;) {
        uint32_t cp = 0;
        size_t k = book_txt_utf8_one((const unsigned char *)s, n, &cp);
        if (!k || k > n) break;
        adv += book_cover_glyph(mask, w, h, x + adv, y, cp, px, 15, 0);
        s += k;
        n -= k;
    }
    return adv;
}

static bool sticker_draw(mogo_canvas_t *c, const char *text, unsigned px,
                         const char *unit, unsigned unit_px,
                         int x, int y, bool right_bottom) {
    const int edge = 10, pad = 16;
    int w = run_mask(NULL, 0, 0, 0, 0, px, text);
    int uw = unit ? run_mask(NULL, 0, 0, 0, 0, unit_px, unit) + 10 : 0;
    unsigned mw = (unsigned)(w + uw + pad * 2);
    unsigned mh = (unsigned)(px + pad * 2 + 24);
    if (!w || mw > MOGO_WIDTH || mh > 200u) return false;
    uint8_t *mask = mogo_calloc(1, (size_t)mw * mh);
    uint8_t *dil = mogo_calloc(1, (size_t)mw * mh);
    if (!mask || !dil) { mogo_free(mask); mogo_free(dil); return false; }

    run_mask(mask, mw, mh, pad, pad, px, text);
    if (unit) {
        int dy = (int)px > (int)unit_px ? (int)(px - unit_px) * 4 / 5 : 0;
        run_mask(mask, mw, mh, pad + w + 10, pad + dy, unit_px, unit);
    }

    int min_x = (int)mw, min_y = (int)mh, max_x = -1, max_y = -1;
    for (unsigned yy = 0; yy < mh; ++yy) {
        for (unsigned xx = 0; xx < mw; ++xx) {
            if (mask[yy * mw + xx] > 8) {
                if ((int)xx < min_x) min_x = (int)xx;
                if ((int)xx > max_x) max_x = (int)xx;
                if ((int)yy < min_y) min_y = (int)yy;
                if ((int)yy > max_y) max_y = (int)yy;
            }
        }
    }
    if (max_x < 0) { mogo_free(mask); mogo_free(dil); return false; }
    int origin_x = right_bottom ? x - max_x - 1 : x - min_x;
    int origin_y = right_bottom ? y - max_y - 1 : y - min_y;

    for (unsigned yy = 0; yy < mh; ++yy) {
        unsigned hits = 0;
        for (int xx = -edge; xx < (int)mw; ++xx) {
            if (xx + edge < (int)mw && mask[yy * mw + (unsigned)(xx + edge)] > 8) ++hits;
            if (xx - edge - 1 >= 0 && mask[yy * mw + (unsigned)(xx - edge - 1)] > 8) --hits;
            if (xx >= 0) dil[yy * mw + (unsigned)xx] = hits != 0;
        }
    }
    for (unsigned xx = 0; xx < mw; ++xx) {
        unsigned hits = 0;
        for (int yy = -edge; yy < (int)mh; ++yy) {
            if (yy + edge < (int)mh && dil[(unsigned)(yy + edge) * mw + xx]) ++hits;
            if (yy - edge - 1 >= 0 && dil[(unsigned)(yy - edge - 1) * mw + xx]) --hits;
            if (yy >= 0 && hits) mogo_pixel(c, origin_x + (int)xx, origin_y + yy, 15);
        }
    }
    for (unsigned yy = 0; yy < mh; ++yy) {
        for (unsigned xx = 0; xx < mw; ++xx) {
            uint8_t m = mask[yy * mw + xx];
            if (m > 8) {
                uint8_t d = ui_image_dither_gray((uint8_t)(255u - m),
                                                 origin_x + (int)xx, origin_y + (int)yy);
                mogo_pixel(c, origin_x + (int)xx, origin_y + (int)yy, d >> 4);
            }
        }
    }
    mogo_free(mask);
    mogo_free(dil);
    return true;
}

static void truncate_utf8(char *s) {
    size_t n = strlen(s);
    if (!n) return;
    --n;
    while (n && ((unsigned char)s[n] & 0xc0u) == 0x80u) --n;
    s[n] = 0;
}

bool book_lock_collage_render(mogo_canvas_t *c,
                              const collage_book_entry_t *books, unsigned count,
                              unsigned total_books,
                              const char *device_name, bool english,
                              collage_load_cover_fn loader, void *ctx) {
    if (!c) return false;
    mogo_fill(c, (mogo_rect_t){0, 0, MOGO_WIDTH, MOGO_HEIGHT}, 15);
    unsigned used = count > COLLAGE_MAX_BOOKS ? COLLAGE_MAX_BOOKS : count;
    collage_cover_t covers[COLLAGE_MAX_BOOKS];
    memset(covers, 0, sizeof covers);

    for (unsigned i = 0; i < used; ++i) {
        uint8_t *g = NULL;
        unsigned cw = 0, ch = 0;
        bool ok = loader && loader(&books[i], &g, &cw, &ch, ctx) && g && cw && ch;
        if (!ok) {
            mogo_free(g);
            cw = 176; ch = 240;
            g = mogo_alloc((size_t)cw * ch);
            if (!g || !book_auto_cover_render(books[i].path ? books[i].path : "",
                                              books[i].title ? books[i].title : "",
                                              books[i].author ? books[i].author : "",
                                              cw, ch, g)) {
                mogo_free(g);
                g = NULL;
            }
        }
        if (g) {
            covers[i].gray = g;
            covers[i].w = cw;
            covers[i].h = ch;
        }
    }
    /* Compact valid covers. */
    unsigned valid = 0;
    for (unsigned i = 0; i < used; ++i) {
        if (covers[i].gray) covers[valid++] = covers[i];
    }
    if (valid) {
        collage_place_t placements[30];
        unsigned n = make_placements(covers, valid, placements);
        for (unsigned p = 0; p < n; ++p) cover_shadow_draw(c, placements[p]);
        for (unsigned p = 0; p < n; ++p) cover_draw(c, &covers[placements[p].index], placements[p]);
    }
    for (unsigned i = 0; i < valid; ++i) mogo_free(covers[i].gray);

    char name[64], title[96], number[16];
    snprintf(name, sizeof name, "%s", (device_name && *device_name) ? device_name : "mogo");
    const unsigned title_px = 48, unit_px = 27;
    do {
        snprintf(title, sizeof title, english ? "%s's Shelf" : "%s 的书架", name);
        if (run_mask(NULL, 0, 0, 0, 0, title_px, title) <= 600) break;
        truncate_utf8(name);
    } while (name[0]);
    snprintf(number, sizeof number, "%u", total_books);
    const char *unit = english ? "books" : "本";
    unsigned num_px = 91;
    while (num_px > title_px &&
           run_mask(NULL, 0, 0, 0, 0, num_px, number) +
           run_mask(NULL, 0, 0, 0, 0, unit_px, unit) + 44 > 600) --num_px;
    sticker_draw(c, title, title_px, NULL, 0, 42, 70, false);
    sticker_draw(c, number, num_px, unit, unit_px, 642, 1170, true);
    return true;
}
