/*
 * SPDX-FileCopyrightText: 2026 chopper1026
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * 中文：四个主页面共用的顶部二十四节气主题背景缓存与前景护边合成实现。
 * English: Shared 24-solar-term header background cache and foreground-halo compositor implementation.
 */
#include "theme_draw.h"
#include "image_tone.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef struct { int x,y,width,height; } header_rect_t;
#define UI_HEADER_BG_WIDTH 684
#define UI_HEADER_BG_HEIGHT 200
#define UI_HEADER_BG_ACTIVE_HEIGHT 200
#define UI_HEADER_BG_FADE_HOME_PX 64
#define UI_HEADER_BG_FADE_OTHER_PX 40
#define UI_HEADER_BG_MAX_RECTS 8

/// 需要保持内部纯白、不被背景透入的前景保护几何（如首页圆形头像、连续阅读空心书脊）。
/// Extra foreground protection geometry kept clean of background art (e.g. Home avatar circle and streak spines).
typedef struct {
    bool has_circle;
    int circle_cx;
    int circle_cy;
    int circle_r;
    unsigned rect_count;
    header_rect_t rects[UI_HEADER_BG_MAX_RECTS];
} ui_header_bg_protect_t;
#define PACKED_ROW_BYTES (UI_HEADER_BG_WIDTH / 2)
#define PACKED_BYTES (PACKED_ROW_BYTES * UI_HEADER_BG_HEIGHT)
#define WORK_PLANE_BYTES (UI_HEADER_BG_WIDTH * UI_HEADER_BG_ACTIVE_HEIGHT)
#define REGION_BIT_BYTES ((WORK_PLANE_BYTES + 7) / 8)

static inline uint8_t packed_get(const uint8_t *buf, int stride, int x, int y) {
    uint8_t b = buf[y * stride + (x >> 1)];
    return (x & 1) ? (uint8_t)(b & 0x0Fu) : (uint8_t)(b >> 4);
}

// 护圈的输入只有 0/255；逐行取相邻值的 OR 等价于半径 1 的二值膨胀。
// Halo inputs are 0/255; OR over neighbors is equivalent to radius-one binary dilation.
static void dilate_h(const uint8_t *src, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; ++y, src += w, dst += w) {
        if (w == 1) {
            dst[0] = src[0];
            continue;
        }
        dst[0] = src[0] | src[1];
        for (int x = 1; x < w - 1; ++x) dst[x] = src[x - 1] | src[x] | src[x + 1];
        dst[w - 1] = src[w - 2] | src[w - 1];
    }
}

static const uint8_t blank_mask_row[UI_HEADER_BG_WIDTH] = {0};

static void dilate_v(const uint8_t *src, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; ++y, src += w, dst += w) {
        const uint8_t *above = y > 0 ? src - w : blank_mask_row;
        const uint8_t *below = y + 1 < h ? src + w : blank_mask_row;
        for (int x = 0; x < w; ++x) dst[x] = above[x] | src[x] | below[x];
    }
}

static void box_blur_h(const uint8_t *src, uint8_t *dst, int w, int h) {
    for (int y = 0; y < h; ++y, src += w, dst += w) {
        int sum = src[0];
        if (w > 1) sum += src[1];
        if (w > 2) sum += src[2];
        for (int x = 0; x < w; ++x) {
            dst[x] = (uint8_t)((sum + 2) / 5);
            if (x >= 2) sum -= src[x - 2];
            if (x + 3 < w) sum += src[x + 3];
        }
    }
}

static void box_blur_v(const uint8_t *src, uint8_t *dst, int w, int h) {
    // 逐行访问 PSRAM，裁剪区域外仍按零样本参与原来的五点平均。
    // Walk PSRAM by row; samples outside the crop remain zero in the original five-tap average.
    for (int y = 0; y < h; ++y, src += w, dst += w) {
        const uint8_t *a = y >= 2 ? src - 2 * w : blank_mask_row;
        const uint8_t *b = y >= 1 ? src - w : blank_mask_row;
        const uint8_t *d = y + 1 < h ? src + w : blank_mask_row;
        const uint8_t *e = y + 2 < h ? src + 2 * w : blank_mask_row;
        for (int x = 0; x < w; ++x) dst[x] = (uint8_t)((a[x] + b[x] + src[x] + d[x] + e[x] + 2) / 5);
    }
}

static bool clip_area(header_rect_t area, int max_w, int max_h, int *x0, int *y0, int *w, int *h) {
    int left = area.x < 0 ? 0 : area.x;
    int top = area.y < 0 ? 0 : area.y;
    int right = area.x + area.width;
    int bottom = area.y + area.height;
    if (right > max_w) right = max_w;
    if (bottom > max_h) bottom = max_h;
    if (right <= left || bottom <= top) return false;
    *x0 = left;
    *y0 = top;
    *w = right - left;
    *h = bottom - top;
    return true;
}

static void mark_extra_protection(uint8_t *seed, int x0, int y0, int w, int h,
                                  const ui_header_bg_protect_t *protect) {
    if (!protect) return;
    if (protect->has_circle && protect->circle_r > 0) {
        int r2 = protect->circle_r * protect->circle_r;
        int min_y = protect->circle_cy - protect->circle_r;
        int max_y = protect->circle_cy + protect->circle_r;
        int min_x = protect->circle_cx - protect->circle_r;
        int max_x = protect->circle_cx + protect->circle_r;
        if (min_y < y0) min_y = y0;
        if (max_y >= y0 + h) max_y = y0 + h - 1;
        if (min_x < x0) min_x = x0;
        if (max_x >= x0 + w) max_x = x0 + w - 1;
        for (int y = min_y; y <= max_y; ++y) {
            int dy = y - protect->circle_cy;
            int dy2 = dy * dy;
            uint8_t *row = seed + (y - y0) * w;
            for (int x = min_x; x <= max_x; ++x) {
                int dx = x - protect->circle_cx;
                if (dx * dx + dy2 < r2) row[x - x0] = 255u;
            }
        }
    }
    unsigned nrects = protect->rect_count;
    if (nrects > UI_HEADER_BG_MAX_RECTS) nrects = UI_HEADER_BG_MAX_RECTS;
    for (unsigned i = 0; i < nrects; ++i) {
        int rx0, ry0, rw, rh;
        if (!clip_area(protect->rects[i], x0 + w, y0 + h, &rx0, &ry0, &rw, &rh)) continue;
        if (rx0 < x0) { rw -= (x0 - rx0); rx0 = x0; }
        if (ry0 < y0) { rh -= (y0 - ry0); ry0 = y0; }
        if (rw <= 0 || rh <= 0) continue;
        for (int y = ry0; y < ry0 + rh; ++y) {
            memset(seed + (y - y0) * w + (rx0 - x0), 255, (size_t)rw);
        }
    }
}

static void compute_halo(uint8_t *work_a, uint8_t *work_b, uint8_t *region_bits, int w, int h) {
    // 1. 3x3 膨胀得到贴边护圈 region 并记录到位图。/ 3x3 dilation for tight foreground guard region.
    dilate_h(work_a, work_b, w, h);
    dilate_v(work_b, work_a, w, h);

    size_t count = (size_t)w * (size_t)h;
    // 每组直接写一次，尾组不越过工作缓冲。/ Write each mask byte once without reading beyond the final group.
    size_t i = 0;
    for (; i + 8 <= count; i += 8) {
        const uint8_t *p = work_a + i;
        region_bits[i >> 3] = (uint8_t)((p[0] & 1u) | ((p[1] & 1u) << 1) |
            ((p[2] & 1u) << 2) | ((p[3] & 1u) << 3) | ((p[4] & 1u) << 4) |
            ((p[5] & 1u) << 5) | ((p[6] & 1u) << 6) | (p[7] & 128u));
    }
    if (i < count) {
        uint8_t tail = 0;
        for (size_t j = i; j < count; ++j) tail |= (uint8_t)((work_a[j] & 1u) << (j - i));
        region_bits[i >> 3] = tail;
    }

    // 2. 适度外扩 1px + 两次盒式模糊（r=2,2，总护边半径约 6px）：保证深色底图上前景字依然清晰，
    // 同时避免旧版 12px 宽白雾把文字旁边的细笔（如 100% 旁的蜻蜓、进度条旁的荷叶）冲淡抹白。
    // Modest 1px extra dilation + two separable box blurs (r=2,2; ~6px total radius): keeps foreground text
    // sharp over dark scenes without the old 12px white fog washing out nearby fine ink details.
    dilate_h(work_a, work_b, w, h);
    dilate_v(work_b, work_a, w, h);
    box_blur_h(work_a, work_b, w, h);
    box_blur_v(work_b, work_a, w, h);
    box_blur_h(work_a, work_b, w, h);
    box_blur_v(work_b, work_a, w, h);
}

void theme_pack_gray8(const uint8_t *gray, int width, int height, uint8_t *packed) {
    if (!gray || !packed || width <= 0 || height <= 0) return;
    int stride = (width + 1) / 2;
    for (int y = 0; y < height; ++y) {
        uint8_t *dst = packed + (size_t)y * (size_t)stride;
        if (y >= UI_HEADER_BG_ACTIVE_HEIGHT) {
            memset(dst, 0xFF, (size_t)stride);
            continue;
        }
        const uint8_t *src = gray + (size_t)y * (size_t)width;
        for (int x = 0; x < width; x += 2) {
            // 与锁屏/关机壁纸一致：先经 浅灰层次补偿曲线再做 4x4 有序抖动，避免实屏浅灰发淡。
            // Match standby/shutdown wallpaper calibration: apply tone curve + 4x4 Bayer dither before 4-bit packing.
            uint8_t hi = (uint8_t)(ui_image_dither_gray(ui_image_wallpaper_tone(src[x]), x, y) >> 4);
            uint8_t lo = x + 1 < width
                             ? (uint8_t)(ui_image_dither_gray(ui_image_wallpaper_tone(src[x + 1]), x + 1, y) >> 4)
                             : 15u;
            dst[x >> 1] = (uint8_t)((hi << 4) | lo);
        }
    }
}

static uint16_t row_fade_strength(int py, int fade_bottom_y, int fade_px) {
    if (fade_px <= 0 || fade_bottom_y <= 0) return 256u;
    int start_y = fade_bottom_y - fade_px;
    if (py < start_y) return 256u;
    if (py >= fade_bottom_y) return 0u;
    double t = (double)(py - start_y) / (double)fade_px;
    double c = 0.5 * (1.0 + cos(M_PI * t));
    if (fade_px >= 48) c = pow(c, 1.25);
    int s = (int)(c * 256.0 + 0.5);
    if (s < 0) s = 0;
    if (s > 256) s = 256;
    return (uint16_t)s;
}

static inline uint8_t apply_fade_nib(uint8_t bg_nib, uint16_t strength, int px, int py) {
    if (bg_nib >= 15u || strength == 0u) return 15u;
    if (strength >= 256u) return bg_nib;
    static const uint8_t bayer4[4][4] = {
        { 0,  8,  2, 10},
        {12,  4, 14,  6},
        { 3, 11,  1,  9},
        {15,  7, 13,  5},
    };
    unsigned ink = 15u - bg_nib;
    unsigned scaled = ink * (unsigned)strength;
    // 尾部极淡处锁白，避免底缘零星散点。/ Lock tail mist to paper white to prevent isolated bottom dots.
    if (scaled < 48u) return 15u;
    unsigned thr = (unsigned)bayer4[py & 3][px & 3] * 16u + 8u;
    unsigned faded_ink = (scaled + thr) >> 8;
    if (faded_ink > ink) faded_ink = ink;
    return (uint8_t)(15u - faded_ink);
}

typedef struct {
    int origin, dx, dy;
    unsigned nibble_xor;
} header_fb_layout_t;

static void composite_fade(uint8_t *fb, int width, int height, header_fb_layout_t layout,
                           const uint8_t *bg_packed, header_rect_t area, const ui_header_bg_protect_t *protect,
                           int fade_bottom_y, int fade_px,
                           uint8_t *work_a, uint8_t *work_b, uint8_t *region_bits) {
    if (!fb || !bg_packed || !work_a || !work_b || !region_bits || width <= 0 || height <= 0) return;
    int limit_w = width < UI_HEADER_BG_WIDTH ? width : UI_HEADER_BG_WIDTH;
    int limit_h = height < UI_HEADER_BG_ACTIVE_HEIGHT ? height : UI_HEADER_BG_ACTIVE_HEIGHT;
    if (fade_bottom_y > 0 && fade_bottom_y < limit_h) limit_h = fade_bottom_y;
    int x0, y0, w, h;
    if (!clip_area(area, limit_w, limit_h, &x0, &y0, &w, &h)) return;

    const int origin = layout.origin + x0 * layout.dx + y0 * layout.dy;
    for (int y = 0; y < h; ++y) {
        uint8_t *row = work_a + y * w;
        int pixel = origin + y * layout.dy;
        for (int x = 0; x < w; ++x, pixel += layout.dx) {
            unsigned shift = (((unsigned)pixel & 1u) ^ layout.nibble_xor) * 4u;
            row[x] = ((fb[pixel >> 1] >> shift) & 15u) == 15u ? 0u : 255u;
        }
    }
    mark_extra_protection(work_a, x0, y0, w, h, protect);
    compute_halo(work_a, work_b, region_bits, w, h);

    for (int y = 0; y < h; ++y) {
        int py = y0 + y;
        uint16_t strength = row_fade_strength(py, fade_bottom_y, fade_px);
        if (strength == 0u) continue;
        const uint8_t *bg_row = bg_packed + py * PACKED_ROW_BYTES;
        uint8_t fade[4][16];
        if (strength < 256u) {
            for (int phase = 0; phase < 4; ++phase)
                for (unsigned nib = 0; nib < 16; ++nib)
                    fade[phase][nib] = apply_fade_nib((uint8_t)nib, strength, phase, py);
        }
        size_t idx = (size_t)y * (size_t)w;
        int pixel = origin + y * layout.dy;
        for (int px = x0; px < x0 + w; ++px, ++idx, pixel += layout.dx) {
            if (region_bits[idx >> 3] & (uint8_t)(1u << (idx & 7u))) continue;
            uint8_t bg = packed_get(bg_row, PACKED_ROW_BYTES, px, 0);
            if (strength < 256u) bg = fade[px & 3][bg];
            if (bg == 15u) continue;
            unsigned ink = ((15u - bg) * (255u - work_a[idx]) + 127u) / 255u;
            // 护圈包含全部非白前景，剩余像素原为 15，清位即得到 15 - ink。
            // All nonwhite foreground is guarded, so clearing bits on paper white yields 15 - ink.
            unsigned shift = (((unsigned)pixel & 1u) ^ layout.nibble_xor) * 4u;
            fb[pixel >> 1] &= (uint8_t)~(ink << shift);
        }
    }
}

#include "mogo_memory.h"
#include "streak_layout.h"
void theme_header(mogo_canvas_t *c,const uint8_t *art,int bottom,bool home,int spine_x) {
    if (!c || !c->bits || c->rotation || !art || bottom<=0 || bottom>UI_HEADER_BG_HEIGHT) return;
    size_t n=MOGO_WIDTH*bottom;
    uint8_t *tmp=mogo_alloc(n*2+(n+7)/8);
    if (!tmp) return;
    ui_header_bg_protect_t keep={.has_circle=home,.circle_cx=618,.circle_cy=118,.circle_r=30};
    if (home && spine_x>0) {
        for (int i=0;i<7;i++) {
            mogo_rect_t r=streak_spine(spine_x,i);
            keep.rects[keep.rect_count++]=(header_rect_t){r.x,r.y,r.w,r.h};
            spine_x+=r.w;
        }
    }
    composite_fade(c->bits,MOGO_WIDTH,MOGO_HEIGHT,(header_fb_layout_t){0,MOGO_HEIGHT,1,0},
                   art,(header_rect_t){0,0,MOGO_WIDTH,bottom},&keep,bottom,
                   home?UI_HEADER_BG_FADE_HOME_PX:UI_HEADER_BG_FADE_OTHER_PX,tmp,tmp+n,tmp+n*2);
    mogo_free(tmp);
    int end=c->dirty.y+c->dirty.h;
    c->dirty=(mogo_rect_t){0,0,MOGO_WIDTH,end>bottom?end:bottom};
}

void theme_preview(mogo_canvas_t *c,const uint8_t *art,int height,mogo_rect_t dest) {
    if (!art || height<=0 || height>UI_HEADER_BG_HEIGHT || dest.w<=0 || dest.h<=0) return;
    for (int y=0;y<dest.h;y++) for (int x=0;x<dest.w;x++)
        mogo_pixel(c,dest.x+x,dest.y+y,packed_get(art,PACKED_ROW_BYTES,
                   x*MOGO_WIDTH/dest.w,y*height/dest.h));
}

static bool point_in_rounded_rect(int dx, int dy, int w, int h, int r) {
    if (r <= 0) return true;
    int cx = -1, cy = -1;
    if (dx < r) cx = r;
    else if (dx >= w - r) cx = w - 1 - r;
    if (dy < r) cy = r;
    else if (dy >= h - r) cy = h - 1 - r;
    if (cx < 0 || cy < 0) return true;
    int ox = dx - cx, oy = dy - cy;
    return ox * ox + oy * oy <= r * r;
}

bool theme_live_preview(mogo_canvas_t *fb, const uint8_t *s_pixels, mogo_rect_t dest, int radius, int fade_px) {
    if (!fb || !s_pixels || dest.w <= 0 || dest.h <= 0) return false;
    if (radius * 2 > dest.w) radius = dest.w / 2;
    if (radius * 2 > dest.h) radius = dest.h / 2;
    for (int dy = 0; dy < dest.h; ++dy) {
        int py = dest.y + dy;
        if (py < 0 || py >= MOGO_HEIGHT) continue;
        int sy0 = (dy * UI_HEADER_BG_HEIGHT) / dest.h;
        int sy1 = sy0 + 1 < UI_HEADER_BG_HEIGHT ? sy0 + 1 : sy0;
        uint16_t strength = row_fade_strength(dy, dest.h, fade_px);
        for (int dx = 0; dx < dest.w; ++dx) {
            if (!point_in_rounded_rect(dx, dy, dest.w, dest.h, radius)) continue;
            int px = dest.x + dx;
            if (px < 0 || px >= MOGO_WIDTH) continue;
            int sx0 = (dx * UI_HEADER_BG_WIDTH) / dest.w;
            int sx1 = sx0 + 1 < UI_HEADER_BG_WIDTH ? sx0 + 1 : sx0;
            unsigned avg = (unsigned)packed_get(s_pixels, PACKED_ROW_BYTES, sx0, sy0) +
                           (unsigned)packed_get(s_pixels, PACKED_ROW_BYTES, sx1, sy0) +
                           (unsigned)packed_get(s_pixels, PACKED_ROW_BYTES, sx0, sy1) +
                           (unsigned)packed_get(s_pixels, PACKED_ROW_BYTES, sx1, sy1);
            uint8_t nib = apply_fade_nib((uint8_t)((avg + 2u) >> 2), strength, px, py);
            mogo_pixel(fb,px,py,nib);
        }
    }
    return true;
}

