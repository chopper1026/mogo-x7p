/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：10 款阅读票根矢量样式渲染（邮票 A/B/C、火漆信封短款、横腰封 A/B/C、竖腰封 A/B/C），
 * 适配 X7pro 684×1216 4bpp 画布（mogo_canvas_t）。
 * English: Ten vector reading-ticket styles adapted to X7pro's 684x1216 4bpp mogo_canvas_t.
 */
#include "book_ticket.h"
#include "chart_paint.h"
#include "ui_text.h"
#include "display/image_tone.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UI_LOCK_WIDTH  MOGO_WIDTH
#define UI_LOCK_HEIGHT MOGO_HEIGHT
#define BOOK_COVER_W   176u
#define BOOK_COVER_H   240u
#define UI_GRAY_BLACK  0x00u
#define UI_GRAY_WHITE  0xFFu
#define DM_MAX_DIM     32

static bool s_tkt_english;

static const char *tkt_tr(const char *s) {
    if (!s_tkt_english || !s) return s;
    static const struct { const char *zh, *en; } map[] = {
        {"%llu 分钟", "%llu min"},
        {"%llu 分钟 · %u 页", "%llu min · %u p"},
        {"%llu时%llu分", "%lluh%llum"},
        {"%llu时%llu分 · %u页", "%lluh%llum · %up"},
        {"今日 %llu分 · %u页", "Today %llum · %up"},
        {"今日 —", "Today —"},
        {"今日阅读 %llu 分钟 · 翻页 %u 次", "Today %llu min · %u turns"},
        {"今日阅读 — · 日期未同步", "Today — · Clock unsynced"},
        {"已读", "READ"},
        {"总翻页 %u 次", "%u total turns"},
        {"日期未同步", "No date"},
        {"章节", "CH"},
        {"章节 —", "CH —"},
        {"第 %u 章", "Ch. %u"},
        {"累计", "TOTAL"},
        {"累计 %llu时%llu分", "Total %lluh%llum"},
        {"累计阅读 %llu 小时 %llu 分 · %u 页", "Total %lluh %llum · %u p"},
        {"翻页 %u 次", "%u turns"},
        {"著", "by"},
        {"进度", "PROG"},
    };
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); ++i)
        if (!strcmp(s, map[i].zh)) return map[i].en;
    return s;
}
#define ui_tr(s) tkt_tr(s)

static inline void epd_draw_pixel(int x, int y, uint8_t gray, mogo_canvas_t *c) {
    mogo_pixel(c, x, y, (uint8_t)((gray + 8u) / 17u));
}

static inline uint8_t ui_read_pixel(const mogo_canvas_t *c, int x, int y) {
    return mogo_gray(c, x, y);
}

static void epd_fill_circle(int cx, int cy, int r, uint8_t gray, mogo_canvas_t *c) {
    if (r <= 0) return;
    uint8_t g = (uint8_t)((gray + 8u) / 17u);
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int dx = (int)sqrtf((float)(r2 - dy * dy));
        mogo_fill(c, (mogo_rect_t){cx - dx, cy + dy, 2 * dx + 1, 1}, g);
    }
}

static void epd_draw_circle(int cx, int cy, int r, uint8_t gray, mogo_canvas_t *c) {
    if (r <= 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        epd_draw_pixel(cx + x, cy + y, gray, c);
        epd_draw_pixel(cx + y, cy + x, gray, c);
        epd_draw_pixel(cx - y, cy + x, gray, c);
        epd_draw_pixel(cx - x, cy + y, gray, c);
        epd_draw_pixel(cx - x, cy - y, gray, c);
        epd_draw_pixel(cx - y, cy - x, gray, c);
        epd_draw_pixel(cx + y, cy - x, gray, c);
        epd_draw_pixel(cx + x, cy - y, gray, c);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x + 1); }
    }
}

typedef struct { int32_t start, step, last; } image_gray_axis_t;
typedef struct { const uint8_t *top, *bottom; unsigned frac; } image_gray_row_t;

static inline image_gray_axis_t image_gray_axis(unsigned source, unsigned target) {
    const int32_t step = (int32_t)((source << 16) / target);
    return (image_gray_axis_t){(step - 65536) / 2, step, (int32_t)((source - 1) << 16)};
}
static inline unsigned image_gray_coord(image_gray_axis_t axis, unsigned at) {
    const int32_t q = axis.start + (int32_t)at * axis.step;
    return q < 0 ? 0u : (unsigned)(q > axis.last ? axis.last : q);
}
static inline image_gray_row_t image_gray_row(const uint8_t *pixels, unsigned stride,
                                              image_gray_axis_t ys, unsigned y) {
    const unsigned q = image_gray_coord(ys, y);
    const uint8_t *top = pixels + (size_t)(q >> 16) * stride;
    return (image_gray_row_t){top, q < (unsigned)ys.last ? top + stride : top, (q >> 8) & 255u};
}
static inline uint8_t image_gray_sample(image_gray_row_t row, image_gray_axis_t xs, unsigned x) {
    const unsigned q = image_gray_coord(xs, x), a = q >> 16;
    const unsigned fx = (q >> 8) & 255u;
    if (!fx && !row.frac) return row.top[a];
    const unsigned b = q < (unsigned)xs.last ? a + 1 : a;
    const unsigned u = row.top[a] * (256u - fx) + row.top[b] * fx;
    const unsigned v = row.bottom[a] * (256u - fx) + row.bottom[b] * fx;
    return (uint8_t)((u * (256u - row.frac) + v * row.frac + 32768u) >> 16);
}

static int ui_text_title_width_px(int px, const char *s, const char *ctx) {
    (void)ctx;
    return (!s || !*s || px < 1) ? 0 : ui_fixed_run(NULL, 0, 0, px, s, 0, 15, false);
}
static int ui_text_title_measure_sized(int px, const char *s, const char *ctx, int sup, int *out_px) {
    (void)ctx; (void)sup;
    if (out_px) *out_px = px;
    return ui_text_title_width_px(px, s, ctx);
}
static int ui_text_title_fit_sized(char *buf, int px, int max_w, const char *ctx, int sup) {
    (void)ctx; (void)sup;
    if (!buf || !*buf || max_w <= 0) return px;
    if (ui_text_title_width_px(px, buf, ctx) <= max_w) return px;
    size_t len = strlen(buf);
    while (len > 0) {
        char probe[288];
        snprintf(probe, sizeof(probe), "%.*s…", (int)len, buf);
        if (ui_text_title_width_px(px, probe, ctx) <= max_w) {
            snprintf(buf, 288, "%s", probe);
            return px;
        }
        --len;
        while (len && ((unsigned char)buf[len] & 0xc0u) == 0x80u) --len;
    }
    return px;
}
static void ui_text_title_ink_vc(mogo_canvas_t *c, int x, int cy, int px,
                                 const char *s, const char *ctx, enum chart_align align,
                                 int ink4, int paper4) {
    (void)ctx;
    if (!c || !s || !*s || px < 1) return;
    ui_line_px(c, x, cy, MOGO_WIDTH, px + 24, px, s, align, ink4, paper4, UI_FIT);
}
static void ui_text_title_bold_vc(mogo_canvas_t *c, int x, int cy, int px,
                                  const char *s, const char *ctx, enum chart_align align) {
    (void)ctx;
    if (!c || !s || !*s || px < 1) return;
    ui_line_px(c, x, cy, MOGO_WIDTH, px + 24, px, s, align, 0, 15, UI_FIT | UI_BOLD);
}

const char *book_ticket_style_name(uint8_t style, bool english) {
    static const char *const zh[TICKET_STYLE_COUNT] = {
        "典藏邮票", "小型张", "手撕联票", "火漆信封",
        "经典横腰", "双色横腰", "极简横腰",
        "题签竖腰", "中轴竖腰", "撞色竖腰"
    };
    static const char *const en[TICKET_STYLE_COUNT] = {
        "Classic stamp", "Souvenir sheet", "Stub stamp", "Wax envelope",
        "Classic obi", "Split obi", "Slim obi",
        "Spine obi", "Center obi", "Contrast obi"
    };
    if (style >= TICKET_STYLE_COUNT) style = 0;
    return english ? en[style] : zh[style];
}

bool book_ticket_style_uses_inset(uint8_t style) {
    switch (style) {
        case TICKET_STYLE_OBI_H_CLASSIC:
        case TICKET_STYLE_OBI_H_SLIM:
        case TICKET_STYLE_OBI_V_CLASSIC:
        case TICKET_STYLE_OBI_V_SPLIT:
            return false;
        default:
            return true;
    }
}

void book_ticket_cover_bg_draw(mogo_canvas_t *c, const uint8_t *gray, unsigned w, unsigned h) {
    if (!c) return;
    if (!gray || !w || !h) {
        mogo_fill(c, (mogo_rect_t){0, 0, MOGO_WIDTH, MOGO_HEIGHT}, 11);
        return;
    }
    int crop_x = 0, crop_y = 0, crop_w = (int)w, crop_h = (int)h;
    if ((int64_t)w * MOGO_HEIGHT > (int64_t)h * MOGO_WIDTH) {
        crop_w = (int)((int64_t)h * MOGO_WIDTH / MOGO_HEIGHT);
        if (crop_w < 1) crop_w = 1;
        crop_x = ((int)w - crop_w) / 2;
    } else {
        crop_h = (int)((int64_t)w * MOGO_HEIGHT / MOGO_WIDTH);
        if (crop_h < 1) crop_h = 1;
        crop_y = ((int)h - crop_h) / 2;
    }
    const uint8_t *win = gray + (size_t)crop_y * w + (size_t)crop_x;
    const image_gray_axis_t xs = image_gray_axis((unsigned)crop_w, MOGO_WIDTH);
    const image_gray_axis_t ys = image_gray_axis((unsigned)crop_h, MOGO_HEIGHT);
    for (int y = 0; y < MOGO_HEIGHT; ++y) {
        const image_gray_row_t row = image_gray_row(win, w, ys, (unsigned)y);
        for (int x = 0; x < MOGO_WIDTH; ++x) {
            uint8_t tone = ui_image_cover_tone(image_gray_sample(row, xs, (unsigned)x), 100);
            mogo_pixel(c, x, y, ui_image_dither_gray(tone, x, y) >> 4);
        }
    }
}

/* ---- ECC200 DataMatrix ---- */
#define DM_MAX_CW 98
#define DM_PAD 129
#define GF_POLY 0x12D

typedef struct {
    uint8_t data;
    uint8_t ecc;
    uint8_t mw;
    uint8_t mh;
    uint8_t regions;
} dm_sym_t;

static const dm_sym_t k_sym[] = {
    { 3, 5, 8, 8, 1 },
    { 5, 7, 10, 10, 1 },
    { 8, 10, 12, 12, 1 },
    { 12, 12, 14, 14, 1 },
    { 18, 14, 16, 16, 1 },
    { 22, 18, 18, 18, 1 },
    { 30, 20, 20, 20, 1 },
    { 36, 24, 22, 22, 1 },
    { 44, 28, 24, 24, 1 },
    { 62, 36, 14, 14, 4 },
};

static uint8_t s_alog[255];
static uint8_t s_log[256];
static int s_gf_ok;

static void gf_init(void) {
    if (s_gf_ok) return;
    int p = 1;
    for (int i = 0; i < 255; i++) {
        s_alog[i] = (uint8_t)p;
        s_log[p] = (uint8_t)i;
        p <<= 1;
        if (p >= 256) p ^= GF_POLY;
    }
    s_gf_ok = 1;
}

static uint8_t gf_mul(uint8_t a, uint8_t b) {
    if (a == 0 || b == 0) return 0;
    return s_alog[(s_log[a] + s_log[b]) % 255];
}

static int h_regions(int regions) {
    return regions >= 4 ? 2 : 1;
}

static int v_regions(int regions) {
    return regions >= 4 ? 2 : 1;
}

static int ascii_encode(const char* text, uint8_t* out, int max) {
    int n = 0;
    int i = 0;
    while (text[i] != '\0' && n < max) {
        unsigned char a = (unsigned char)text[i];
        unsigned char b = (unsigned char)text[i + 1];
        if (a >= '0' && a <= '9' && b >= '0' && b <= '9') {
            out[n++] = (uint8_t)(130 + (a - '0') * 10 + (b - '0'));
            i += 2;
        } else {
            out[n++] = (uint8_t)(a + 1);
            i++;
        }
    }
    return text[i] == '\0' ? n : -1;
}

static void rs_gen(int nc, uint8_t* g) {
    memset(g, 0, (size_t)(nc + 1));
    g[0] = 1;
    for (int i = 0; i < nc; i++) {
        uint8_t r = s_alog[i + 1];
        uint8_t ng[64];
        ng[0] = gf_mul(g[0], r);
        for (int j = 1; j <= i; j++) {
            ng[j] = g[j - 1] ^ gf_mul(g[j], r);
        }
        ng[i + 1] = 1;
        memcpy(g, ng, (size_t)(i + 2));
    }
}

static void rs_block(const uint8_t* data, int nd, uint8_t* ecc, int nc) {
    uint8_t poly[64];
    rs_gen(nc, poly);
    memset(ecc, 0, (size_t)nc);
    for (int i = 0; i < nd; i++) {
        uint8_t m = ecc[nc - 1] ^ data[i];
        for (int k = nc - 1; k > 0; k--) {
            ecc[k] = (m != 0 && poly[k] != 0)
                ? (uint8_t)(ecc[k - 1] ^ gf_mul(m, poly[k]))
                : ecc[k - 1];
        }
        ecc[0] = (m != 0 && poly[0] != 0) ? gf_mul(m, poly[0]) : 0;
    }
    for (int i = 0; i < nc / 2; i++) {
        uint8_t t = ecc[i];
        ecc[i] = ecc[nc - 1 - i];
        ecc[nc - 1 - i] = t;
    }
}

static uint8_t pad253(int pos) {
    int t = DM_PAD + (149 * pos) % 253 + 1;
    return (uint8_t)(t <= 254 ? t : t - 254);
}

static void place_module(
    uint8_t* bits, int nr, int nc, int row, int col, uint8_t cw, int bit
) {
    if (row < 0) {
        row += nr;
        col += 4 - ((nr + 4) % 8);
    }
    if (col < 0) {
        col += nc;
        row += 4 - ((nc + 4) % 8);
    }
    if (row < 0 || col < 0 || row >= nr || col >= nc) return;
    bits[(size_t)row * (size_t)nc + (size_t)col] =
        (cw & (uint8_t)(1 << (8 - bit))) ? 1 : 0;
}

static void utah(
    uint8_t* bits, int nr, int nc, int row, int col, uint8_t cw
) {
    place_module(bits, nr, nc, row - 2, col - 2, cw, 1);
    place_module(bits, nr, nc, row - 2, col - 1, cw, 2);
    place_module(bits, nr, nc, row - 1, col - 2, cw, 3);
    place_module(bits, nr, nc, row - 1, col - 1, cw, 4);
    place_module(bits, nr, nc, row - 1, col, cw, 5);
    place_module(bits, nr, nc, row, col - 2, cw, 6);
    place_module(bits, nr, nc, row, col - 1, cw, 7);
    place_module(bits, nr, nc, row, col, cw, 8);
}

static int unset(const uint8_t* bits, int nr, int nc, int col, int row) {
    if (row < 0 || col < 0 || row >= nr || col >= nc) return 0;
    return bits[(size_t)row * (size_t)nc + (size_t)col] == 0xFF;
}

static void __attribute__((noinline))
place(uint8_t* bits, int nr, int nc, const uint8_t* cw, int n_cw) {
    memset(bits, 0xFF, (size_t)nr * (size_t)nc);
    int pos = 0;
    int row = 4;
    int col = 0;
    do {
        if (row == nr && col == 0 && pos < n_cw) {
            place_module(bits, nr, nc, nr - 1, 0, cw[pos], 1);
            place_module(bits, nr, nc, nr - 1, 1, cw[pos], 2);
            place_module(bits, nr, nc, nr - 1, 2, cw[pos], 3);
            place_module(bits, nr, nc, 0, nc - 2, cw[pos], 4);
            place_module(bits, nr, nc, 0, nc - 1, cw[pos], 5);
            place_module(bits, nr, nc, 1, nc - 1, cw[pos], 6);
            place_module(bits, nr, nc, 2, nc - 1, cw[pos], 7);
            place_module(bits, nr, nc, 3, nc - 1, cw[pos], 8);
            pos++;
        }
        if (row == nr - 2 && col == 0 && (nc % 4) != 0 && pos < n_cw) {
            place_module(bits, nr, nc, nr - 3, 0, cw[pos], 1);
            place_module(bits, nr, nc, nr - 2, 0, cw[pos], 2);
            place_module(bits, nr, nc, nr - 1, 0, cw[pos], 3);
            place_module(bits, nr, nc, 0, nc - 4, cw[pos], 4);
            place_module(bits, nr, nc, 0, nc - 3, cw[pos], 5);
            place_module(bits, nr, nc, 0, nc - 2, cw[pos], 6);
            place_module(bits, nr, nc, 0, nc - 1, cw[pos], 7);
            place_module(bits, nr, nc, 1, nc - 1, cw[pos], 8);
            pos++;
        }
        if (row == nr - 2 && col == 0 && (nc % 8) == 4 && pos < n_cw) {
            place_module(bits, nr, nc, nr - 3, 0, cw[pos], 1);
            place_module(bits, nr, nc, nr - 2, 0, cw[pos], 2);
            place_module(bits, nr, nc, nr - 1, 0, cw[pos], 3);
            place_module(bits, nr, nc, 0, nc - 2, cw[pos], 4);
            place_module(bits, nr, nc, 0, nc - 1, cw[pos], 5);
            place_module(bits, nr, nc, 1, nc - 1, cw[pos], 6);
            place_module(bits, nr, nc, 2, nc - 1, cw[pos], 7);
            place_module(bits, nr, nc, 3, nc - 1, cw[pos], 8);
            pos++;
        }
        if (row == nr + 4 && col == 2 && (nc % 8) == 0 && pos < n_cw) {
            place_module(bits, nr, nc, nr - 1, 0, cw[pos], 1);
            place_module(bits, nr, nc, nr - 1, nc - 1, cw[pos], 2);
            place_module(bits, nr, nc, 0, nc - 3, cw[pos], 3);
            place_module(bits, nr, nc, 0, nc - 2, cw[pos], 4);
            place_module(bits, nr, nc, 0, nc - 1, cw[pos], 5);
            place_module(bits, nr, nc, 1, nc - 3, cw[pos], 6);
            place_module(bits, nr, nc, 1, nc - 2, cw[pos], 7);
            place_module(bits, nr, nc, 1, nc - 1, cw[pos], 8);
            pos++;
        }
        do {
            if (row < nr && col >= 0 && unset(bits, nr, nc, col, row) && pos < n_cw) {
                utah(bits, nr, nc, row, col, cw[pos++]);
            }
            row -= 2;
            col += 2;
        } while (row >= 0 && col < nc);
        row++;
        col += 3;
        do {
            if (row >= 0 && col < nc && unset(bits, nr, nc, col, row) && pos < n_cw) {
                utah(bits, nr, nc, row, col, cw[pos++]);
            }
            row += 2;
            col -= 2;
        } while (row < nr && col >= 0);
        row += 3;
        col++;
    } while (row < nr || col < nc);

    if (unset(bits, nr, nc, nc - 1, nr - 1)) {
        bits[(nr - 1) * nc + (nc - 1)] = 1;
        bits[(nr - 2) * nc + (nc - 2)] = 1;
    }
}

static int dm_encode(const char* text, uint8_t* modules, int* dim) {
    if (text == NULL || text[0] == '\0' || modules == NULL || dim == NULL) {
        return -1;
    }
    gf_init();

    uint8_t raw[64];
    int n = ascii_encode(text, raw, (int)sizeof(raw));
    if (n < 1) return -1;

    const dm_sym_t* sy = NULL;
    for (size_t i = 0; i < sizeof(k_sym) / sizeof(k_sym[0]); i++) {
        if (n <= k_sym[i].data) {
            sy = &k_sym[i];
            break;
        }
    }
    if (sy == NULL) return -1;

    uint8_t data[62];
    memcpy(data, raw, (size_t)n);
    if (n < sy->data) data[n++] = DM_PAD;
    while (n < sy->data) {
        data[n] = pad253(n + 1);
        n++;
    }

    uint8_t ecc[36];
    rs_block(data, sy->data, ecc, sy->ecc);

    uint8_t cw[DM_MAX_CW];
    memcpy(cw, data, sy->data);
    memcpy(cw + sy->data, ecc, sy->ecc);
    int n_cw = sy->data + sy->ecc;

    int hr = h_regions(sy->regions);
    int vr = v_regions(sy->regions);
    int map_w = hr * sy->mw;
    int map_h = vr * sy->mh;
    uint8_t map[28 * 28];
    place(map, map_h, map_w, cw, n_cw);

    int sw = map_w + hr * 2;
    int sh = map_h + vr * 2;
    if (sw > DM_MAX_DIM || sh > DM_MAX_DIM || sw != sh) return -1;
    memset(modules, 0, (size_t)DM_MAX_DIM * DM_MAX_DIM);

    int my = 0;
    for (int y = 0; y < map_h; y++) {
        if (y % sy->mh == 0) {
            for (int x = 0; x < sw; x++) {
                modules[my * sw + x] = (uint8_t)((x % 2) == 0);
            }
            my++;
        }
        int mx = 0;
        for (int x = 0; x < map_w; x++) {
            if (x % sy->mw == 0) {
                modules[my * sw + mx] = 1;
                mx++;
            }
            modules[my * sw + mx] = map[y * map_w + x] == 1 ? 1 : 0;
            mx++;
            if (x % sy->mw == sy->mw - 1) {
                modules[my * sw + mx] = (uint8_t)((y % 2) == 0);
                mx++;
            }
        }
        my++;
        if (y % sy->mh == sy->mh - 1) {
            for (int x = 0; x < sw; x++) modules[my * sw + x] = 1;
            my++;
        }
    }

    *dim = sw;
    return 0;
}

/* ---- Code 128 ---- */
// Code 128 Auto 自动切换码集。/ Code 128 Auto.
static const uint16_t k_c128[] = {
    0x6CC, 0x66C, 0x666, 0x498, 0x48C, 0x44C, 0x4C8, 0x4C4, 0x464, 0x648,
    0x644, 0x624, 0x59C, 0x4DC, 0x4CE, 0x5CC, 0x4EC, 0x4E6, 0x672, 0x65C,
    0x64E, 0x6E4, 0x674, 0x76E, 0x74C, 0x72C, 0x726, 0x764, 0x734, 0x732,
    0x6D8, 0x6C6, 0x636, 0x518, 0x458, 0x446, 0x588, 0x468, 0x462, 0x688,
    0x628, 0x622, 0x5B8, 0x58E, 0x46E, 0x5D8, 0x5C6, 0x476, 0x776, 0x68E,
    0x62E, 0x6E8, 0x6E2, 0x6EE, 0x758, 0x746, 0x716, 0x768, 0x762, 0x71A,
    0x77A, 0x642, 0x78A, 0x530, 0x50C, 0x4B0, 0x486, 0x42C, 0x426, 0x590,
    0x584, 0x4D0, 0x4C2, 0x434, 0x432, 0x612, 0x650, 0x7BA, 0x614, 0x47A,
    0x53C, 0x4BC, 0x49E, 0x5E4, 0x4F4, 0x4F2, 0x7A4, 0x794, 0x792, 0x6DE,
    0x6F6, 0x7B6, 0x578, 0x51E, 0x45E, 0x5E8, 0x5E2, 0x7A8, 0x7A2, 0x5DE,
    0x5EE, 0x75E, 0x7AE, 0x684, 0x690, 0x69C,
};
#define C128_CODE_C 99
#define C128_CODE_B 100
#define C128_CODE_A 101
#define C128_START_A 103
#define C128_START_B 104
#define C128_START_C 105
#define C128_STOP 0x18EB
#define C128_STOP_BITS 13
#define C128_QUIET 10
#define C128_MAX 64
#define C128_MIN_MOD 2
#define C128_ROW_GAP 12
#define C128_SET_A 0
#define C128_SET_B 1
#define C128_SET_C 2

static int c128_modules(int n) {
    return 11 * (n + 3) + 2 + 2 * C128_QUIET;
}

static int c128_max_chars(int width, int min_mod) {
    int lo = 1;
    int hi = C128_MAX;
    int best = 0;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (c128_modules(mid) * min_mod <= width) {
            best = mid;
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return best;
}

static bool c128_plan(const char* text, int width, int* out_n, int* out_max_n) {
    if (text == NULL || text[0] == '\0') return false;
    int n = (int)strlen(text);
    if (n > C128_MAX) n = C128_MAX;
    int max_n = c128_max_chars(width, C128_MIN_MOD);
    if (max_n < 1) max_n = 1;
    *out_n = n;
    *out_max_n = max_n;
    return true;
}

static void c128_bars(
    mogo_canvas_t* framebuffer, int x, int y, int h, int mod, uint16_t pat, int bits
) {
    int run = 0;
    int run_on = 0;
    int px = x;
    for (int i = bits - 1; i >= 0; i--) {
        const int on = (pat >> i) & 1;
        if (run > 0 && on != run_on) {
            if (run_on) {
                ui_fill_rect_fast(
                    (mogo_rect_t){ .x = px, .y = y, .w = run * mod, .h = h },
                    UI_GRAY_BLACK, framebuffer
                );
            }
            px += run * mod;
            run = 0;
        }
        run_on = on;
        run++;
    }
    if (run > 0 && run_on) {
        ui_fill_rect_fast(
            (mogo_rect_t){ .x = px, .y = y, .w = run * mod, .h = h },
            UI_GRAY_BLACK, framebuffer
        );
    }
}

static int c128_digits(const char* text, int i, int n) {
    int k = 0;
    while (i + k < n && text[i + k] >= '0' && text[i + k] <= '9') k++;
    return k;
}

static int c128_val_a(int c) {
    if (c < 32) return c + 64;
    if (c < 96) return c - 32;
    return '?' - 32;
}

static int c128_val_b(int c) {
    if (c >= 32 && c <= 127) return c - 32;
    return '?' - 32;
}

static int c128_encode(const char* text, int n, uint8_t* out, int max) {
    if (n < 1 || max < 2) return 0;
    const int d0 = c128_digits(text, 0, n);
    int set;
    int k = 0;
    if (d0 >= 4 || (d0 == n && n >= 2 && (n % 2) == 0)) {
        out[k++] = C128_START_C;
        set = C128_SET_C;
    } else if ((unsigned char)text[0] < 32) {
        out[k++] = C128_START_A;
        set = C128_SET_A;
    } else {
        out[k++] = C128_START_B;
        set = C128_SET_B;
    }

    int i = 0;
    while (i < n && k < max) {
        if (set == C128_SET_C) {
            if (i + 1 < n && text[i] >= '0' && text[i] <= '9'
                && text[i + 1] >= '0' && text[i + 1] <= '9') {
                out[k++] = (uint8_t)((text[i] - '0') * 10 + (text[i + 1] - '0'));
                i += 2;
            } else if ((unsigned char)text[i] < 32) {
                out[k++] = C128_CODE_A;
                set = C128_SET_A;
            } else {
                out[k++] = C128_CODE_B;
                set = C128_SET_B;
            }
            continue;
        }

        int d = c128_digits(text, i, n);
        if (d >= 4) {
            if (d % 2) {
                int c = (unsigned char)text[i];
                out[k++] = (uint8_t)(set == C128_SET_A ? c128_val_a(c) : c128_val_b(c));
                i++;
            }
            if (k < max) out[k++] = C128_CODE_C;
            set = C128_SET_C;
            continue;
        }

        int c = (unsigned char)text[i];
        if (set == C128_SET_B && c < 32) {
            out[k++] = C128_CODE_A;
            set = C128_SET_A;
            continue;
        }
        if (set == C128_SET_A && c >= 96) {
            out[k++] = C128_CODE_B;
            set = C128_SET_B;
            continue;
        }
        out[k++] = (uint8_t)(set == C128_SET_A ? c128_val_a(c) : c128_val_b(c));
        i++;
    }
    return k;
}

static void c128_draw_one(
    mogo_canvas_t* framebuffer, mogo_rect_t rect, const char* text, int n
) {
    uint8_t codes[C128_MAX];
    int used = c128_encode(text, n, codes, C128_MAX);
    if (used < 1) return;

    int sum = codes[0];
    for (int i = 1; i < used; i++) sum += (int)codes[i] * i;
    const int check = sum % 103;
    const int modules = c128_modules(used - 1);
    int mod = rect.w / modules;
    if (mod < C128_MIN_MOD) mod = C128_MIN_MOD;
    const int bar_w = modules * mod;
    int x = rect.x + (rect.w - bar_w) / 2 + C128_QUIET * mod;
    const int y = rect.y;
    const int h = rect.h;
    if (h <= 0) return;

    for (int i = 0; i < used; i++) {
        c128_bars(framebuffer, x, y, h, mod, k_c128[codes[i]], 11);
        x += 11 * mod;
    }
    c128_bars(framebuffer, x, y, h, mod, k_c128[check], 11);
    x += 11 * mod;
    c128_bars(framebuffer, x, y, h, mod, C128_STOP, C128_STOP_BITS);
}

static void ui_draw_code128(mogo_canvas_t* framebuffer, mogo_rect_t rect, const char* text) {
    if (framebuffer == NULL || text == NULL || text[0] == '\0') return;
    if (rect.w <= 0 || rect.h <= 0) return;

    int n = 0;
    int max_n = 0;
    if (!c128_plan(text, rect.w, &n, &max_n)) return;

    int rows = (n + max_n - 1) / max_n;
    int chunk = (n + rows - 1) / rows;
    int row_h = rect.h / rows;
    int inner = row_h - C128_ROW_GAP;
    if (inner < row_h / 2) inner = row_h;
    int y = rect.y;
    int off = 0;
    for (int r = 0; r < rows && off < n; r++) {
        int take = n - off;
        if (take > chunk) take = chunk;
        c128_draw_one(
            framebuffer,
            (mogo_rect_t){
                .x = rect.x, .y = y, .w = rect.w, .h = inner
            },
            text + off, take
        );
        off += take;
        y += row_h;
    }
}


/* ---- DataMatrix Draw ---- */
#define DM_QUIET 2
#define DM_MIN_MOD 2
// 297 PPI 上 1 px ≈ 3.4 mil。4.7 mil 枪要 ≥2 px；1 px 低于解析能力。
// At 297 PPI, 1 px ≈ 3.4 mil. A 4.7 mil scanner needs ≥2 px; 1 px is below resolve.
#define DM_MOD 4

static int dm_fit(mogo_rect_t rect, int dim, int* mod, mogo_rect_t* used) {
    if (dim < 1 || rect.w <= 0 || rect.h <= 0) return -1;
    const int cells = dim + 2 * DM_QUIET;
    const int side = rect.w < rect.h ? rect.w : rect.h;
    int m = DM_MOD;
    if (m * cells > side) m = side / cells;
    if (m < DM_MIN_MOD) m = DM_MIN_MOD;
    const int s = cells * m;
    *mod = m;
    used->x = rect.x + (rect.w - s) / 2;
    used->y = rect.y;
    used->w = s;
    used->h = s;
    return 0;
}

static void ui_draw_datamatrix(mogo_canvas_t* framebuffer, mogo_rect_t rect, const char* text) {
    if (framebuffer == NULL || text == NULL || text[0] == '\0') return;
    if (rect.w <= 0 || rect.h <= 0) return;

    uint8_t mods[DM_MAX_DIM * DM_MAX_DIM];
    int dim = 0;
    if (dm_encode(text, mods, &dim) != 0 || dim < 1) return;

    int mod = 0;
    mogo_rect_t used = { 0 };
    if (dm_fit(rect, dim, &mod, &used) != 0) return;
    const int x0 = used.x + DM_QUIET * mod;
    const int y0 = used.y + DM_QUIET * mod;

    for (int r = 0; r < dim; r++) {
        int run0 = -1;
        for (int c = 0; c <= dim; c++) {
            const int on = (c < dim && mods[r * dim + c]);
            if (on && run0 < 0) run0 = c;
            if (!on && run0 >= 0) {
                ui_fill_rect_fast(
                    (mogo_rect_t){
                        .x = x0 + run0 * mod,
                        .y = y0 + r * mod,
                        .w = (c - run0) * mod,
                        .h = mod,
                    },
                    UI_GRAY_BLACK, framebuffer
                );
                run0 = -1;
            }
        }
    }
}


/* ---- 10 Ticket Vector Styles ---- */
#define TKT_W UI_LOCK_WIDTH
#define TKT_H UI_LOCK_HEIGHT
#define TKT_PI 3.14159265f

/* ---- 基础像素与阴影原语 / Pixel, Shadow & Geometric Primitives ---- */

static inline bool tkt_in(int x, int y) {
    return x >= 0 && x < TKT_W && y >= 0 && y < TKT_H;
}

static inline void tkt_px(mogo_canvas_t *fb, int x, int y, uint8_t gray) {
    if (tkt_in(x, y)) epd_draw_pixel(x, y, gray, fb);
}

static void tkt_fill_rect(mogo_canvas_t *fb, int x, int y, int w, int h, uint8_t gray) {
    if (w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > TKT_W ? TKT_W : x + w;
    int y1 = y + h > TKT_H ? TKT_H : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    ui_fill_rect_fast((mogo_rect_t){x0, y0, x1 - x0, y1 - y0}, gray, fb);
}

static void tkt_hline(mogo_canvas_t *fb, int x, int y, int w, int thick, uint8_t gray) {
    tkt_fill_rect(fb, x, y, w, thick, gray);
}

static void tkt_vline(mogo_canvas_t *fb, int x, int y, int h, int thick, uint8_t gray) {
    tkt_fill_rect(fb, x, y, thick, h, gray);
}

static void tkt_stroke_rect(mogo_canvas_t *fb, int x, int y, int w, int h, int thick, uint8_t gray) {
    if (w <= 0 || h <= 0 || thick <= 0) return;
    tkt_fill_rect(fb, x, y, w, thick, gray);
    tkt_fill_rect(fb, x, y + h - thick, w, thick, gray);
    tkt_fill_rect(fb, x, y, thick, h, gray);
    tkt_fill_rect(fb, x + w - thick, y, thick, h, gray);
}

static void tkt_darken_px(mogo_canvas_t *fb, int x, int y, int keep_256) {
    if (!tkt_in(x, y)) return;
    if (keep_256 < 0) keep_256 = 0;
    if (keep_256 >= 256) return;
    unsigned bg = (unsigned)ui_read_pixel(fb, x, y) * 17u;
    unsigned v = (bg * (unsigned)keep_256 + 128u) >> 8;
    epd_draw_pixel(x, y, ui_image_dither_gray((uint8_t)v, x, y), fb);
}

static void tkt_blend_ink_px(mogo_canvas_t *fb, int x, int y, uint8_t ink, int alpha_256) {
    if (!tkt_in(x, y) || alpha_256 <= 0) return;
    if (alpha_256 >= 256) {
        epd_draw_pixel(x, y, ink, fb);
        return;
    }
    unsigned bg = (unsigned)ui_read_pixel(fb, x, y) * 17u;
    unsigned v = (bg * (unsigned)(256 - alpha_256) + (unsigned)ink * (unsigned)alpha_256 + 128u) >> 8;
    epd_draw_pixel(x, y, ui_image_dither_gray((uint8_t)v, x, y), fb);
}

static void tkt_line_thick(mogo_canvas_t *fb, int x0, int y0, int x1, int y1, int thick, uint8_t gray) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int r0 = -(thick - 1) / 2, r1 = thick / 2;
    for (;;) {
        for (int oy = r0; oy <= r1; ++oy)
            for (int ox = r0; ox <= r1; ++ox) tkt_px(fb, x0 + ox, y0 + oy, gray);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void tkt_line_blend(mogo_canvas_t *fb, int x0, int y0, int x1, int y1, int thick,
                           uint8_t ink, int alpha_256) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int r0 = -(thick - 1) / 2, r1 = thick / 2;
    for (;;) {
        for (int oy = r0; oy <= r1; ++oy)
            for (int ox = r0; ox <= r1; ++ox) tkt_blend_ink_px(fb, x0 + ox, y0 + oy, ink, alpha_256);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void tkt_diamond(mogo_canvas_t *fb, int cx, int cy, int r, uint8_t fill, int outline_gray) {
    for (int dy = -r; dy <= r; ++dy) {
        int span = r - abs(dy);
        for (int dx = -span; dx <= span; ++dx) {
            bool edge = abs(dx) == span;
            tkt_px(fb, cx + dx, cy + dy, (edge && outline_gray >= 0) ? (uint8_t)outline_gray : fill);
        }
    }
}

static void tkt_shadow_rect(mogo_canvas_t *fb, int x0, int y0, int w, int h,
                            int dx, int dy, int spread, int strength_256) {
    int rx0 = x0, ry0 = y0, rx1 = x0 + w, ry1 = y0 + h;
    int sx0 = x0 + dx - spread, sy0 = y0 + dy - spread;
    int sx1 = x0 + w + dx + spread, sy1 = y0 + h + dy + spread;
    if (sx0 < 0) sx0 = 0;
    if (sy0 < 0) sy0 = 0;
    if (sx1 > TKT_W) sx1 = TKT_W;
    if (sy1 > TKT_H) sy1 = TKT_H;
    int cx0 = x0 + dx, cy0 = y0 + dy, cx1 = x0 + w + dx, cy1 = y0 + h + dy;
    for (int y = sy0; y < sy1; ++y) {
        int dist_y = y < cy0 ? cy0 - y : (y >= cy1 ? y - cy1 + 1 : 0);
        for (int x = sx0; x < sx1; ++x) {
            if (x >= rx0 && x < rx1 && y >= ry0 && y < ry1) continue;
            int dist_x = x < cx0 ? cx0 - x : (x >= cx1 ? x - cx1 + 1 : 0);
            int d = dist_x > dist_y ? dist_x : dist_y;
            if (d > spread) continue;
            int falloff = spread > 0 ? (spread + 1 - d) : 1;
            int a = strength_256 * falloff * falloff / ((spread + 1) * (spread + 1));
            tkt_darken_px(fb, x, y, 256 - a);
        }
    }
}

static void tkt_corner_ornaments(mogo_canvas_t *fb, int x0, int y0, int x1, int y1, int s, uint8_t ink) {
    const int xs[4] = {x0, x1 - s, x0, x1 - s};
    const int ys[4] = {y0, y0, y1 - s, y1 - s};
    for (int i = 0; i < 4; ++i) {
        tkt_stroke_rect(fb, xs[i], ys[i], s, s, 1, ink);
        tkt_fill_rect(fb, xs[i] + 3, ys[i] + 3, s - 6, s - 6, ink);
    }
}

/* ---- 邮票齿孔、邮戳与火漆 / Perforations, Postmark & Wax Seal ---- */

static bool tkt_perf_inside(int lx, int ly, int w, int h, int pitch, int r, int tear_y) {
    if (lx < 0 || ly < 0 || lx >= w || ly >= h) return false;
    int rr = r * r;
    int margin = r + 14;
    if (ly <= r || ly >= h - 1 - r) {
        int nx = (w - 2 * margin) / pitch;
        if (nx < 2) nx = 2;
        int x_start = (w - nx * pitch) / 2;
        int idx = (lx - x_start + pitch / 2) / pitch;
        if (idx < 0) idx = 0;
        if (idx > nx) idx = nx;
        int dx = lx - (x_start + idx * pitch);
        if (ly <= r && dx * dx + ly * ly < rr) return false;
        int dy_b = (h - 1) - ly;
        if (dy_b <= r && dx * dx + dy_b * dy_b < rr) return false;
    }
    if (lx <= r || lx >= w - 1 - r) {
        int ny = (h - 2 * margin) / pitch;
        if (ny < 2) ny = 2;
        int y_start = (h - ny * pitch) / 2;
        int idx = (ly - y_start + pitch / 2) / pitch;
        if (idx < 0) idx = 0;
        if (idx > ny) idx = ny;
        int dy = ly - (y_start + idx * pitch);
        if (lx <= r && lx * lx + dy * dy < rr) return false;
        int dx_r = (w - 1) - lx;
        if (dx_r <= r && dx_r * dx_r + dy * dy < rr) return false;
    }
    if (tear_y > 0) {
        int nr = r * 3 / 2;
        int dy = ly - tear_y;
        if (abs(dy) <= nr) {
            if (lx <= nr && lx * lx + dy * dy < nr * nr) return false;
            int dx_r = (w - 1) - lx;
            if (dx_r <= nr && dx_r * dx_r + dy * dy < nr * nr) return false;
        }
    }
    return true;
}

static void tkt_perforated_paper(mogo_canvas_t *fb, int x0, int y0, int w, int h,
                                 int pitch, int r, uint8_t fill, uint8_t outline,
                                 bool shadow, int tear_y) {
    // 中央实心区的四邻点与偏移后的阴影落点均在纸内。一次填满，只在边带逐像素判定。
    // The solid core, its four neighbors and its shadow destinations all lie inside the paper.
    // Fill it in one pass and evaluate only the edge bands pixel by pixel.
    const int dx = shadow ? 7 : 0, dy = shadow ? 9 : 0;
    const int left = (tear_y > 0 ? r * 3 / 2 : r) + 1, top = r + 1;
    const int right = w - left - dx, bottom = h - top - dy;
    tkt_fill_rect(fb, x0 + left, y0 + top, right - left, bottom - top, fill);
    for (int ly = 0; ly < h; ++ly) {
        const bool skip_core = ly >= top && ly < bottom && right > left;
        const int py = y0 + ly;
        for (int lx = 0; lx < w; ++lx) {
            if (skip_core && lx == left) lx = right;
            if (!tkt_perf_inside(lx, ly, w, h, pitch, r, tear_y)) continue;
            if (shadow && !tkt_perf_inside(lx + dx, ly + dy, w, h, pitch, r, tear_y))
                tkt_darken_px(fb, x0 + lx + dx, py + dy, 152);
            bool border = !tkt_perf_inside(lx - 1, ly, w, h, pitch, r, tear_y) ||
                          !tkt_perf_inside(lx + 1, ly, w, h, pitch, r, tear_y) ||
                          !tkt_perf_inside(lx, ly - 1, w, h, pitch, r, tear_y) ||
                          !tkt_perf_inside(lx, ly + 1, w, h, pitch, r, tear_y);
            tkt_px(fb, x0 + lx, py, border ? outline : fill);
        }
    }
}

static void tkt_circle_ring_blend(mogo_canvas_t *fb, int cx, int cy, int r, int thick,
                                  uint8_t ink, int alpha_256) {
    int r_out = r + thick / 2;
    int r_in = r - (thick + 1) / 2;
    if (r_in < 0) r_in = 0;
    int ro2 = r_out * r_out, ri2 = r_in * r_in;
    for (int dy = -r_out; dy <= r_out; ++dy) {
        for (int dx = -r_out; dx <= r_out; ++dx) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= ro2 && d2 >= ri2) tkt_blend_ink_px(fb, cx + dx, cy + dy, ink, alpha_256);
        }
    }
}

static void tkt_postmark(mogo_canvas_t *fb, int cx, int cy, int r, const char *date_str,
                         const char *top_txt, const char *bot_txt,
                         bool waves_left, int waves_len) {
    const uint8_t ink = 0x10;
    const int alpha = 186;
    tkt_circle_ring_blend(fb, cx, cy, r, 2, ink, alpha);
    int r2 = r - 7;
    tkt_circle_ring_blend(fb, cx, cy, r2, 1, ink, alpha);

    int bar_dy = r * 28 / 100;
    int chord = (int)sqrtf((float)(r2 * r2 - bar_dy * bar_dy)) - 2;
    if (chord > 0) {
        tkt_line_blend(fb, cx - chord, cy - bar_dy, cx + chord, cy - bar_dy, 2, ink, alpha);
        tkt_line_blend(fb, cx - chord, cy + bar_dy, cx + chord, cy + bar_dy, 2, ink, alpha);
    }

    // 圆形日戳内文字 / Crisp stamped lettering inside postmark.
    const char *mid = (date_str && date_str[0]) ? date_str : "mogo";
    int mid_px = r * 20 / 100;
    if (mid_px < 12) mid_px = 12;
    int sub_px = r * 18 / 100;
    if (sub_px < 11) sub_px = 11;
    ui_text_title_ink_vc(fb, cx, cy, mid_px, mid, mid, ALIGN_CENTER, 3, 15);
    if (top_txt && top_txt[0])
        ui_text_title_ink_vc(fb, cx, cy - r * 54 / 100, sub_px, top_txt, top_txt, ALIGN_CENTER, 3, 15);
    if (bot_txt && bot_txt[0])
        ui_text_title_ink_vc(fb, cx, cy + r * 54 / 100, sub_px, bot_txt, bot_txt, ALIGN_CENTER, 3, 15);

    if (waves_len > 0) {
        int sign = waves_left ? -1 : 1;
        int x_start = cx + sign * (r + 8);
        const int wy_off[4] = {-22, -7, 7, 22};
        for (int wi = 0; wi < 4; ++wi) {
            int px0 = x_start, py0 = cy + wy_off[wi] + (int)(sinf((float)wi * 0.2f) * 4.0f);
            for (int t = 4; t <= waves_len; t += 4) {
                int px1 = x_start + sign * t;
                int py1 = cy + wy_off[wi] + (int)(sinf((float)t * 0.14f + (float)wi * 0.2f) * 4.0f);
                tkt_line_blend(fb, px0, py0, px1, py1, 2, ink, alpha);
                px0 = px1;
                py0 = py1;
            }
        }
    }
}

static float tkt_wax_radius(int r, float ang) {
    return (float)r + 3.0f * sinf(5.0f * ang + 0.4f) + 2.2f * cosf(7.0f * ang - 0.8f) +
           1.4f * sinf(11.0f * ang);
}

static void tkt_wax_seal(mogo_canvas_t *fb, int cx, int cy, int r, const char *pct_str) {
    int bound = r + 14;
    // 柔影 / Soft organic shadow.
    for (int dy = -bound; dy <= bound; ++dy) {
        for (int dx = -bound; dx <= bound; ++dx) {
            int sx = dx - 4, sy = dy - 6;
            float dist = sqrtf((float)(sx * sx + sy * sy));
            float ang = atan2f((float)sy, (float)sx);
            float rr = tkt_wax_radius(r, ang);
            if (dist <= rr + 5.0f && dist > rr - 3.0f) {
                int a = (int)((rr + 5.0f - dist) * 18.0f);
                if (a > 110) a = 110;
                tkt_darken_px(fb, cx + dx, cy + dy, 256 - a);
            } else if (dist <= rr - 3.0f) {
                tkt_darken_px(fb, cx + dx, cy + dy, 150);
            }
        }
    }
    // 有机轮廓深灰黑火漆本体 / Organic dark charcoal-black wax seal body.
    int r_rim = r - 7, r_in = r - 12;
    for (int dy = -bound; dy <= bound; ++dy) {
        for (int dx = -bound; dx <= bound; ++dx) {
            float dist = sqrtf((float)(dx * dx + dy * dy));
            float ang = atan2f((float)dy, (float)dx);
            float rr = tkt_wax_radius(r, ang);
            if (dist > rr) continue;
            uint8_t tone = 0x20;
            if (dist > rr - 1.6f) tone = 0x10;
            else if (fabsf(dist - (float)r_rim) < 1.3f) tone = 0x50;
            else if (fabsf(dist - (float)r_in) < 1.1f) tone = 0x70;
            else if (dist < (float)r_in) tone = 0x10;
            tkt_px(fb, cx + dx, cy + dy, tone);
        }
    }
    // 内圈细点饰 / Delicate inner dotted ring.
    int r_dot = r_in - 6;
    for (int k = 0; k < 32; ++k) {
        float ang = 2.0f * TKT_PI * (float)k / 32.0f;
        int px = cx + (int)lroundf((float)r_dot * cosf(ang));
        int py = cy + (int)lroundf((float)r_dot * sinf(ang));
        tkt_fill_rect(fb, px, py, 2, 2, 0x80);
    }
    // 浮雕反白数字与品牌 / Embossed crisp white typography.
    ui_text_title_ink_vc(fb, cx, cy - 8, 32, pct_str, pct_str, ALIGN_CENTER, 15, 1);
    ui_text_title_ink_vc(fb, cx, cy + 21, 15, "mogo", "mogo", ALIGN_CENTER, 12, 1);
}

/* ---- 书腰立体纸带、封面装裱、进度尺与节律图 / Obi, Cover, Progress & Rhythm ---- */

static void tkt_obi_band(mogo_canvas_t *fb, int x0, int y0, int w, int h, bool horizontal, uint8_t fill) {
    // 纸带投影 / Soft cast shadows onto underlying book cover or page.
    if (horizontal) {
        for (int i = 1; i <= 10; ++i) {
            int a = 110 * (11 - i) * (11 - i) / 121;
            for (int x = x0; x < x0 + w; ++x) tkt_darken_px(fb, x, y0 - i, 256 - a);
        }
        for (int i = 0; i < 16; ++i) {
            int a = 135 * (16 - i) * (16 - i) / 256;
            for (int x = x0; x < x0 + w; ++x) tkt_darken_px(fb, x, y0 + h + i, 256 - a);
        }
    } else {
        for (int i = 1; i <= 12; ++i) {
            int a = 115 * (13 - i) * (13 - i) / 169;
            for (int y = y0; y < y0 + h; ++y) tkt_darken_px(fb, x0 - i, y, 256 - a);
        }
        for (int i = 0; i < 16; ++i) {
            int a = 135 * (16 - i) * (16 - i) / 256;
            for (int y = y0; y < y0 + h; ++y) tkt_darken_px(fb, x0 + w + i, y, 256 - a);
        }
    }
    tkt_fill_rect(fb, x0, y0, w, h, fill);
    // 书口/上下包边立体卷曲渐影 / 3D book-edge wrap shading.
    if (horizontal) {
        const int edge = 24;
        for (int i = 0; i < edge; ++i) {
            int t = edge - i;
            int sub = 34 * t * t / (edge * edge);
            uint8_t v = (uint8_t)(fill > sub ? fill - sub : 0);
            for (int y = y0; y < y0 + h; ++y) {
                tkt_px(fb, x0 + i, y, ui_image_dither_gray(v, x0 + i, y));
                tkt_px(fb, x0 + w - 1 - i, y, ui_image_dither_gray(v, x0 + w - 1 - i, y));
            }
        }
    } else {
        const int edge = 26;
        for (int i = 0; i < edge; ++i) {
            int t = edge - i;
            int sub = 34 * t * t / (edge * edge);
            uint8_t v = (uint8_t)(fill > sub ? fill - sub : 0);
            for (int x = x0; x < x0 + w; ++x) {
                tkt_px(fb, x, y0 + i, ui_image_dither_gray(v, x, y0 + i));
                tkt_px(fb, x, y0 + h - 1 - i, ui_image_dither_gray(v, x, y0 + h - 1 - i));
            }
        }
    }
}

static void tkt_cover_box(mogo_canvas_t *fb, mogo_rect_t box, const book_ticket_data_t *d,
                          int mat, int border, bool shadow, bool center_crop) {
    if (shadow) {
        tkt_shadow_rect(fb, box.x - mat, box.y - mat, box.w + mat * 2, box.h + mat * 2,
                        4, 6, 5, 84);
    }
    if (mat > 0) {
        tkt_fill_rect(fb, box.x - mat, box.y - mat, box.w + mat * 2, box.h + mat * 2, UI_GRAY_WHITE);
        tkt_stroke_rect(fb, box.x - mat, box.y - mat, box.w + mat * 2, box.h + mat * 2, 1, 0x10);
    }
    tkt_fill_rect(fb, box.x, box.y, box.w, box.h, 0xe0);
    if (d->cover_gray) {
        const int sw = (int)(d->cover_w ? d->cover_w : BOOK_COVER_W);
        const int sh = (int)(d->cover_h ? d->cover_h : BOOK_COVER_H);
        int crop_x = 0, crop_y = 0, crop_w = sw, crop_h = sh;
        if (center_crop) {
            if ((int64_t)sw * box.h > (int64_t)sh * box.w) {
                crop_w = (int)((int64_t)sh * box.w / box.h);
                if (crop_w < 1) crop_w = 1;
                crop_x = (sw - crop_w) / 2;
            } else {
                crop_h = (int)((int64_t)sw * box.h / box.w);
                if (crop_h < 1) crop_h = 1;
                crop_y = 0; // 保留封面偏上主体 / Keep upper cover artwork subject.
            }
        }
        const uint8_t *win = d->cover_gray + (size_t)crop_y * (size_t)sw + (size_t)crop_x;
        const image_gray_axis_t xs = image_gray_axis(crop_w, box.w);
        const image_gray_axis_t ys = image_gray_axis(crop_h, box.h);
        for (int y = 0; y < box.h; ++y) {
            int py = box.y + y;
            if (py < 0 || py >= TKT_H) continue;
            const image_gray_row_t row = image_gray_row(win, (unsigned)sw, ys, y);
            for (int x = 0; x < box.w; ++x) {
                int px = box.x + x;
                if (px < 0 || px >= TKT_W) continue;
                uint8_t tone = ui_image_cover_tone(image_gray_sample(row, xs, x), d->contrast);
                epd_draw_pixel(px, py, ui_image_dither_gray(tone, px, py), fb);
            }
        }
    } else {
        // 无封面时居中显示精排书名卡片 / Fallback minimalist text cover card.
        tkt_stroke_rect(fb, box.x + 8, box.y + 8, box.w - 16, box.h - 16, 1, 0x80);
        char short_title[256];
        snprintf(short_title, sizeof(short_title), "%s", d->title);
        int px = ui_text_title_fit_sized(short_title, 28, box.w - 28, short_title, 28);
        ui_text_title_ink_vc(fb, box.x + box.w / 2, box.y + box.h / 2, px,
                             short_title, short_title, ALIGN_CENTER, 1, 14);
    }
    if (border > 0) tkt_stroke_rect(fb, box.x, box.y, box.w, box.h, border, 0x10);
}

static void tkt_progress_bar(mogo_canvas_t *fb, int x, int y, int w, int h,
                             unsigned pct, bool valid, uint8_t track, uint8_t fill, bool diamond) {
    tkt_fill_rect(fb, x, y, w, h, track);
    int fw = valid ? (int)((unsigned)w * (pct > 100u ? 100u : pct) / 100u) : 0;
    if (fw > 0) tkt_fill_rect(fb, x, y, fw, h, fill);
    if (diamond && valid) tkt_diamond(fb, x + fw, y + h / 2, h + 4, fill, 0xff);
}

static void tkt_rhythm_bars(mogo_canvas_t *fb, int x, int y, int w, int h,
                            const uint32_t *days, int count, bool valid) {
    if (count <= 0 || w <= 0 || h <= 0) return;
    int gap = 4;
    int bw = (w - gap * (count - 1)) / count;
    if (bw < 4) { gap = 2; bw = (w - gap * (count - 1)) / count; }
    if (bw < 2) bw = 2;
    int total_w = count * bw + (count - 1) * gap;
    int ox = x + (w - total_w) / 2;
    tkt_hline(fb, ox, y + h, total_w, 1, 0x80);
    uint32_t mx = 0;
    if (valid) {
        for (int i = 0; i < count; ++i)
            if (days[i] > mx) mx = days[i];
    }
    for (int i = 0; i < count; ++i) {
        int bx = ox + i * (bw + gap);
        uint32_t v = valid ? days[i] : 0;
        if (!v || !mx) {
            tkt_fill_rect(fb, bx, y + h - 3, bw, 3, 0xd0);
        } else {
            int bh = (int)((uint64_t)v * (unsigned)(h - 2) / mx);
            if (bh < 5) bh = 5;
            uint8_t tone = (i == count - 1) ? 0x10 : (v * 5 >= mx * 3 ? 0x30 : 0x60);
            tkt_fill_rect(fb, bx, y + h - bh, bw, bh, tone);
        }
    }
}

static void tkt_seal_chop(mogo_canvas_t *fb, int cx, int cy, int size, const char *glyph,
                          bool inverted, uint8_t ink8, uint8_t bg8) {
    int x0 = cx - size / 2, y0 = cy - size / 2;
    if (inverted) {
        ui_fill_round_rect_raw(fb, (mogo_rect_t){x0, y0, size, size}, 4, ink8);
        ui_draw_round_rect_raw(fb, (mogo_rect_t){x0 + 3, y0 + 3, size - 6, size - 6}, 2, bg8);
        ui_text_title_ink_vc(fb, cx, cy, size * 58 / 100, glyph, glyph,
                             ALIGN_CENTER, bg8 >> 4, ink8 >> 4);
    } else {
        ui_fill_round_rect_raw(fb, (mogo_rect_t){x0, y0, size, size}, 4, bg8);
        ui_draw_round_rect_raw(fb, (mogo_rect_t){x0, y0, size, size}, 4, ink8);
        ui_draw_round_rect_raw(fb, (mogo_rect_t){x0 + 1, y0 + 1, size - 2, size - 2}, 3, ink8);
        ui_text_title_ink_vc(fb, cx, cy, size * 58 / 100, glyph, glyph,
                             ALIGN_CENTER, ink8 >> 4, bg8 >> 4);
    }
}

/* ---- UTF-8 安全排版与东亚竖排 / UTF-8 Text Fit, Wrap & East-Asian Vertical Text ---- */

static size_t tkt_utf8_step(const char *s) {
    unsigned char c = (unsigned char)*s;
    if (!c) return 0;
    if (c < 0x80u) return 1;
    size_t n = (c & 0xe0u) == 0xc0u ? 2 : (c & 0xf0u) == 0xe0u ? 3 : (c & 0xf8u) == 0xf0u ? 4 : 1;
    for (size_t i = 1; i < n; ++i)
        if (((unsigned char)s[i] & 0xc0u) != 0x80u) return 1;
    return n;
}

static uint32_t tkt_utf8_cp(const char *s, size_t n) {
    const unsigned char *u = (const unsigned char *)s;
    if (n == 1) return u[0];
    if (n == 2) return ((uint32_t)(u[0] & 0x1fu) << 6) | (u[1] & 0x3fu);
    if (n == 3) return ((uint32_t)(u[0] & 0x0fu) << 12) | ((uint32_t)(u[1] & 0x3fu) << 6) | (u[2] & 0x3fu);
    if (n == 4) return ((uint32_t)(u[0] & 0x07u) << 18) | ((uint32_t)(u[1] & 0x3fu) << 12) |
                       ((uint32_t)(u[2] & 0x3fu) << 6) | (u[3] & 0x3fu);
    return u[0];
}

static bool tkt_no_line_start(uint32_t cp) {
    switch (cp) {
        case 0xff0c: case 0x3002: case 0x3001: case 0xff01: case 0xff1f:
        case 0xff1b: case 0xff1a: case 0x201d: case 0x2019: case 0x300b:
        case 0x3009: case 0xff09: case 0x3011: case 0x00b7: case 0x2014:
        case 0x2026: case '.': case ',': case '!': case '?': case ';': case ':': case ')':
            return true;
        default: return false;
    }
}

static void tkt_draw_line_fit(mogo_canvas_t *fb, int x, int cy, int px, int max_w, const char *text,
                              enum chart_align align, uint8_t ink4, uint8_t paper4, bool bold) {
    if (!text || !text[0] || max_w <= 0) return;
    char buf[288];
    snprintf(buf, sizeof(buf), "%s", ui_tr(text));
    // 优先在 72%..100% 字号内自适应，避免长标题过早截断；补充位图跟随请求字号而非压回 24px。
    // Shrink gently (72%..100%) before truncating; pass supplement_px=use_px so hanzi supplement scales cleanly.
    int use_px = px;
    int min_px = px * 72 / 100;
    if (min_px < 12) min_px = 12;
    int resolved = use_px;
    while (use_px > min_px && ui_text_title_measure_sized(use_px, buf, buf, use_px, &resolved) > max_w) {
        use_px -= 2;
    }
    resolved = ui_text_title_fit_sized(buf, use_px, max_w, buf, use_px);
    if (bold && ink4 <= 2 && paper4 == 15) {
        ui_text_title_bold_vc(fb, x, cy, resolved, buf, buf, align);
    } else {
        ui_text_title_ink_vc(fb, x, cy, resolved, buf, buf, align, ink4, paper4);
        if (bold && ink4 >= 13) {
            ui_text_title_ink_vc(fb, x + 1, cy, resolved, buf, buf, align, ink4, paper4);
        }
    }
}

static int tkt_wrap_lines(const char *text, int px, int max_w, int max_lines,
                          char out[][160], int *out_px) {
    if (!text || !text[0] || max_lines <= 0 || max_w <= 0) return 0;
    int actual_px = px;
    (void)ui_text_title_measure_sized(px, text, text, px, &actual_px);
    if (out_px) *out_px = actual_px;
    const char *p = text;
    int count = 0;
    while (*p && count < max_lines) {
        char *dst = out[count];
        size_t used = 0;
        dst[0] = '\0';
        while (*p) {
            if (*p == '\n') { ++p; break; }
            size_t step = tkt_utf8_step(p);
            if (!step) break;
            if (used + step >= 152) break;
            memcpy(dst + used, p, step);
            dst[used + step] = '\0';
            if (ui_text_title_width_px(actual_px, dst, text) > max_w) {
                dst[used] = '\0';
                if (used == 0) {
                    memcpy(dst, p, step);
                    dst[step] = '\0';
                    p += step;
                    break;
                }
                // 避头点循环退字：连续闭标点（如 “。”）须与前一正文字符一起折到下行。
                // Kinsoku while-loop: keep consecutive closing marks (e.g. '。”') attached to the preceding char.
                while (used > 3 && count + 1 < max_lines &&
                       tkt_no_line_start(tkt_utf8_cp(p, tkt_utf8_step(p)))) {
                    size_t back = used - 1;
                    while (back && ((unsigned char)dst[back] & 0xc0u) == 0x80u) --back;
                    if (back == 0) break;
                    p -= (used - back);
                    used = back;
                    dst[used] = '\0';
                }
                break;
            }
            used += step;
            p += step;
        }
        ++count;
    }
    // 末行截断补省略号 / Add ellipsis when truncated on the final line.
    if (*p && count > 0) {
        char *last = out[count - 1];
        size_t len = strlen(last);
        if (len > 155) {
            len = 155;
            while (len && ((unsigned char)last[len] & 0xc0u) == 0x80u) --len;
        }
        while (len > 0) {
            char probe[160];
            snprintf(probe, sizeof(probe), "%.*s…", (int)len, last);
            if (ui_text_title_width_px(actual_px, probe, text) <= max_w) {
                memcpy(last, probe, sizeof(probe));
                break;
            }
            --len;
            while (len && ((unsigned char)last[len] & 0xc0u) == 0x80u) --len;
        }
    }
    return count;
}

static int tkt_draw_wrapped(mogo_canvas_t *fb, int x, int y0, int max_w, int px, int line_h,
                            int max_lines, const char *text, enum chart_align align,
                            uint8_t ink4, uint8_t paper4, bool bold) {
    char lines[4][160];
    int cap = max_lines > 4 ? 4 : max_lines;
    int wrap_w = max_w;
    if (align == ALIGN_CENTER && cap == 2 && text && text[0]) {
        int probe_px = px;
        int full_w = ui_text_title_measure_sized(px, text, text, px, &probe_px);
        if (full_w > max_w && full_w <= max_w * 182 / 100) {
            int balanced = full_w * 56 / 100;
            if (balanced < max_w) wrap_w = balanced;
        }
    }
    int actual_px = px;
    int n = tkt_wrap_lines(text, px, wrap_w, cap, lines, &actual_px);
    int ax = align == ALIGN_CENTER ? x + max_w / 2
           : align == ALIGN_RIGHT  ? x + max_w : x;
    for (int i = 0; i < n; ++i) {
        int cy = y0 + i * line_h + line_h / 2;
        if (bold && ink4 <= 2 && paper4 == 15) {
            ui_text_title_bold_vc(fb, ax, cy, actual_px, lines[i], text, align);
        } else {
            ui_text_title_ink_vc(fb, ax, cy, actual_px, lines[i], text, align, ink4, paper4);
        }
    }
    return n;
}

/* 矢量绘制竖排弯角引号与竖排省略号，不依赖任何字库竖排字形 / Pure-vector vertical punctuation. */
static void tkt_draw_vert_bracket(mogo_canvas_t *fb, int cx, int cy, int px, bool open, uint8_t gray) {
    int arm = px * 42 / 100;
    if (arm < 7) arm = 7;
    int t = px >= 26 ? 2 : 1;
    if (open) {
        // ﹁：右折向下 / Top-right corner opening bracket.
        tkt_hline(fb, cx - arm / 2, cy - arm / 3, arm, t, gray);
        tkt_vline(fb, cx + arm / 2 - t, cy - arm / 3, arm, t, gray);
    } else {
        // ﹂：左折向右 / Bottom-left corner closing bracket.
        tkt_vline(fb, cx - arm / 2, cy - arm * 2 / 3, arm, t, gray);
        tkt_hline(fb, cx - arm / 2, cy + arm / 3 - t, arm, t, gray);
    }
}

static void tkt_draw_vert_ellipsis(mogo_canvas_t *fb, int cx, int cy, int step, uint8_t gray) {
    int gap = step / 4;
    if (gap < 5) gap = 5;
    for (int k = -1; k <= 1; ++k) tkt_fill_rect(fb, cx - 1, cy + k * gap - 1, 3, 3, gray);
}

static int tkt_draw_vertical(mogo_canvas_t *fb, int cx, int y0, int max_y, int px, int step,
                             const char *text, bool quote_wrap, uint8_t ink4, uint8_t paper4, bool bold) {
    if (!text || !text[0]) return y0;
    int actual_px = px;
    (void)ui_text_title_measure_sized(px, text, text, px, &actual_px);
    uint8_t ink8 = (uint8_t)(ink4 * 17u);
    int y = y0;
    if (quote_wrap && y + step <= max_y) {
        tkt_draw_vert_bracket(fb, cx, y + step / 2, px, true, ink8);
        y += step * 82 / 100;
    }
    const char *p = text;
    bool truncated = false;
    while (*p) {
        int reserve = quote_wrap ? step * 2 : step;
        size_t n = tkt_utf8_step(p);
        if (!n) break;
        if (y + reserve > max_y && p[n] != '\0') {
            truncated = true;
            break;
        }
        if (y + step * 7 / 10 > max_y) {
            truncated = true;
            break;
        }
        uint32_t cp = tkt_utf8_cp(p, n);
        if (cp == ' ') {
            y += step * 45 / 100;
            p += n;
            continue;
        }
        if (cp == 0x201c || cp == 0x300c || cp == 0x3010 || cp == 0xff08) {
            tkt_draw_vert_bracket(fb, cx, y + step / 2, px, true, ink8);
        } else if (cp == 0x201d || cp == 0x300d || cp == 0x3011 || cp == 0xff09) {
            tkt_draw_vert_bracket(fb, cx, y + step / 2, px, false, ink8);
        } else if (cp == 0x2014) {
            tkt_vline(fb, cx, y + step / 6, step * 2 / 3, 2, ink8);
        } else if (cp == 0x2026) {
            tkt_draw_vert_ellipsis(fb, cx, y + step / 2, step, ink8);
        } else {
            char ch[8];
            memcpy(ch, p, n);
            ch[n] = '\0';
            int ox = 0, oy = 0;
            if (cp == 0xff0c || cp == 0x3002 || cp == 0x3001 || cp == 0xff1b || cp == 0xff1a) {
                ox = step * 22 / 100;
                oy = -step * 20 / 100;
            }
            if (bold && ink4 <= 2 && paper4 == 15) {
                ui_text_title_bold_vc(fb, cx + ox, y + step / 2 + oy, actual_px, ch, text, ALIGN_CENTER);
            } else {
                ui_text_title_ink_vc(fb, cx + ox, y + step / 2 + oy, actual_px, ch, text,
                                     ALIGN_CENTER, ink4, paper4);
            }
        }
        y += step;
        p += n;
    }
    if (truncated && y + step <= max_y + step / 3) {
        tkt_draw_vert_ellipsis(fb, cx, y + step / 2, step, ink8);
        y += step * 82 / 100;
    }
    if (quote_wrap && y + step / 2 <= max_y + step / 2) {
        tkt_draw_vert_bracket(fb, cx, y + step / 2, px, false, ink8);
        y += step * 82 / 100;
    }
    return y;
}

/* ---- 通用文案格式化 / Shared String Formatting ---- */

static void tkt_fmt_pct(const book_ticket_data_t *d, char *out, size_t cap) {
    if (d->has_progress) snprintf(out, cap, "%u%%", d->pct);
    else snprintf(out, cap, "—");
}

static void tkt_fmt_chapter(const book_ticket_data_t *d, char *out, size_t cap) {
    if (d->has_progress) snprintf(out, cap, ui_tr("第 %u 章"), d->chapter);
    else snprintf(out, cap, "%s", ui_tr("章节 —"));
}

static void tkt_fmt_chapter_short(const book_ticket_data_t *d, char *out, size_t cap) {
    if (d->has_progress) snprintf(out, cap, "CH.%02u", d->chapter);
    else snprintf(out, cap, "CH.--");
}

static void tkt_fmt_chapter_cn(const book_ticket_data_t *d, char *out, size_t cap) {
    if (!d->has_progress) { snprintf(out, cap, "%s", ui_tr("章节")); return; }
    static const char *const digits[] = {"零", "一", "二", "三", "四", "五", "六", "七", "八", "九"};
    unsigned n = d->chapter;
    if (n == 0 || n >= 100) {
        snprintf(out, cap, "第%u章", n);
        return;
    }
    if (n < 10) snprintf(out, cap, "第%s章", digits[n]);
    else if (n == 10) snprintf(out, cap, "第十章");
    else if (n < 20) snprintf(out, cap, "第十%s章", digits[n % 10]);
    else if (n % 10 == 0) snprintf(out, cap, "第%s十章", digits[n / 10]);
    else snprintf(out, cap, "第%s十%s章", digits[n / 10], digits[n % 10]);
}

static void tkt_fmt_today_compact(const book_ticket_data_t *d, char *out, size_t cap) {
    if (d->has_today) snprintf(out, cap, ui_tr("%llu 分钟 · %u 页"), d->today_min, d->today_turns);
    else snprintf(out, cap, "%s", ui_tr("日期未同步"));
}

static void tkt_fmt_today_labeled(const book_ticket_data_t *d, char *out, size_t cap) {
    if (d->has_today) snprintf(out, cap, ui_tr("今日阅读 %llu 分钟 · 翻页 %u 次"), d->today_min, d->today_turns);
    else snprintf(out, cap, "%s", ui_tr("今日阅读 — · 日期未同步"));
}

static void tkt_fmt_today_short(const book_ticket_data_t *d, char *out, size_t cap) {
    if (d->has_today) snprintf(out, cap, ui_tr("今日 %llu分 · %u页"), d->today_min, d->today_turns);
    else snprintf(out, cap, "%s", ui_tr("今日 —"));
}

static void tkt_fmt_total_compact(const book_ticket_data_t *d, char *out, size_t cap) {
    snprintf(out, cap, ui_tr("%llu时%llu分 · %u页"), d->total_hours, d->total_min, d->total_turns);
}

static void tkt_fmt_total_labeled(const book_ticket_data_t *d, char *out, size_t cap) {
    snprintf(out, cap, ui_tr("累计阅读 %llu 小时 %llu 分 · %u 页"), d->total_hours, d->total_min, d->total_turns);
}

static void tkt_fmt_author_line(const book_ticket_data_t *d, char *out, size_t cap) {
    if (!d->author[0]) { out[0] = '\0'; return; }
    const char *by = ui_tr("著");
    if (by && by[0]) snprintf(out, cap, "%s  %s", d->author, by);
    else snprintf(out, cap, "%s", d->author);
}

static void tkt_fmt_quote(const book_ticket_data_t *d, char *out, size_t cap) {
    if (d->excerpt[0]) snprintf(out, cap, "“%s”", d->excerpt);
    else out[0] = '\0';
}

/* ============================================================================
 * 0. 邮票 A · 典藏邮票 (Classic Commemorative Stamp)
 * ============================================================================ */
static void draw_stamp_classic(mogo_canvas_t *fb, const book_ticket_data_t *d) {
    const int x0 = 54, y0 = 78, w = 576, h = 1052;
    tkt_perforated_paper(fb, x0, y0, w, h, 34, 10, 0xff, 0x10, true, 0);

    const int fx0 = x0 + 30, fy0 = y0 + 30, fx1 = x0 + w - 30, fy1 = y0 + h - 38;
    tkt_stroke_rect(fb, fx0, fy0, fx1 - fx0, fy1 - fy0, 3, 0x10);
    tkt_stroke_rect(fb, fx0 + 7, fy0 + 7, fx1 - fx0 - 14, fy1 - fy0 - 14, 1, 0x10);
    tkt_corner_ornaments(fb, fx0 + 7, fy0 + 7, fx1 - 7, fy1 - 7, 11, 0x10);

    const int ix0 = fx0 + 28, ix1 = fx1 - 28, iw = ix1 - ix0;
    tkt_draw_line_fit(fb, ix0, fy0 + 42, 26, 260, "mogo  POST", ALIGN_LEFT, 1, 15, true);
    tkt_draw_line_fit(fb, ix0, fy0 + 74, 21, 260, "阅读纪念邮票", ALIGN_LEFT, 5, 15, false);

    char pct[16], chap[48];
    tkt_fmt_pct(d, pct, sizeof(pct));
    tkt_fmt_chapter(d, chap, sizeof(chap));
    tkt_draw_line_fit(fb, ix1, fy0 + 46, 52, 200, pct, ALIGN_RIGHT, 1, 15, true);
    tkt_draw_line_fit(fb, ix1, fy0 + 88, 20, 200, chap, ALIGN_RIGHT, 5, 15, false);
    tkt_hline(fb, ix0, fy0 + 114, iw, 1, 0x10);

    const int cw = 304, ch = 416;
    const int cx_cov = (TKT_W - cw) / 2, cy_cov = fy0 + 142;
    tkt_cover_box(fb, (mogo_rect_t){cx_cov, cy_cov, cw, ch}, d, 8, 2, false, false);
    tkt_postmark(fb, cx_cov + cw - 12, cy_cov + 46, 56, d->date_str, "mogo POST", "READING", true, 82);

    const int ty = cy_cov + ch + 56;
    tkt_draw_line_fit(fb, TKT_W / 2, ty, 44, iw, d->title, ALIGN_CENTER, 1, 15, true);
    char author_line[160];
    tkt_fmt_author_line(d, author_line, sizeof(author_line));
    const int ay = ty + 52;
    if (author_line[0]) {
        int apx = 24;
        int aw = ui_text_title_measure_sized(24, author_line, author_line, 24, &apx);
        if (aw > iw - 100) {
            tkt_draw_line_fit(fb, TKT_W / 2, ay, 24, iw, author_line, ALIGN_CENTER, 4, 15, false);
        } else {
            ui_text_title_ink_vc(fb, TKT_W / 2, ay, apx, author_line, author_line, ALIGN_CENTER, 4, 15);
            tkt_hline(fb, TKT_W / 2 - aw / 2 - 42, ay, 28, 1, 0x80);
            tkt_hline(fb, TKT_W / 2 + aw / 2 + 14, ay, 28, 1, 0x80);
        }
    }

    const int dy1 = ay + 36;
    tkt_hline(fb, ix0, dy1, iw, 1, 0x10);

    char quote[BOOK_EXCERPT_CAP + 12];
    tkt_fmt_quote(d, quote, sizeof(quote));
    if (quote[0]) {
        tkt_draw_wrapped(fb, ix0 + 4, dy1 + 16, iw - 8, 23, 36, 2, quote, ALIGN_CENTER, 2, 15, false);
    }

    const int sy = dy1 + 114;
    tkt_hline(fb, ix0, sy, iw, 1, 0xa0);
    const int mid_x = TKT_W / 2;
    tkt_vline(fb, mid_x, sy + 14, 64, 1, 0xb0);

    char today_c[64], total_c[64];
    tkt_fmt_today_compact(d, today_c, sizeof(today_c));
    tkt_fmt_total_compact(d, total_c, sizeof(total_c));
    tkt_draw_line_fit(fb, (ix0 + mid_x) / 2, sy + 28, 18, iw / 2 - 12, "今日阅读", ALIGN_CENTER, 6, 15, false);
    tkt_draw_line_fit(fb, (ix0 + mid_x) / 2, sy + 60, 22, iw / 2 - 12, today_c, ALIGN_CENTER, 1, 15, true);
    tkt_draw_line_fit(fb, (mid_x + ix1) / 2, sy + 28, 18, iw / 2 - 12, "累计阅读", ALIGN_CENTER, 6, 15, false);
    tkt_draw_line_fit(fb, (mid_x + ix1) / 2, sy + 60, 22, iw / 2 - 12, total_c, ALIGN_CENTER, 1, 15, true);

    tkt_progress_bar(fb, ix0, fy1 - 30, iw, 6, d->pct, d->has_progress, 0xc0, 0x10, false);

    char plate[64];
    if (d->has_date) snprintf(plate, sizeof(plate), "(1-1) T  ·  %s  ·  mogo", d->date_str);
    else snprintf(plate, sizeof(plate), "(1-1) T  ·  mogo");
    tkt_draw_line_fit(fb, TKT_W / 2, fy1 + 14, 15, w - 60, plate, ALIGN_CENTER, 5, 15, false);
}

/* ============================================================================
 * 1. 邮票 B · 小型张 (Philatelic Souvenir Sheet)
 * ============================================================================ */
static void draw_stamp_sheet(mogo_canvas_t *fb, const book_ticket_data_t *d) {
    const int x0 = 48, y0 = 86, w = 588, h = 1044;
    tkt_shadow_rect(fb, x0, y0, w, h, 7, 10, 7, 108);
    tkt_fill_rect(fb, x0, y0, w, h, 0xff);
    tkt_stroke_rect(fb, x0, y0, w, h, 2, 0x10);
    tkt_stroke_rect(fb, x0 + 8, y0 + 8, w - 16, h - 16, 6, 0xb0);
    tkt_stroke_rect(fb, x0 + 18, y0 + 18, w - 36, h - 36, 1, 0x10);

    const int ix0 = x0 + 40, ix1 = x0 + w - 40, iw = ix1 - ix0;
    tkt_draw_line_fit(fb, ix0, y0 + 48, 22, 320, "mogo · 阅览纪念小型张", ALIGN_LEFT, 1, 15, true);
    char serial[40];
    if (d->has_date) snprintf(serial, sizeof(serial), "NO. %s", d->date_compact);
    else snprintf(serial, sizeof(serial), "NO. mogo");
    tkt_draw_line_fit(fb, ix1, y0 + 48, 17, 200, serial, ALIGN_RIGHT, 5, 15, false);
    tkt_hline(fb, ix0, y0 + 74, iw, 2, 0x10);
    tkt_hline(fb, ix0, y0 + 79, iw, 1, 0x80);

    // 护邮袋 + 内嵌真齿孔小邮票 / Museum stamp mount + inset perforated stamp.
    const int sx0 = ix0 + 8, sy0 = y0 + 108, sw = 316, sh = 434;
    tkt_fill_rect(fb, sx0 - 8, sy0 - 8, sw + 16, sh + 16, 0xd0);
    tkt_stroke_rect(fb, sx0 - 8, sy0 - 8, sw + 16, sh + 16, 1, 0x80);
    tkt_perforated_paper(fb, sx0, sy0, sw, sh, 26, 7, 0xff, 0x20, false, 0);

    tkt_cover_box(fb, (mogo_rect_t){sx0 + 24, sy0 + 24, sw - 48, sh - 74}, d, 0, 1, false, false);
    char pct[16], ch_short[24];
    tkt_fmt_pct(d, pct, sizeof(pct));
    tkt_fmt_chapter_short(d, ch_short, sizeof(ch_short));
    tkt_fill_rect(fb, sx0 + 24, sy0 + 24, 80, 38, 0xff);
    tkt_stroke_rect(fb, sx0 + 24, sy0 + 24, 80, 38, 1, 0x10);
    tkt_draw_line_fit(fb, sx0 + 64, sy0 + 43, 24, 72, pct, ALIGN_CENTER, 1, 15, true);
    tkt_draw_line_fit(fb, sx0 + 26, sy0 + sh - 34, 16, 150, "mogo POST", ALIGN_LEFT, 2, 15, true);
    tkt_draw_line_fit(fb, sx0 + sw - 26, sy0 + sh - 34, 15, 110, ch_short, ALIGN_RIGHT, 5, 15, false);

    // 右侧竖排题签与闲章 / Right vertical colophon & seal chop.
    const int col_title_x = ix1 - 44;
    const int col_sub_x = ix1 - 108;
    tkt_draw_vertical(fb, col_title_x, sy0 + 12, sy0 + sh - 68, 46, 64, d->title, false, 1, 15, true);
    tkt_seal_chop(fb, col_title_x, sy0 + sh - 34, 38, "阅", true, 0x20, 0xff);

    char v_sub[160], ch_cn[32];
    tkt_fmt_author_line(d, v_sub, sizeof(v_sub));
    tkt_fmt_chapter_cn(d, ch_cn, sizeof(ch_cn));
    int y_after_a = sy0 + 36;
    if (v_sub[0]) {
        y_after_a = tkt_draw_vertical(fb, col_sub_x, sy0 + 36, sy0 + 240, 24, 36, v_sub, false, 3, 15, false);
        tkt_vline(fb, col_sub_x, y_after_a + 8, 28, 1, 0x80);
        y_after_a += 46;
    }
    tkt_draw_vertical(fb, col_sub_x, y_after_a, sy0 + sh - 16, 22, 33, ch_cn, false, 5, 15, false);

    tkt_postmark(fb, sx0 + sw - 14, sy0 + 50, 50, d->date_str, "mogo", "FIRST DAY", true, 72);

    // 中部大引号书摘 / Middle quote band.
    const int qy0 = sy0 + sh + 42;
    tkt_hline(fb, ix0, qy0, iw, 1, 0x10);
    if (d->excerpt[0]) {
        ui_text_title_ink_vc(fb, ix0 + 20, qy0 + 50, 64, "“", "“", ALIGN_CENTER, 10, 15);
        tkt_draw_wrapped(fb, ix0 + 54, qy0 + 24, iw - 64, 25, 39, 3, d->excerpt, ALIGN_LEFT, 1, 15, false);
    }
    tkt_hline(fb, ix0, qy0 + 150, iw, 1, 0x10);

    // 三列统计数据 / 3-column telemetry grid.
    const int gy0 = qy0 + 168;
    const int col_w = iw / 3;
    char chap[48], m1[48], s1[48], m2[48], s2[48];
    tkt_fmt_chapter(d, chap, sizeof(chap));
    if (d->has_today) {
        snprintf(m1, sizeof(m1), ui_tr("%llu 分钟"), d->today_min);
        snprintf(s1, sizeof(s1), ui_tr("翻页 %u 次"), d->today_turns);
    } else {
        snprintf(m1, sizeof(m1), "—");
        snprintf(s1, sizeof(s1), "%s", ui_tr("日期未同步"));
    }
    snprintf(m2, sizeof(m2), ui_tr("%llu时%llu分"), d->total_hours, d->total_min);
    snprintf(s2, sizeof(s2), ui_tr("翻页 %u 次"), d->total_turns);

    const char *lbls[3] = {"阅读进度", "今日阅读", "累计阅读"};
    const char *vals[3] = {pct, m1, m2};
    const char *subs[3] = {chap, s1, s2};
    for (int i = 0; i < 3; ++i) {
        int cxc = ix0 + col_w * i + col_w / 2;
        if (i > 0) tkt_vline(fb, ix0 + col_w * i, gy0 + 6, 90, 1, 0xb0);
        tkt_draw_line_fit(fb, cxc, gy0 + 14, 18, col_w - 10, lbls[i], ALIGN_CENTER, 6, 15, false);
        tkt_draw_line_fit(fb, cxc, gy0 + 48, 26, col_w - 10, vals[i], ALIGN_CENTER, 1, 15, true);
        tkt_draw_line_fit(fb, cxc, gy0 + 82, 18, col_w - 10, subs[i], ALIGN_CENTER, 5, 15, false);
    }

    // 近 21 日阅读节律柱状图 / Recent 21-day reading rhythm sparkline.
    const int ry0 = gy0 + 122;
    tkt_draw_line_fit(fb, ix0, ry0 + 10, 17, 260, "近 21 日阅读节律", ALIGN_LEFT, 6, 15, false);
    char prog_lbl[32];
    snprintf(prog_lbl, sizeof(prog_lbl), "%s %s", ui_tr("进度"), pct);
    tkt_draw_line_fit(fb, ix1, ry0 + 10, 17, 180, prog_lbl, ALIGN_RIGHT, 4, 15, true);
    tkt_rhythm_bars(fb, ix0, ry0 + 26, iw, 52, d->recent_days + 9, 21, d->has_days);

    char foot[64];
    if (d->has_date) snprintf(foot, sizeof(foot), "SOUVENIR SHEET  ·  %s  ·  mogo", d->date_str);
    else snprintf(foot, sizeof(foot), "SOUVENIR SHEET  ·  mogo");
    tkt_draw_line_fit(fb, TKT_W / 2, y0 + h - 38, 15, iw, foot, ALIGN_CENTER, 6, 15, false);
}

/* ============================================================================
 * 2. 邮票 C · 手撕联票 (Se-Tenant Stamp + Attached Reading Stub)
 * ============================================================================ */
static void draw_stamp_stub(mogo_canvas_t *fb, const book_ticket_data_t *d) {
    const int x0 = 54, y0 = 78, w = 576, h = 1052;
    const int tear_rel = 690, tear_y = y0 + tear_rel;
    tkt_perforated_paper(fb, x0, y0, w, h, 34, 10, 0xff, 0x10, true, tear_rel);

    const int ix0 = x0 + 34, ix1 = x0 + w - 34;
    const int hy0 = y0 + 34;

    char pct[16], ch_short[24], chap[48];
    tkt_fmt_pct(d, pct, sizeof(pct));
    tkt_fmt_chapter_short(d, ch_short, sizeof(ch_short));
    tkt_fmt_chapter(d, chap, sizeof(chap));

    // 主票左上高反差黑块面值 / High-contrast black denomination square.
    tkt_fill_rect(fb, ix0 + 8, hy0, 124, 76, 0x10);
    tkt_draw_line_fit(fb, ix0 + 70, hy0 + 28, 36, 114, pct, ALIGN_CENTER, 15, 1, true);
    tkt_draw_line_fit(fb, ix0 + 70, hy0 + 60, 15, 114, ch_short, ALIGN_CENTER, 12, 1, false);

    tkt_draw_line_fit(fb, ix0 + 148, hy0 + 24, 22, 230, "mogo  ·  主票", ALIGN_LEFT, 1, 15, true);
    char meta[48];
    if (d->has_date) snprintf(meta, sizeof(meta), "MAIN STAMP · %s", d->date_str);
    else snprintf(meta, sizeof(meta), "MAIN STAMP");
    tkt_draw_line_fit(fb, ix0 + 148, hy0 + 54, 14, 240, meta, ALIGN_LEFT, 6, 15, false);

    // 右上轻盈波浪邮戳 / Wavy cancel lines across top-right header.
    for (int wi = 0; wi < 4; ++wi) {
        int wy = hy0 + 16 + wi * 14;
        int px0 = ix1 - 94, py0 = wy + (int)(sinf((float)wi * 0.2f) * 3.5f);
        for (int t = 4; t <= 92; t += 4) {
            int px1 = ix1 - 94 + t;
            int py1 = wy + (int)(sinf((float)t * 0.16f + (float)wi * 0.2f) * 3.5f);
            tkt_line_thick(fb, px0, py0, px1, py1, 2, 0x30);
            px0 = px1;
            py0 = py1;
        }
    }

    // 宽幅装裱封面主画窗 / Wide unobstructed gallery cover window.
    const int cov_x = ix0 + 8, cov_y = hy0 + 92, cov_w = ix1 - ix0 - 16, cov_h = 456;
    tkt_cover_box(fb, (mogo_rect_t){cov_x, cov_y, cov_w, cov_h}, d, 0, 2, false, true);

    const int ty = cov_y + cov_h + 44;
    char author_line[160];
    tkt_fmt_author_line(d, author_line, sizeof(author_line));
    tkt_draw_line_fit(fb, cov_x, ty, 40, author_line[0] ? cov_w - 150 : cov_w,
                      d->title, ALIGN_LEFT, 1, 15, true);
    if (author_line[0]) {
        tkt_draw_line_fit(fb, cov_x + cov_w, ty + 6, 22, 145, author_line, ALIGN_RIGHT, 4, 15, false);
    }

    // 中央水平手撕圆点线 / Horizontal perforation tear dots.
    for (int dx = x0 + 26; dx < x0 + w - 26; dx += 16) epd_fill_circle(dx, tear_y, 3, 0x60, fb);

    // 副票区 / Lower attached reading stub.
    const int sy0 = tear_y + 28;
    const int split_x = ix1 - 144;
    const int lw = split_x - ix0 - 24;

    tkt_draw_line_fit(fb, ix0 + 8, sy0 + 10, 18, lw, "副票 · 阅读摘记", ALIGN_LEFT, 6, 15, true);
    char quote[BOOK_EXCERPT_CAP + 12];
    tkt_fmt_quote(d, quote, sizeof(quote));
    if (quote[0]) {
        tkt_draw_wrapped(fb, ix0 + 8, sy0 + 28, lw, 22, 34, 2, quote, ALIGN_LEFT, 1, 15, false);
    }
    tkt_progress_bar(fb, ix0 + 8, sy0 + 114, lw, 8, d->pct, d->has_progress, 0xc0, 0x10, false);

    char today_l[96], total_l[96];
    tkt_fmt_today_labeled(d, today_l, sizeof(today_l));
    tkt_fmt_total_labeled(d, total_l, sizeof(total_l));
    tkt_draw_line_fit(fb, ix0 + 8, sy0 + 148, 21, lw, today_l, ALIGN_LEFT, 1, 15, false);
    tkt_draw_line_fit(fb, ix0 + 8, sy0 + 184, 21, lw, total_l, ALIGN_LEFT, 4, 15, false);
    tkt_draw_line_fit(fb, ix0 + 8, sy0 + 230, 17, lw, "mogo READING STUB  ·  撕下留存", ALIGN_LEFT, 7, 15, false);

    // 副票竖向虚线 / Vertical dashed divider.
    for (int yy = sy0 + 4; yy < y0 + h - 38; yy += 12) tkt_vline(fb, split_x, yy, 6, 1, 0x90);

    // 副票右侧 DataMatrix 二维码 / Real DataMatrix code on stub right.
    const int dm_x = split_x + 20;
    char dm_payload[48];
    snprintf(dm_payload, sizeof(dm_payload), "MOGO:%u%%:C%u:%s",
             d->has_progress ? d->pct : 0u, d->has_progress ? d->chapter : 0u,
             d->has_date ? d->date_compact : "0");
    ui_draw_datamatrix(fb, (mogo_rect_t){dm_x, sy0 + 4, 112, 112}, dm_payload);
    tkt_draw_line_fit(fb, dm_x + 56, sy0 + 150, 34, 120, pct, ALIGN_CENTER, 1, 15, true);
    tkt_draw_line_fit(fb, dm_x + 56, sy0 + 190, 20, 120, chap, ALIGN_CENTER, 4, 15, false);
    tkt_draw_line_fit(fb, dm_x + 56, sy0 + 226, 16, 120, "STUB", ALIGN_CENTER, 7, 15, false);
}

/* ============================================================================
 * 3. 信封 B · 火漆信封（用户精简短款：无底部冗余统计行，居中 584×884）
 * ============================================================================ */
static void draw_envelope_wax(mogo_canvas_t *fb, const book_ticket_data_t *d) {
    const int x0 = 50, y0 = 158, w = 584, h = 884;
    const int apex_x = TKT_W / 2, apex_y = y0 + 272;

    tkt_shadow_rect(fb, x0, y0, w, h, 7, 10, 8, 108);
    tkt_fill_rect(fb, x0, y0, w, h, 0xff);
    tkt_stroke_rect(fb, x0, y0, w, h, 2, 0x10);

    // 底角克制折缝（避开书摘区）/ Subtle short bottom-corner fold seams clear of excerpt.
    tkt_line_thick(fb, x0 + 2, y0 + h - 2, x0 + 116, y0 + h - 102, 2, 0xd0);
    tkt_line_thick(fb, x0 + w - 2, y0 + h - 2, x0 + w - 116, y0 + h - 102, 2, 0xd0);

    // V 形上折封柔和投影 / Soft cast shadow beneath triangular V-flap.
    for (int x = x0 + 2; x < x0 + w - 2; ++x) {
        int dist = abs(x - apex_x);
        int half_w = w / 2;
        int edge_y = apex_y - (dist * (apex_y - y0)) / half_w;
        for (int s = 1; s <= 12; ++s) {
            int sy = edge_y + s;
            if (sy >= y0 + h - 2) break;
            int a = 96 * (13 - s) * (13 - s) / 169;
            tkt_darken_px(fb, x, sy, 256 - a);
        }
    }

    // 三角折封白纸面与双折边 / Clean upper V-flap & inner blind-deboss line.
    tkt_line_thick(fb, x0, y0, apex_x - 24, apex_y - 8, 2, 0x20);
    tkt_line_thick(fb, apex_x - 24, apex_y - 8, apex_x, apex_y, 2, 0x20);
    tkt_line_thick(fb, apex_x, apex_y, apex_x + 24, apex_y - 8, 2, 0x20);
    tkt_line_thick(fb, apex_x + 24, apex_y - 8, x0 + w, y0, 2, 0x20);
    tkt_line_thick(fb, x0 + 26, y0 + 12, apex_x, apex_y - 22, 1, 0xb0);
    tkt_line_thick(fb, apex_x, apex_y - 22, x0 + w - 26, y0 + 12, 1, 0xb0);
    tkt_stroke_rect(fb, x0, y0, w, h, 2, 0x10);

    // 上折封居中标题与日期 / Upper flap title & date.
    tkt_draw_line_fit(fb, apex_x, y0 + 60, 24, 340, "mogo  ·  阅读来信", ALIGN_CENTER, 1, 15, true);
    if (d->has_date) {
        tkt_draw_line_fit(fb, apex_x, y0 + 96, 18, 220, d->date_str, ALIGN_CENTER, 6, 15, false);
    }

    // 封口尖端有机火漆印章 / Organic wax seal at the V-flap apex.
    char pct[16], chap[48];
    tkt_fmt_pct(d, pct, sizeof(pct));
    tkt_fmt_chapter(d, chap, sizeof(chap));
    tkt_wax_seal(fb, apex_x, apex_y, 60, pct);

    // 下方左装裱封面 + 右精排阅读卡 / Left matted cover + right editorial book info.
    const int ix0 = x0 + 44, ix1 = x0 + w - 44;
    const int by0 = apex_y + 88, cw = 192, ch = 262;
    tkt_cover_box(fb, (mogo_rect_t){ix0, by0, cw, ch}, d, 6, 2, true, false);

    const int rx = ix0 + cw + 34, rw = ix1 - rx;
    ui_draw_round_rect_raw(fb, (mogo_rect_t){rx, by0 + 2, 108, 34}, 4, 0x10);
    tkt_draw_line_fit(fb, rx + 54, by0 + 19, 19, 98, chap, ALIGN_CENTER, 1, 15, false);

    int t_lines = tkt_draw_wrapped(fb, rx, by0 + 48, rw, 40, 50, 2, d->title,
                                   ALIGN_LEFT, 1, 15, true);
    char author_line[160];
    tkt_fmt_author_line(d, author_line, sizeof(author_line));
    if (author_line[0]) {
        int ay = by0 + 48 + t_lines * 50 + 18;
        if (ay > by0 + 168) ay = by0 + 168;
        tkt_draw_line_fit(fb, rx, ay, 24, rw, author_line, ALIGN_LEFT, 5, 15, false);
    }

    const int py_b = by0 + 188;
    tkt_progress_bar(fb, rx, py_b, rw, 8, d->pct, d->has_progress, 0xc0, 0x10, false);
    char read_pct[32], today_s[64];
    snprintf(read_pct, sizeof(read_pct), "%s %s", ui_tr("已读"), pct);
    tkt_fmt_today_short(d, today_s, sizeof(today_s));
    tkt_draw_line_fit(fb, rx, py_b + 30, 23, rw, read_pct, ALIGN_LEFT, 1, 15, true);
    tkt_draw_line_fit(fb, rx, py_b + 60, 19, rw, today_s, ALIGN_LEFT, 5, 15, false);

    // 精致虚线分隔 / Dotted correspondence divider.
    const int qy0 = by0 + ch + 40;
    for (int dx = ix0; dx < ix1; dx += 10) tkt_fill_rect(fb, dx, qy0, 4, 2, 0x80);

    // 居中书摘自然收口，无冗余底栏 / Centered literary excerpt closes the envelope cleanly.
    char quote[BOOK_EXCERPT_CAP + 12];
    tkt_fmt_quote(d, quote, sizeof(quote));
    if (quote[0]) {
        tkt_draw_wrapped(fb, ix0 + 8, qy0 + 28, ix1 - ix0 - 16, 26, 44, 2, quote,
                         ALIGN_CENTER, 1, 15, false);
    }
}

/* ============================================================================
 * 4. 横腰封 A · 经典横腰 (Classic Bookstore Bottom Horizontal Obi)
 * ============================================================================ */
static void draw_obi_h_classic(mogo_canvas_t *fb, const book_ticket_data_t *d) {
    const int y0 = 744, y1 = 1134, bh = y1 - y0;
    tkt_obi_band(fb, 0, y0, TKT_W, bh, true, 0xff);
    tkt_hline(fb, 0, y0, TKT_W, 2, 0x10);
    tkt_hline(fb, 0, y1 - 2, TKT_W, 2, 0x10);

    // 左侧纯黑撞色柱 / Left solid-black editorial pillar.
    const int pw = 166;
    tkt_fill_rect(fb, 0, y0, pw, bh, 0x10);
    tkt_vline(fb, 16, y0 + 20, bh - 40, 1, 0x40);

    char pct[16], chap[48];
    tkt_fmt_pct(d, pct, sizeof(pct));
    tkt_fmt_chapter(d, chap, sizeof(chap));
    tkt_draw_line_fit(fb, pw / 2 + 4, y0 + 82, 52, pw - 20, pct, ALIGN_CENTER, 15, 1, true);
    tkt_hline(fb, 36, y0 + 126, pw - 64, 1, 0x60);
    tkt_draw_line_fit(fb, pw / 2 + 4, y0 + 156, 23, pw - 20, chap, ALIGN_CENTER, 14, 1, false);
    tkt_draw_line_fit(fb, pw / 2 + 4, y0 + 194, 18, pw - 20, "已读进度", ALIGN_CENTER, 9, 1, false);

    // 竖向微进度条 / Miniature vertical progress indicator inside pillar.
    tkt_fill_rect(fb, pw / 2 + 1, y0 + 226, 6, 76, 0x40);
    if (d->has_progress) {
        int fh = (int)(76u * (d->pct > 100u ? 100u : d->pct) / 100u);
        if (fh > 0) tkt_fill_rect(fb, pw / 2 + 1, y0 + 302 - fh, 6, fh, 0xff);
    }
    tkt_draw_line_fit(fb, pw / 2 + 4, y1 - 40, 22, pw - 24, "mogo", ALIGN_CENTER, 14, 1, true);

    // 右侧白底实体书腰文案区 / Right white bookstore copy area.
    const int rx0 = pw + 32, rx1 = TKT_W - 34, rw = rx1 - rx0;
    tkt_draw_line_fit(fb, rx0, y0 + 34, 18, 280, "正在阅读  ·  READING OBI", ALIGN_LEFT, 6, 15, false);
    if (d->has_date) tkt_draw_line_fit(fb, rx1, y0 + 34, 17, 150, d->date_str, ALIGN_RIGHT, 6, 15, false);
    tkt_hline(fb, rx0, y0 + 56, rw, 1, 0x10);

    char quote[BOOK_EXCERPT_CAP + 12];
    tkt_fmt_quote(d, quote, sizeof(quote));
    if (quote[0]) {
        tkt_draw_wrapped(fb, rx0, y0 + 72, rw, 29, 44, 3, quote, ALIGN_LEFT, 1, 15, true);
    }

    const int my = y0 + 226;
    tkt_hline(fb, rx0, my, rw, 1, 0xa0);
    char author_line[160];
    tkt_fmt_author_line(d, author_line, sizeof(author_line));
    tkt_draw_line_fit(fb, rx0, my + 34, 34, author_line[0] ? rw - 144 : rw,
                      d->title, ALIGN_LEFT, 1, 15, true);
    if (author_line[0]) {
        tkt_draw_line_fit(fb, rx1, my + 36, 22, 138, author_line, ALIGN_RIGHT, 4, 15, false);
    }

    char today_s[64], total_c[64], total_s[80];
    tkt_fmt_today_short(d, today_s, sizeof(today_s));
    tkt_fmt_total_compact(d, total_c, sizeof(total_c));
    snprintf(total_s, sizeof(total_s), "%s %s", ui_tr("累计"), total_c);
    tkt_draw_line_fit(fb, rx0, my + 84, 20, rw / 2, today_s, ALIGN_LEFT, 3, 15, false);
    tkt_draw_line_fit(fb, rx1, my + 84, 20, rw / 2, total_s, ALIGN_RIGHT, 5, 15, false);

    tkt_progress_bar(fb, pw, y1 - 8, TKT_W - pw, 6, d->pct, d->has_progress, 0xd0, 0x10, false);
    tkt_hline(fb, 0, y1 - 2, TKT_W, 2, 0x10);
}

/* ============================================================================
 * 6. 横腰封 B · 双色横腰 (Mid-Centered Split-Tone Architectural Obi)
 * ============================================================================ */
static void draw_obi_h_center(mogo_canvas_t *fb, const book_ticket_data_t *d) {
    const int y0 = 508, y1 = 892, bh = y1 - y0, hdr_h = 56;
    tkt_obi_band(fb, 0, y0, TKT_W, bh, true, 0xff);

    // 顶黑底白字题头 / Sleek black header ribbon.
    tkt_fill_rect(fb, 0, y0, TKT_W, hdr_h, 0x10);
    char pct[16], chap[48], right_hdr[80];
    tkt_fmt_pct(d, pct, sizeof(pct));
    tkt_fmt_chapter(d, chap, sizeof(chap));
    snprintf(right_hdr, sizeof(right_hdr), "%s %s  ·  %s", ui_tr("已读"), pct, chap);
    tkt_draw_line_fit(fb, 34, y0 + hdr_h / 2, 22, 260, "mogo  ·  阅读腰封", ALIGN_LEFT, 15, 1, true);
    tkt_draw_line_fit(fb, TKT_W - 34, y0 + hdr_h / 2, 22, 320, right_hdr, ALIGN_RIGHT, 15, 1, true);

    tkt_hline(fb, 0, y1 - 2, TKT_W, 2, 0x10);
    tkt_hline(fb, 28, y1 - 10, TKT_W - 56, 1, 0xc0);

    // 左迷你装裱封面 / Left miniature framed cover.
    const int cw = 152, ch = 208, cx = 38, cy = y0 + hdr_h + 36;
    tkt_cover_box(fb, (mogo_rect_t){cx, cy, cw, ch}, d, 5, 2, true, false);

    // 右书名、书摘、进度与统计 / Right editorial column.
    const int rx0 = cx + cw + 34, rx1 = TKT_W - 36, rw = rx1 - rx0;
    char author_line[160];
    tkt_fmt_author_line(d, author_line, sizeof(author_line));
    tkt_draw_line_fit(fb, rx0, cy + 18, 38, author_line[0] ? rw - 125 : rw,
                      d->title, ALIGN_LEFT, 1, 15, true);
    if (author_line[0]) {
        tkt_draw_line_fit(fb, rx1, cy + 22, 21, 120, author_line, ALIGN_RIGHT, 5, 15, false);
    }
    tkt_hline(fb, rx0, cy + 54, rw, 1, 0xa0);

    char quote[BOOK_EXCERPT_CAP + 12];
    tkt_fmt_quote(d, quote, sizeof(quote));
    if (quote[0]) {
        tkt_draw_wrapped(fb, rx0, cy + 66, rw, 23, 34, 2, quote, ALIGN_LEFT, 2, 15, false);
    }

    tkt_progress_bar(fb, rx0, cy + 150, rw, 8, d->pct, d->has_progress, 0xc0, 0x10, false);

    char today_l[96], total_l[96];
    tkt_fmt_today_labeled(d, today_l, sizeof(today_l));
    tkt_fmt_total_labeled(d, total_l, sizeof(total_l));
    tkt_draw_line_fit(fb, rx0, cy + 178, 20, d->has_date ? rw - 110 : rw, today_l, ALIGN_LEFT, 1, 15, false);
    if (d->has_date) tkt_draw_line_fit(fb, rx1, cy + 178, 15, 108, d->date_str, ALIGN_RIGHT, 7, 15, false);
    tkt_draw_line_fit(fb, rx0, cy + 210, 20, rw, total_l, ALIGN_LEFT, 5, 15, false);
}

/* ============================================================================
 * 7. 横腰封 C · 极简横腰 (Minimalist Washi Slim Horizontal Obi)
 * ============================================================================ */
static void draw_obi_h_slim(mogo_canvas_t *fb, const book_ticket_data_t *d) {
    const int y0 = 858, y1 = 1142, bh = y1 - y0;
    tkt_obi_band(fb, 0, y0, TKT_W, bh, true, 0xff);

    // 宣纸双细线 / Japanese washi double hairlines top & bottom.
    tkt_hline(fb, 0, y0, TKT_W, 2, 0x10);
    tkt_hline(fb, 28, y0 + 10, TKT_W - 56, 1, 0x90);
    tkt_hline(fb, 28, y1 - 10, TKT_W - 56, 1, 0x90);
    tkt_hline(fb, 0, y1 - 2, TKT_W, 2, 0x10);

    const int ix0 = 42, ix1 = TKT_W - 42, iw = ix1 - ix0;
    char pct[16], chap[48], sub[192], date_line[48];
    tkt_fmt_pct(d, pct, sizeof(pct));
    tkt_fmt_chapter(d, chap, sizeof(chap));
    if (d->author[0]) snprintf(sub, sizeof(sub), "%s %s  ·  %s", d->author, ui_tr("著"), chap);
    else snprintf(sub, sizeof(sub), "%s", chap);

    tkt_draw_line_fit(fb, ix0, y0 + 50, 40, 390, d->title, ALIGN_LEFT, 1, 15, true);
    tkt_draw_line_fit(fb, ix0, y0 + 92, 21, 390, sub, ALIGN_LEFT, 5, 15, false);

    tkt_draw_line_fit(fb, ix1, y0 + 48, 50, 190, pct, ALIGN_RIGHT, 1, 15, true);
    if (d->has_date) snprintf(date_line, sizeof(date_line), "mogo · %s", d->date_str);
    else snprintf(date_line, sizeof(date_line), "mogo");
    tkt_draw_line_fit(fb, ix1, y0 + 92, 16, 190, date_line, ALIGN_RIGHT, 6, 15, false);

    // 通栏菱形节点进度尺 / Full-width progress hairline with diamond marker.
    tkt_progress_bar(fb, ix0, y0 + 128, iw, 4, d->pct, d->has_progress, 0xc0, 0x10, true);

    const int split_x = TKT_W - 246;
    char quote[BOOK_EXCERPT_CAP + 12];
    tkt_fmt_quote(d, quote, sizeof(quote));
    if (quote[0]) {
        tkt_draw_wrapped(fb, ix0, y0 + 152, split_x - ix0 - 24, 23, 36, 2, quote,
                         ALIGN_LEFT, 2, 15, false);
    }
    tkt_vline(fb, split_x, y0 + 154, y1 - y0 - 184, 1, 0xb0);

    const int sx = split_x + 22, sw = ix1 - sx;
    char today_s[64], total_h[48], turns_s[48];
    tkt_fmt_today_short(d, today_s, sizeof(today_s));
    snprintf(total_h, sizeof(total_h), ui_tr("累计 %llu时%llu分"), d->total_hours, d->total_min);
    snprintf(turns_s, sizeof(turns_s), ui_tr("总翻页 %u 次"), d->total_turns);
    tkt_draw_line_fit(fb, sx, y0 + 166, 20, sw, today_s, ALIGN_LEFT, 1, 15, true);
    tkt_draw_line_fit(fb, sx, y0 + 200, 20, sw, total_h, ALIGN_LEFT, 4, 15, false);
    tkt_draw_line_fit(fb, sx, y0 + 234, 18, sw, turns_s, ALIGN_LEFT, 6, 15, false);
}

/* ============================================================================
 * 8. 竖腰封 A · 题签竖腰 (Classical East-Asian Right Vertical Spine Obi)
 * ============================================================================ */
static void draw_obi_v_classic(mogo_canvas_t *fb, const book_ticket_data_t *d) {
    const int x0 = 420, x1 = 646, bw = x1 - x0, cx = (x0 + x1) / 2;
    tkt_obi_band(fb, x0, 0, bw, TKT_H, false, 0xff);

    tkt_vline(fb, x0, 0, TKT_H, 2, 0x10);
    tkt_vline(fb, x1 - 2, 0, TKT_H, 2, 0x10);
    tkt_stroke_rect(fb, x0 + 12, 34, bw - 24, TKT_H - 68, 2, 0x10);
    tkt_stroke_rect(fb, x0 + 18, 40, bw - 36, TKT_H - 80, 1, 0x90);

    // 顶部双圈进度印章 / Top circular progress emblem.
    const int r_top = 42, cy_top = 102;
    epd_draw_circle(cx, cy_top, r_top, 0x10, fb);
    epd_draw_circle(cx, cy_top, r_top - 1, 0x10, fb);
    epd_draw_circle(cx, cy_top, r_top - 5, 0x80, fb);
    char pct[16], chap[48];
    tkt_fmt_pct(d, pct, sizeof(pct));
    tkt_fmt_chapter(d, chap, sizeof(chap));
    tkt_draw_line_fit(fb, cx, cy_top - 6, 26, 68, pct, ALIGN_CENTER, 1, 15, true);
    tkt_draw_line_fit(fb, cx, cy_top + 20, 15, 60, "已读", ALIGN_CENTER, 5, 15, false);
    tkt_hline(fb, x0 + 30, 162, bw - 60, 1, 0x10);

    // 传统右起三列中文竖排 / Traditional right-to-left vertical typography columns.
    const int col1_x = x1 - 56;
    const int col2_x = cx - 4;
    const int col3_x = x0 + 50;

    int y_t_end = tkt_draw_vertical(fb, col1_x, 192, 824, 46, 66, d->title, false, 1, 15, true);
    if (y_t_end + 34 < 874) tkt_seal_chop(fb, col1_x, y_t_end + 28, 36, "读", true, 0x20, 0xff);

    char v_sub[160], ch_cn[32];
    tkt_fmt_author_line(d, v_sub, sizeof(v_sub));
    tkt_fmt_chapter_cn(d, ch_cn, sizeof(ch_cn));
    int y_a = 220;
    if (v_sub[0]) {
        y_a = tkt_draw_vertical(fb, col2_x, y_a, 540, 25, 37, v_sub, false, 3, 15, false);
        tkt_vline(fb, col2_x, y_a + 12, 32, 1, 0x90);
        y_a += 58;
    }
    tkt_draw_vertical(fb, col2_x, y_a, 868, 23, 34, ch_cn, false, 5, 15, false);

    if (d->excerpt[0]) {
        tkt_draw_vertical(fb, col3_x, 206, 868, 21, 30, d->excerpt, true, 4, 15, false);
    }

    // 底部双横线数据区 / Lower horizontal telemetry ledger.
    const int ly = 900;
    tkt_hline(fb, x0 + 26, ly, bw - 52, 2, 0x10);
    tkt_hline(fb, x0 + 26, ly + 5, bw - 52, 1, 0x80);

    char chap_pct[80], today_s[64], total_h[48], turns_s[48];
    snprintf(chap_pct, sizeof(chap_pct), "%s · %s", chap, pct);
    tkt_fmt_today_short(d, today_s, sizeof(today_s));
    snprintf(total_h, sizeof(total_h), ui_tr("累计 %llu时%llu分"), d->total_hours, d->total_min);
    snprintf(turns_s, sizeof(turns_s), ui_tr("总翻页 %u 次"), d->total_turns);

    tkt_draw_line_fit(fb, cx, ly + 36, 22, bw - 56, chap_pct, ALIGN_CENTER, 1, 15, true);
    tkt_progress_bar(fb, x0 + 34, ly + 62, bw - 68, 7, d->pct, d->has_progress, 0xc0, 0x10, false);
    tkt_draw_line_fit(fb, cx, ly + 100, 20, bw - 52, today_s, ALIGN_CENTER, 1, 15, false);
    tkt_draw_line_fit(fb, cx, ly + 134, 20, bw - 52, total_h, ALIGN_CENTER, 4, 15, false);
    tkt_draw_line_fit(fb, cx, ly + 166, 18, bw - 52, turns_s, ALIGN_CENTER, 5, 15, false);

    tkt_hline(fb, x0 + 48, ly + 194, bw - 96, 1, 0xb0);
    if (d->has_date) tkt_draw_line_fit(fb, cx, ly + 216, 16, bw - 56, d->date_str, ALIGN_CENTER, 6, 15, false);
    tkt_draw_line_fit(fb, cx, ly + 244, 18, bw - 56, "mogo · 书腰", ALIGN_CENTER, 2, 15, true);
}

/* ============================================================================
 * 9. 竖腰封 B · 中轴竖腰 (Centered Architectural Ex-Libris Vertical Ribbon)
 * ============================================================================ */
static void draw_obi_v_center(mogo_canvas_t *fb, const book_ticket_data_t *d) {
    const int bw = 324, x0 = (TKT_W - bw) / 2, x1 = x0 + bw, cx = TKT_W / 2;
    tkt_obi_band(fb, x0, 0, bw, TKT_H, false, 0xff);

    tkt_vline(fb, x0, 0, TKT_H, 2, 0x10);
    tkt_vline(fb, x1 - 2, 0, TKT_H, 2, 0x10);
    tkt_vline(fb, x0 + 10, 0, TKT_H, 1, 0xa0);
    tkt_vline(fb, x1 - 11, 0, TKT_H, 1, 0xa0);

    tkt_draw_line_fit(fb, cx, 52, 22, bw - 44, "mogo  ·  阅读书腰", ALIGN_CENTER, 1, 15, true);
    if (d->has_date) tkt_draw_line_fit(fb, cx, 84, 16, bw - 60, d->date_str, ALIGN_CENTER, 6, 15, false);
    tkt_hline(fb, x0 + 36, 108, cx - 16 - (x0 + 36), 1, 0x80);
    tkt_hline(fb, cx + 16, 108, (x1 - 36) - (cx + 16), 1, 0x80);
    tkt_diamond(fb, cx, 108, 5, 0x10, -1);

    // 居中装裱封面画中画 / Centered matted cover medallion.
    const int cw = 208, ch = 284;
    tkt_cover_box(fb, (mogo_rect_t){cx - cw / 2, 136, cw, ch}, d, 6, 2, true, false);

    const int ty = 452;
    tkt_draw_line_fit(fb, cx, ty + 20, 38, bw - 48, d->title, ALIGN_CENTER, 1, 15, true);
    char author_line[160], chap[48], pct[16];
    tkt_fmt_author_line(d, author_line, sizeof(author_line));
    tkt_fmt_chapter(d, chap, sizeof(chap));
    tkt_fmt_pct(d, pct, sizeof(pct));
    if (author_line[0]) tkt_draw_line_fit(fb, cx, ty + 66, 23, bw - 56, author_line, ALIGN_CENTER, 5, 15, false);

    ui_draw_round_rect_raw(fb, (mogo_rect_t){cx - 58, ty + 94, 116, 32}, 15, 0x10);
    tkt_draw_line_fit(fb, cx, ty + 110, 18, 104, chap, ALIGN_CENTER, 1, 15, false);

    // 居中书摘 / Framed centered excerpt.
    const int qy0 = 612;
    tkt_hline(fb, cx - 32, qy0, 64, 1, 0x90);
    char quote[BOOK_EXCERPT_CAP + 12];
    tkt_fmt_quote(d, quote, sizeof(quote));
    if (quote[0]) {
        tkt_draw_wrapped(fb, x0 + 34, qy0 + 18, bw - 68, 22, 36, 3, quote, ALIGN_CENTER, 2, 15, false);
    }
    tkt_hline(fb, cx - 32, qy0 + 146, 64, 1, 0x90);

    // 大字进度与菱形进度尺 / Sculptural hero percentage + diamond progress bar.
    const int py0 = 788;
    tkt_draw_line_fit(fb, cx, py0 + 26, 52, bw - 60, pct, ALIGN_CENTER, 1, 15, true);
    tkt_progress_bar(fb, x0 + 38, py0 + 74, bw - 76, 8, d->pct, d->has_progress, 0xc0, 0x10, true);

    const int sy = py0 + 108;
    char today_s[64], total_c[64], total_s[80];
    tkt_fmt_today_short(d, today_s, sizeof(today_s));
    tkt_fmt_total_compact(d, total_c, sizeof(total_c));
    snprintf(total_s, sizeof(total_s), "%s %s", ui_tr("累计"), total_c);
    tkt_draw_line_fit(fb, cx, sy, 20, bw - 48, today_s, ALIGN_CENTER, 1, 15, true);
    tkt_draw_line_fit(fb, cx, sy + 34, 19, bw - 48, total_s, ALIGN_CENTER, 5, 15, false);

    // 底部条码与藏书票印记 / Bottom Code128 barcode & Ex Libris imprint.
    const int fy = 1046;
    tkt_hline(fb, x0 + 34, fy, bw - 68, 1, 0xa0);
    char code_txt[16], foot_meta[48];
    if (d->has_date) {
        snprintf(code_txt, sizeof(code_txt), "%02d%02d%02u",
                 d->month, d->mday, d->has_progress ? (d->pct % 100u) : 0u);
    } else {
        snprintf(code_txt, sizeof(code_txt), "%02u%04u",
                 d->has_progress ? (d->pct % 100u) : 0u, d->has_progress ? (d->chapter % 10000u) : 0u);
    }
    ui_draw_code128(fb, (mogo_rect_t){x0 + 35, fy + 24, bw - 70, 46}, code_txt);
    tkt_draw_line_fit(fb, cx, fy + 92, 16, bw - 48, "EX LIBRIS  ·  mogo", ALIGN_CENTER, 4, 15, true);
    snprintf(foot_meta, sizeof(foot_meta), "CH.%02u  /  %s", d->has_progress ? d->chapter : 0u, pct);
    tkt_draw_line_fit(fb, cx, fy + 118, 14, bw - 48, foot_meta, ALIGN_CENTER, 7, 15, false);
}

/* ============================================================================
 * 10. 竖腰封 C · 撞色竖腰 (Contemporary Left Split-Contrast Vertical Obi)
 * ============================================================================ */
static void draw_obi_v_split(mogo_canvas_t *fb, const book_ticket_data_t *d) {
    const int x0 = 42, x1 = 266, bw = x1 - x0, cx = (x0 + x1) / 2;
    const int split_y = 840;
    tkt_obi_band(fb, x0, 0, bw, TKT_H, false, 0xff);

    tkt_vline(fb, x0, 0, TKT_H, 2, 0x10);
    tkt_vline(fb, x1 - 2, 0, TKT_H, 2, 0x10);

    // 上部极简纯白区 / Upper minimalist white zone (y = 0..840).
    tkt_draw_line_fit(fb, x0 + 24, 52, 26, bw - 48, "mogo", ALIGN_LEFT, 1, 15, true);
    if (d->has_date) tkt_draw_line_fit(fb, x0 + 24, 82, 16, bw - 48, d->date_str, ALIGN_LEFT, 6, 15, false);
    tkt_hline(fb, x0 + 24, 102, bw - 48, 2, 0x10);

    // 右内侧竖向进度尺与刻度 / Vertical progress spine + quarter ticks.
    const int bar_x = x1 - 24, bar_y0 = 132, bar_y1 = 796, bar_h = bar_y1 - bar_y0;
    tkt_fill_rect(fb, bar_x, bar_y0, 6, bar_h, 0xc0);
    if (d->has_progress) {
        int fh = (int)((unsigned)bar_h * (d->pct > 100u ? 100u : d->pct) / 100u);
        if (fh > 0) tkt_fill_rect(fb, bar_x, bar_y0, 6, fh, 0x10);
    }
    for (int q = 1; q <= 3; ++q) {
        tkt_hline(fb, bar_x - 6, bar_y0 + bar_h * q / 4, 5, 1, 0x80);
    }

    // 竖排大字书名 + 阳文「墨」章 + 左列竖排作者与书摘 / Vertical title, seal, author & excerpt.
    const int col_title = x0 + 144;
    const int col_sub = x0 + 66;
    int y_t_end = tkt_draw_vertical(fb, col_title, 148, 768, 46, 66, d->title, false, 1, 15, true);
    if (y_t_end + 36 < 824) tkt_seal_chop(fb, col_title, y_t_end + 30, 36, "墨", false, 0x10, 0xff);

    int y_a = 154;
    if (d->author[0]) {
        y_a = tkt_draw_vertical(fb, col_sub, y_a, 340, 25, 36, d->author, false, 3, 15, true);
        tkt_vline(fb, col_sub, y_a + 10, 24, 1, 0x80);
        y_a += 46;
    }
    if (d->excerpt[0]) {
        tkt_draw_vertical(fb, col_sub, y_a, 822, 21, 28, d->excerpt, true, 5, 15, false);
    }

    // 下部纯黑高反差撞色块 / Lower solid-black high-contrast telemetry block (y = 840..1216).
    tkt_fill_rect(fb, x0, split_y, bw, TKT_H - split_y, 0x10);
    char pct[16], chap[48], today_s[64], total_h[48], turns_s[48];
    tkt_fmt_pct(d, pct, sizeof(pct));
    tkt_fmt_chapter(d, chap, sizeof(chap));
    tkt_fmt_today_short(d, today_s, sizeof(today_s));
    snprintf(total_h, sizeof(total_h), ui_tr("累计 %llu时%llu分"), d->total_hours, d->total_min);
    snprintf(turns_s, sizeof(turns_s), ui_tr("翻页 %u 次"), d->total_turns);

    tkt_draw_line_fit(fb, cx, split_y + 72, 58, bw - 32, pct, ALIGN_CENTER, 15, 1, true);
    tkt_draw_line_fit(fb, cx, split_y + 132, 24, bw - 32, chap, ALIGN_CENTER, 14, 1, false);
    tkt_hline(fb, x0 + 30, split_y + 168, bw - 60, 1, 0x60);

    tkt_draw_line_fit(fb, cx, split_y + 204, 20, bw - 28, today_s, ALIGN_CENTER, 15, 1, false);
    tkt_draw_line_fit(fb, cx, split_y + 240, 20, bw - 28, total_h, ALIGN_CENTER, 12, 1, false);
    tkt_draw_line_fit(fb, cx, split_y + 274, 19, bw - 28, turns_s, ALIGN_CENTER, 10, 1, false);
    tkt_draw_line_fit(fb, cx, TKT_H - 46, 16, bw - 32, "mogo · OBI", ALIGN_CENTER, 9, 1, false);
}

void book_ticket_style_draw(mogo_canvas_t *fb, uint8_t style, const book_ticket_data_t *data, bool english) {
    s_tkt_english = english;
    if (!fb || !data) return;
    switch (style) {
        case TICKET_STYLE_STAMP_CLASSIC:   draw_stamp_classic(fb, data); break;
        case TICKET_STYLE_STAMP_SHEET:     draw_stamp_sheet(fb, data); break;
        case TICKET_STYLE_STAMP_STUB:      draw_stamp_stub(fb, data); break;
        case TICKET_STYLE_ENVELOPE_WAX:    draw_envelope_wax(fb, data); break;
        case TICKET_STYLE_OBI_H_CLASSIC:   draw_obi_h_classic(fb, data); break;
        case TICKET_STYLE_OBI_H_CENTER:    draw_obi_h_center(fb, data); break;
        case TICKET_STYLE_OBI_H_SLIM:      draw_obi_h_slim(fb, data); break;
        case TICKET_STYLE_OBI_V_CLASSIC:   draw_obi_v_classic(fb, data); break;
        case TICKET_STYLE_OBI_V_CENTER:    draw_obi_v_center(fb, data); break;
        case TICKET_STYLE_OBI_V_SPLIT:     draw_obi_v_split(fb, data); break;
        default:                               draw_stamp_classic(fb, data); break;
    }
}
