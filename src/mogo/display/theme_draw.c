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

static inline uint8_t packed_get(const uint8_t *buf, int stride, int x, int y) {
    uint8_t b = buf[y * stride + (x >> 1)];
    return (x & 1) ? (uint8_t)(b & 0x0Fu) : (uint8_t)(b >> 4);
}

static const uint8_t blank_mask_row[UI_HEADER_BG_WIDTH] = {0};

/* Eight binary pixels per byte, low bit first. Carry the preceding and
 * following columns across byte boundaries, never across row boundaries. */
static void dilate_bits(const uint8_t *src, uint8_t *dst, int w, int h) {
    int stride = (w + 7) / 8;
    unsigned last = 255u >> (stride * 8 - w);
    for (int y = 0; y < h; ++y, src += stride, dst += stride) {
        const uint8_t *a = y ? src - stride : blank_mask_row;
        const uint8_t *b = y + 1 < h ? src + stride : blank_mask_row;
        unsigned prev = 0, cur = a[0] | src[0] | b[0];
        for (int x = 0; x < stride; ++x) {
            unsigned next = x + 1 < stride ? a[x+1] | src[x+1] | b[x+1] : 0;
            dst[x] = (uint8_t)(cur | (cur >> 1) | (cur << 1) | (prev >> 7) | (next << 7));
            prev = cur;
            cur = next;
        }
        dst[stride-1] &= last;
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
    int stride = (w + 7) / 8;
    for (int y = 0; y < h; ++y) {
        const uint8_t *row = work_a + y * w;
        uint8_t *packed = work_b + y * stride;
        int x = 0;
        for (; x + 8 <= w; x += 8) {
            const uint8_t *p = row + x;
            packed[x/8] = (uint8_t)((p[0] & 1u) | (p[1] & 2u) | (p[2] & 4u) | (p[3] & 8u) |
                                     (p[4] & 16u) | (p[5] & 32u) | (p[6] & 64u) | (p[7] & 128u));
        }
        if (x < w) {
            uint8_t tail = 0;
            for (; x < w; ++x) tail |= row[x] & (1u << (x & 7));
            packed[stride-1] = tail;
        }
    }
    dilate_bits(work_b, region_bits, w, h);
    dilate_bits(region_bits, work_b, w, h);

    /* The first five-tap blur is exactly 51 times the number of set bits.
     * Keep the remaining three rounding steps in their original order. */
    static const uint8_t coverage[32] = {
        0,51,51,102,51,102,102,153,51,102,102,153,102,153,153,204,
        51,102,102,153,102,153,153,204,102,153,153,204,153,204,204,255
    };
    for (int y = 0; y < h; ++y) {
        const uint8_t *row = work_b + y * stride;
        uint8_t *out = work_a + y * w;
        for (int i = 0; i < stride; ++i) {
            unsigned window = (i ? row[i-1] >> 6 : 0) | (row[i] << 2) |
                              (i+1 < stride ? row[i+1] << 10 : 0);
            int n = w - 8*i < 8 ? w - 8*i : 8;
            if (!(window & 4095u)) memset(out, 0, n);
            else for (int j = 0; j < n; ++j) out[j] = coverage[(window >> j) & 31u];
            out += n;
        }
    }
    box_blur_v(work_a, work_b, w, h);
    box_blur_h(work_b, work_a, w, h);
    box_blur_v(work_a, work_b, w, h);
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

/* The portrait canvas stores two vertical pixels per byte. Transpose
 * short bands so the PSRAM walk stays contiguous within each column. */
enum { HEADER_BAND = 16 };
static void composite_fade(uint8_t *fb, int width, int height,
                           const uint8_t *bg_packed, header_rect_t area, header_rect_t output, const ui_header_bg_protect_t *protect,
                           int fade_bottom_y, int fade_px,
                           uint8_t *work_a, uint8_t *work_b, uint8_t *region_bits) {
    if (!fb || !bg_packed || !work_a || !work_b || !region_bits || width <= 0 || height <= 0) return;
    int limit_w = width < UI_HEADER_BG_WIDTH ? width : UI_HEADER_BG_WIDTH;
    int limit_h = height < UI_HEADER_BG_ACTIVE_HEIGHT ? height : UI_HEADER_BG_ACTIVE_HEIGHT;
    if (fade_bottom_y > 0 && fade_bottom_y < limit_h) limit_h = fade_bottom_y;
    int x0, y0, w, h;
    if (!clip_area(area, limit_w, limit_h, &x0, &y0, &w, &h)) return;

    for (int top = 0; top < h; top += HEADER_BAND) {
        int end = top + HEADER_BAND < h ? top + HEADER_BAND : h;
        for (int x = 0; x < w; ++x) {
            const uint8_t *col = fb + (x0+x) * (MOGO_HEIGHT/2);
            int y = top;
            if ((y0+y) & 1) {
                work_a[y*w+x] = (col[(y0+y)/2] >> 4) == 15 ? 0 : 255;
                ++y;
            }
            for (; y+1 < end; y += 2) {
                uint8_t v = col[(y0+y)/2];
                work_a[y*w+x] = (v & 15) == 15 ? 0 : 255;
                work_a[(y+1)*w+x] = (v >> 4) == 15 ? 0 : 255;
            }
            if (y < end) work_a[y*w+x] = (col[(y0+y)/2] & 15) == 15 ? 0 : 255;
        }
    }
    mark_extra_protection(work_a, x0, y0, w, h, protect);
    compute_halo(work_a, work_b, region_bits, w, h);

    for (int y = output.y - y0; y < output.y + output.height - y0; ++y) {
        int py = y0 + y;
        uint16_t strength = row_fade_strength(py, fade_bottom_y, fade_px);

        const uint8_t *bg_row = bg_packed + py * PACKED_ROW_BYTES;
        uint8_t fade[4][16];
        if (strength < 256u) {
            for (int phase = 0; phase < 4; ++phase)
                for (unsigned nib = 0; nib < 16; ++nib)
                    fade[phase][nib] = apply_fade_nib((uint8_t)nib, strength, phase, py);
        }
        int offset = output.x - x0;
        size_t idx = (size_t)y * (size_t)w + offset;
        const uint8_t *guard = region_bits + y*((w+7)/8);
        for (int px = output.x; px < output.x + output.width; ++px, ++idx) {
            unsigned x = (unsigned)(px-x0);
            uint8_t bg = packed_get(bg_row, PACKED_ROW_BYTES, px, 0);
            if (strength < 256u) bg = fade[px & 3][bg];
            work_a[idx] = (guard[x >> 3] & (1u << (x & 7))) ? 0 :
                          ((15u - bg) * (255u - work_b[idx]) + 127u) / 255u;
        }
    }
    /* Guarded pixels have zero ink. The remaining destinations are white,
     * so one AND applies both nibbles and leaves any odd edge untouched. */
    int bottom = output.y + output.height;
    for (int top = output.y; top < bottom; top += HEADER_BAND) {
        int end = top + HEADER_BAND < bottom ? top + HEADER_BAND : bottom;
        for (int x = output.x; x < output.x + output.width; ++x) {
            uint8_t *col = fb + x * (MOGO_HEIGHT/2);
            int y = top;
            if (y & 1) {
                col[y/2] &= (uint8_t)~(work_a[(y-y0)*w+x-x0] << 4);
                ++y;
            }
            for (; y+1 < end; y += 2) {
                const uint8_t *ink = work_a + (y-y0)*w + (x-x0);
                col[y/2] &= (uint8_t)~(ink[0] | (ink[w] << 4));
            }
            if (y < end) col[y/2] &= (uint8_t)~work_a[(y-y0)*w+x-x0];
        }
    }
}

#include "mogo_memory.h"
#include "streak_layout.h"
static void header_damage(mogo_canvas_t *c,int bottom) {
    int end=c->dirty.y+c->dirty.h;
    c->dirty=(mogo_rect_t){0,0,MOGO_WIDTH,end>bottom?end:bottom};
}

/* Two radius-one dilations and two radius-two blurs. A changed seed
 * affects six pixels on either side. Recomputing those outputs requires
 * another six pixels of unchanged input, clipped only at real edges. */
enum { HALO_RADIUS=6 };
static header_rect_t expand_header(header_rect_t r,int bottom,int margin) {
    int left=r.x-margin,top=r.y-margin;
    int right=r.x+r.width+margin,end=r.y+r.height+margin;
    if (left<0) left=0;
    if (top<0) top=0;
    if (right>MOGO_WIDTH) right=MOGO_WIDTH;
    if (end>bottom) end=bottom;
    return (header_rect_t){left,top,right-left,end-top};
}

static void render_header(mogo_canvas_t *c,const uint8_t *art,int bottom,bool home,int spine_x,
                          header_rect_t area,header_rect_t output,uint8_t *tmp) {
    size_t n=area.width*area.height;
    ui_header_bg_protect_t keep={.has_circle=home,.circle_cx=618,.circle_cy=118,.circle_r=30};
    if (home && spine_x>0) {
        for (int i=0;i<7;i++) {
            mogo_rect_t r=streak_spine(spine_x,i);
            keep.rects[keep.rect_count++]=(header_rect_t){r.x,r.y,r.w,r.h};
            spine_x+=r.w;
        }
    }
    composite_fade(c->bits,MOGO_WIDTH,MOGO_HEIGHT,
                   art,area,output,&keep,bottom,
                   home?UI_HEADER_BG_FADE_HOME_PX:UI_HEADER_BG_FADE_OTHER_PX,tmp,tmp+n,tmp+n*2);
    header_damage(c,bottom);
}

void theme_header(mogo_canvas_t *c,const uint8_t *art,int bottom,bool home,int spine_x) {
    if (!c || !c->bits || c->rotation || !art || bottom<=0 || bottom>UI_HEADER_BG_HEIGHT) return;
    size_t n=MOGO_WIDTH*bottom;
    uint8_t *tmp=mogo_alloc(n*2+((MOGO_WIDTH+7)/8)*bottom);
    if (!tmp) return;
    header_rect_t all={0,0,MOGO_WIDTH,bottom};
    render_header(c,art,bottom,home,spine_x,all,all,tmp);
    mogo_free(tmp);
}

struct header_entry {
    uint32_t generation;
    int bottom,spine_x;
    uint8_t data[]; /* one white bit per pixel, then packed column AND mask */
};

void theme_header_clear(header_cache_t *cache) {
    for (unsigned i=0;i<4;i++) {
        mogo_free(cache->slot[i]);
        cache->slot[i]=NULL;
    }
}

/* The halo seed depends only on whether each nibble is paper white.
 * Collapse eight independent 4-bit comparisons into one byte. */
static uint8_t white_bits(uint32_t v) {
    v&=v>>1;
    v=(v & (v>>2)) & 0x11111111u;
    v=(v | (v>>3)) & 0x03030303u;
    v=(v | (v>>6)) & 0x000f000fu;
    return (uint8_t)(v | (v>>12));
}

static header_rect_t header_changes(const header_entry_t *e,const uint8_t *bits) {
    const uint8_t *seed=e->data;
    int left=MOGO_WIDTH,right=0,top=e->bottom,end=0;
    for (int x=0;x<MOGO_WIDTH;x++,bits+=MOGO_HEIGHT/2)
        for (int y=0;y<e->bottom;y+=8) {
            uint32_t v;
            memcpy(&v,bits+y/2,4);
            if (*seed++==white_bits(v)) continue;
            if (left>x) left=x;
            right=x+1;
            if (top>y) top=y;
            if (end<y+8) end=y+8;
        }
    if (!right) return (header_rect_t){0};
    /* Align to seed bytes (eight vertical pixels) for in-place replacement. */
    return expand_header((header_rect_t){left,top,right-left,end-top},e->bottom,8);
}

/* Save original columns on a miss. After rendering, derive the AND mask
 * from before/after. Every protected foreground nibble becomes 0xf, so a
 * different gray value with the same outline is preserved on a hit. */
enum column_op { SAVE_FOREGROUND, BUILD_MASK, APPLY_MASK };
static void header_columns(header_entry_t *e,uint8_t *bits,enum column_op op,header_rect_t r) {
    bits+=r.x*(MOGO_HEIGHT/2);
    for (int x=r.x;x<r.x+r.width;x++,bits+=MOGO_HEIGHT/2) {
        int first=x*e->bottom+r.y;
        uint8_t *seed=e->data+first/8,*mask=e->data+MOGO_WIDTH*e->bottom/8+first/2;
        for (int y=r.y/2;y<(r.y+r.height)/2;y+=4,mask+=4) {
            uint32_t v,m;
            memcpy(&v,bits+y,4);
            if (op==SAVE_FOREGROUND) {
                *seed++=white_bits(v);
                memcpy(mask,&v,4);
            } else {
                memcpy(&m,mask,4);
                if (op==APPLY_MASK) { v&=m; memcpy(bits+y,&v,4); }
                else { m=~m|v; memcpy(mask,&m,4); }
            }
        }
    }
}

header_result_t theme_header_cached(header_cache_t *cache,unsigned tab,uint32_t generation,
                                    mogo_canvas_t *c,const uint8_t *art,int bottom,int spine_x) {
    if (!art || !c || !c->bits || c->rotation || mogo_available()<3u*1024*1024) {
        theme_header_clear(cache);
        theme_header(c,art,bottom,tab==0,spine_x);
        return HEADER_BYPASS;
    }
    if (tab>=4 || bottom<=0 || bottom>UI_HEADER_BG_HEIGHT || bottom%8) {
        theme_header(c,art,bottom,tab==0,spine_x);
        return HEADER_BYPASS;
    }
    header_entry_t *e=cache->slot[tab];
    if (e && e->bottom!=bottom) {
        mogo_free(e);
        cache->slot[tab]=e=NULL;
    }
    header_rect_t all={0,0,MOGO_WIDTH,bottom},output=all;
    if (e && e->generation==generation && e->spine_x==spine_x) {
        output=header_changes(e,c->bits);
        if (!output.width) {
            header_columns(e,c->bits,APPLY_MASK,all);
            header_damage(c,bottom);
            return HEADER_HIT;
        }
    }
    bool patch=output.width<MOGO_WIDTH || output.height<bottom;
    header_rect_t area=expand_header(output,bottom,HALO_RADIUS);
    size_t n=area.width*area.height;
    /* Reserve compositor scratch first. Cache pressure must never hide artwork. */
    uint8_t *tmp=mogo_alloc(2*n+((area.width+7)/8)*area.height);
    if (!tmp) {
        theme_header_clear(cache);
        theme_header(c,art,bottom,tab==0,spine_x);
        return HEADER_BYPASS;
    }
    if (!e && mogo_available()>4u*1024*1024+n*5/8)
        cache->slot[tab]=e=mogo_alloc(sizeof *e+n*5/8);
    if (e) {
        e->generation=generation;
        e->bottom=bottom;
        e->spine_x=spine_x;
        header_columns(e,c->bits,SAVE_FOREGROUND,output);
    }
    render_header(c,art,bottom,tab==0,spine_x,area,output,tmp);
    if (e) {
        header_columns(e,c->bits,BUILD_MASK,output);
        /* AND is idempotent on the newly rendered subrectangle. */
        if (patch) header_columns(e,c->bits,APPLY_MASK,all);
    }
    mogo_free(tmp);
    return !e?HEADER_BYPASS:patch?HEADER_PATCH:HEADER_MISS;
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

