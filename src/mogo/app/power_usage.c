/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：电源使用情况纯绘制与点击命中实现（纯白极简 iOS 卡片 + 4bpp 抗锯齿趋势/柱状图）。
 *       不读写存储、不分配动态内存、不修改设置或硬件状态。
 * English: Pure renderer and hit-testing for the battery usage page (white minimalist iOS cards
 *          with 4bpp antialiased level curves and usage bars). Performs zero storage I/O, heap
 *          allocation, or state mutation.
 */
#include "power_usage.h"
#include "chart_paint.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

// Native drawing is single threaded. Label and clock settings are fixed for a frame.
static bool english;
static int zone_minutes;
static const char *ui_tr(const char *text) {
    if (!english) return text;
    static const struct { const char *cn,*en; } labels[]={
        {"近 24 小时","Last 24 hours"},{"近 7 天","Last 7 days"},
        {"充电中 · 诊断","Charging · Details"},{"剩余电量 · 诊断","Battery · Details"},
        {"累计耗电","Used"},{"累计充入","Gained"},{"%u 个百分点","%u pts"},
        {"电量变化","Battery level"},{"放电","Discharge"},{"充电","Charge"},
        {"每日耗电","Daily usage"},{"分时耗电","Hourly usage"},{"单位为百分点","Percentage points"},
        {"今天","Today"},{"暂无记录","No records yet"},{"电量区间","Level"},
        {"耗电","Used"},{"充入","Gained"},{"间隔变化 %+d 个百分点","Gap change %+d pts"},
        {"请先设置时间","Set the clock first"}
    };
    for (size_t i=0;i<sizeof labels/sizeof labels[0];i++)
        if (!strcmp(text,labels[i].cn)) return labels[i].en;
    return text;
}
static void ui_text_box(mogo_canvas_t *fb,mogo_rect_t r,int px,const char *text,enum chart_align align,bool invert) {
    text=ui_tr(text);
    int x=r.x+(align==ALIGN_CENTER?r.w/2:align==ALIGN_RIGHT?r.w:0);
    ui_line(fb,x,r.y+r.h/2,r.w,r.h,px,text,align,invert?15:0,invert?0:15);
}

/* ---- 布局常量与灰阶调色板 / Layout metrics and grayscale palette ---- */

enum {
    CARD_X = 36,
    CARD_W = 612,

    SEG_Y = 194,
    SEG_H = 64,

    HERO_Y = 274,
    HERO_H = 144,

    CHART_CARD_Y = 434,
    CHART_CARD_H = 470,

    PLOT_LEFT = 118,
    PLOT_WIDTH = 502,

    CURVE_TOP = 504,
    CURVE_H = 144,
    CURVE_BOTTOM = CURVE_TOP + CURVE_H,

    CHART_SPLIT_Y = 672,

    BAR_TOP = 738,
    BAR_H = 104,
    BAR_BOTTOM = BAR_TOP + BAR_H,

    DETAIL_Y = 920,
    DETAIL_H = 156,

    GRAY_CARD_EDGE = 0x80,
    GRAY_CARD_INNER = 0xB0,
    GRAY_TRACK_FILL = 0xE0,
    GRAY_TRACK_EDGE = 0xB0,
    GRAY_DIVIDER = 0xD0,
    GRAY_GRID = 0xB0,
    GRAY_BASELINE = 0x80,
    GRAY_SEL_BAND = 0xE8,
    GRAY_BAR_IDLE = 0x70,
};

/* ---- 交互命中 / Hit testing ---- */

bool ui_power_usage_tap(ui_power_selection_t *s, int x, int y) {
    if (x < CARD_X || x >= CARD_X + CARD_W) return false;
    int count = s->week ? 7 : 24;
    int next = s->selected;
    if (y >= SEG_Y - 4 && y < SEG_Y + SEG_H + 6) {
        if (s->week == (x >= 342)) return false;
        s->week = !s->week;
        s->selected = s->week ? 6 : 23;
        return true;
    }
    if (y >= CURVE_TOP - 8 && y <= BAR_BOTTOM + 46 && x >= PLOT_LEFT && x < PLOT_LEFT + PLOT_WIDTH)
        next = (x - PLOT_LEFT) * count / PLOT_WIDTH;
    if (y >= DETAIL_Y && y < DETAIL_Y + DETAIL_H) {
        if (x < 148) --next;
        if (x >= 536) ++next;
    }
    if (next < 0 || next >= count || next == s->selected) return false;
    s->selected = next;
    return true;
}

/* ---- 纯绘制基础原语 / Pure 4bpp drawing primitives ---- */

static struct tm civil(uint32_t utc) {
    time_t local = (time_t)((int64_t)utc + zone_minutes*60);
    struct tm tm = {0};
    gmtime_r(&local, &tm);
    return tm;
}

static int edge(int i, int count) {
    return PLOT_LEFT + (i * PLOT_WIDTH + count - 1) / count;
}

static void draw_ios_card(mogo_canvas_t *fb, mogo_rect_t rect, int radius) {
    ui_fill_round_rect_raw(fb, rect, radius, 255);
    ui_draw_round_rect_raw(fb, rect, radius, GRAY_CARD_EDGE);
    if (rect.w > 2 && rect.h > 2)
        ui_draw_round_rect_raw(fb, ui_inset_rect(rect, 1), radius > 0 ? radius - 1 : 0, GRAY_CARD_INNER);
}

static void draw_dashed_hline(mogo_canvas_t *fb, int x0, int x1, int y, uint8_t gray, int dash, int gap) {
    for (int x = x0; x < x1; x += dash + gap) {
        int w = x + dash <= x1 ? dash : x1 - x;
        ui_fill_rect_fast((mogo_rect_t){x, y, w, 1}, gray, fb);
    }
}

static void blend_px(mogo_canvas_t *fb, int x, int y, uint8_t ink, float alpha) {
    if (alpha <= 0.01f || x < 0 || x >= MOGO_WIDTH || y < 0 || y >= MOGO_HEIGHT) return;
    if (alpha >= 0.99f) {
        chart_pixel(x, y, ink, fb);
        return;
    }
    int bg = (int)mogo_gray(fb, x, y) * 17;
    int out = (int)lroundf((float)bg * (1.0f - alpha) + (float)ink * alpha);
    if (out < 0) out = 0;
    if (out > 255) out = 255;
    chart_pixel(x, y, (uint8_t)out, fb);
}

static void draw_aa_circle(mogo_canvas_t *fb, float cx, float cy, float r, uint8_t gray) {
    int x0 = (int)floorf(cx - r - 1.5f), x1 = (int)ceilf(cx + r + 1.5f);
    int y0 = (int)floorf(cy - r - 1.5f), y1 = (int)ceilf(cy + r + 1.5f);
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            float d = hypotf((float)x + 0.5f - cx, (float)y + 0.5f - cy);
            float cov = r + 0.5f - d;
            if (cov > 0.0f) blend_px(fb, x, y, gray, cov > 1.0f ? 1.0f : cov);
        }
    }
}

static void draw_aa_segment(mogo_canvas_t *fb, float x0, float y0, float x1, float y1, float half_w, uint8_t gray) {
    float dx = x1 - x0, dy = y1 - y0;
    float len2 = dx * dx + dy * dy;
    if (len2 < 0.0001f) {
        draw_aa_circle(fb, x0, y0, half_w, gray);
        return;
    }
    float pad = half_w + 1.5f;
    int minx = (int)floorf((x0 < x1 ? x0 : x1) - pad);
    int maxx = (int)ceilf((x0 > x1 ? x0 : x1) + pad);
    int miny = (int)floorf((y0 < y1 ? y0 : y1) - pad);
    int maxy = (int)ceilf((y0 > y1 ? y0 : y1) + pad);
    for (int y = miny; y <= maxy; ++y) {
        for (int x = minx; x <= maxx; ++x) {
            float px = (float)x + 0.5f - x0;
            float py = (float)y + 0.5f - y0;
            float t = (px * dx + py * dy) / len2;
            if (t < 0.0f) t = 0.0f;
            else if (t > 1.0f) t = 1.0f;
            float dist = hypotf(px - t * dx, py - t * dy);
            float cov = half_w + 0.5f - dist;
            if (cov > 0.0f) blend_px(fb, x, y, gray, cov > 1.0f ? 1.0f : cov);
        }
    }
}

static void draw_dashed_segment(mogo_canvas_t *fb, float x0, float y0, float x1, float y1,
                                float half_w, uint8_t gray, float *phase) {
    float dx = x1 - x0, dy = y1 - y0;
    float len = hypotf(dx, dy);
    if (len < 0.25f) return;
    const float dash = 7.0f, period = 12.5f;
    float pos = 0.0f;
    while (pos < len) {
        float mod = fmodf(*phase, period);
        if (mod < 0.0f) mod += period;
        if (mod < dash) {
            float run = dash - mod;
            if (pos + run > len) run = len - pos;
            float t0 = pos / len, t1 = (pos + run) / len;
            draw_aa_segment(fb, x0 + dx * t0, y0 + dy * t0, x0 + dx * t1, y0 + dy * t1, half_w, gray);
            pos += run;
            *phase += run;
        } else {
            float skip = period - mod;
            if (pos + skip > len) skip = len - pos;
            pos += skip;
            *phase += skip;
        }
    }
}

static void draw_top_rounded_bar(mogo_canvas_t *fb, int x, int y, int w, int h, int r, uint8_t gray) {
    if (w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h) r = h;
    if (r <= 1) {
        ui_fill_rect_fast((mogo_rect_t){x, y, w, h}, gray, fb);
        return;
    }
    ui_fill_round_rect_raw(fb, (mogo_rect_t){x, y, w, h}, r, gray);
    // 填平底角使柱底紧贴基线。/ Square off bottom corners so bars sit flush on the baseline.
    if (h > r) ui_fill_rect_fast((mogo_rect_t){x, y + h - r, w, r}, gray, fb);
}

static void draw_curve_wash(mogo_canvas_t *fb, float x0, float y0, float x1, float y1) {
    // 曲线下方 4x4 拜耳抖动柔和渐变，仅填充连续区间且保留选中高亮列底色。
    // Silky 4x4 Bayer-dithered vertical fade beneath continuous curve segments, preserving selected tint.
    static const uint8_t k_bayer4[4][4] = {
        { 0,  8,  2, 10},
        {12,  4, 14,  6},
        { 3, 11,  1,  9},
        {15,  7, 13,  5},
    };
    if (x1 <= x0 + 0.01f) return;
    int ix0 = (int)ceilf(x0);
    int ix1 = (int)floorf(x1);
    if (ix0 < PLOT_LEFT) ix0 = PLOT_LEFT;
    if (ix1 >= PLOT_LEFT + PLOT_WIDTH) ix1 = PLOT_LEFT + PLOT_WIDTH - 1;
    const float top_nib = 12.8f;
    for (int x = ix0; x <= ix1; ++x) {
        float t = ((float)x - x0) / (x1 - x0);
        if (t < 0.0f) t = 0.0f;
        else if (t > 1.0f) t = 1.0f;
        float cy = y0 + (y1 - y0) * t;
        int y_start = (int)ceilf(cy);
        if (y_start < CURVE_TOP) y_start = CURVE_TOP;
        if (y_start >= CURVE_BOTTOM) continue;
        int span = CURVE_BOTTOM - y_start;
        for (int y = y_start; y < CURVE_BOTTOM; ++y) {
            float grad = span > 1 ? (float)(y - y_start) / (float)span : 1.0f;
            float level_f = top_nib + grad * (15.0f - top_nib);
            int base_n = (int)floorf(level_f);
            float frac = level_f - (float)base_n;
            int nib = base_n + (frac * 16.0f > (float)k_bayer4[y & 3][x & 3] ? 1 : 0);
            if (nib > 15) nib = 15;
            if (nib < 15) {
                uint8_t cur = mogo_gray(fb, x, y);
                if ((uint8_t)nib < cur) chart_pixel(x, y, (uint8_t)(nib * 17), fb);
            }
        }
    }
}

static void draw_ring_node(mogo_canvas_t *fb, float cx, float cy, float outer_r, float inner_r, uint8_t ring_gray) {
    draw_aa_circle(fb, cx, cy, outer_r, ring_gray);
    draw_aa_circle(fb, cx, cy, inner_r, 255);
}

/* ---- 顶部分段栏与电量英雄卡 / Segmented control & summary hero card ---- */

static void draw_segmented_bar(mogo_canvas_t *fb, bool week) {
    const mogo_rect_t track = {CARD_X, SEG_Y, CARD_W, SEG_H};
    ui_fill_round_rect_raw(fb, track, 20, GRAY_TRACK_FILL);
    ui_draw_round_rect_raw(fb, track, 20, GRAY_TRACK_EDGE);

    const mogo_rect_t left_seg = {CARD_X + 5, SEG_Y + 5, 300, SEG_H - 10};
    const mogo_rect_t right_seg = {CARD_X + 307, SEG_Y + 5, 300, SEG_H - 10};
    const mogo_rect_t active = week ? right_seg : left_seg;

    // 复用设置主页纯白双描边胶囊：规避大块纯黑残影。
    // Match Settings' white double-outlined pill to prevent solid-black ghosting.
    ui_fill_round_rect_raw(fb, active, 15, 255);
    ui_draw_round_rect_raw(fb, active, 15, 0x20);
    ui_draw_round_rect_raw(fb, ui_inset_rect(active, 1), 14, 0x40);

    // 两项共享共同字号并在胶囊内居中，墨水屏实屏统一纯黑以保锐利。
    // Fit both tab labels to a shared size and keep solid black ink for crisp real-panel legibility.
    const char *labels[2] = {ui_tr("近 24 小时"), ui_tr("近 7 天")};
    int px = ui_px(24);
    for (int i = 0; i < 2; ++i) {
        int fit = ui_fit_px(px, 272, 42, labels[i]);
        if (fit > 0 && fit < px) px = fit;
    }
    const int cy = SEG_Y + SEG_H / 2;
    ui_line_px(fb, left_seg.x + left_seg.w / 2, cy, 272, 42, px, labels[0], ALIGN_CENTER, 0, 15, UI_FIT);
    ui_line_px(fb, right_seg.x + right_seg.w / 2, cy, 272, 42, px, labels[1], ALIGN_CENTER, 0, 15, UI_FIT);
}

static void draw_battery_gauge(mogo_canvas_t *fb, int x, int y, int w, int h, int level) {
    const int r = h / 2;
    ui_fill_round_rect_raw(fb, (mogo_rect_t){x, y, w, h}, r, GRAY_TRACK_FILL);
    ui_draw_round_rect_raw(fb, (mogo_rect_t){x, y, w, h}, r, 0x90);

    int fill_w = 0;
    if (level > 0) {
        if (level > 100) level = 100;
        fill_w = ((w - 4) * level + 50) / 100;
        if (fill_w < 6) fill_w = 6;
        if (fill_w > w - 4) fill_w = w - 4;
        const int fr = (h - 4) / 2;
        ui_fill_round_rect_raw(fb, (mogo_rect_t){x + 2, y + 2, fill_w, h - 4}, fr > fill_w / 2 ? fill_w / 2 : fr,
                               0);
    }

    // 25% / 50% / 75% 精密刻度缝。/ Crisp quarter-scale ticks at 25%, 50%, and 75%.
    for (int q = 1; q <= 3; ++q) {
        int tx = x + w * q / 4;
        bool inside = fill_w > 0 && tx < x + 2 + fill_w;
        ui_fill_rect_fast((mogo_rect_t){tx, y + 2, 1, h - 4}, inside ? 255 : 0xB0, fb);
    }
}

static void draw_summary(mogo_canvas_t *fb, const power_view_t *v) {
    draw_segmented_bar(fb, v->count == 7);
    draw_ios_card(fb, (mogo_rect_t){CARD_X, HERO_Y, CARD_W, HERO_H}, 24);

    // 左侧：实时电量、充电态与精密电池条。/ Left: live level, charging indicator, and segmented bar.
    const bool charging = v->live.utc != 0 && v->live.charging && v->level >= 0;
    if (charging) {
        ui_draw_icon(fb, 68, HERO_Y + 26, 20, UI_ICON_ZAP, 0);
        ui_text_box(fb, (mogo_rect_t){84, HERO_Y + 12, 198, 28}, 19, "充电中 · 诊断", ALIGN_LEFT, false);
    } else {
        ui_text_box(fb, (mogo_rect_t){58, HERO_Y + 12, 224, 28}, 19, "剩余电量 · 诊断", ALIGN_LEFT, false);
    }

    char buf[64];
    if (v->level < 0) snprintf(buf, sizeof(buf), "--%%");
    else snprintf(buf, sizeof(buf), "%d%%", v->level);
    ui_text_box(fb, (mogo_rect_t){58, HERO_Y + 42, 224, 64}, 56, buf, ALIGN_LEFT, false);
    draw_battery_gauge(fb, 58, HERO_Y + 114, 218, 12, v->level);

    // 竖分隔线。/ Vertical divider between live level and period totals.
    ui_fill_rect_fast((mogo_rect_t){300, HERO_Y + 20, 1, HERO_H - 40}, GRAY_DIVIDER, fb);

    // 右侧：周期累计耗电与累计充入。/ Right: period total used and total added.
    unsigned total_gained = 0;
    for (int i = 0; i < v->count; ++i) total_gained += v->period[i].gained;

    ui_text_box(fb, (mogo_rect_t){320, HERO_Y + 16, 130, 48}, 20, "累计耗电", ALIGN_LEFT, false);
    if (v->measured) snprintf(buf, sizeof(buf), ui_tr("%u 个百分点"), v->used);
    else snprintf(buf, sizeof(buf), "--");
    ui_text_box(fb, (mogo_rect_t){454, HERO_Y + 16, 170, 48}, 24, buf, ALIGN_RIGHT, false);

    ui_fill_rect_fast((mogo_rect_t){320, HERO_Y + HERO_H / 2, 304, 1}, GRAY_DIVIDER, fb);

    ui_text_box(fb, (mogo_rect_t){320, HERO_Y + 80, 130, 48}, 20, "累计充入", ALIGN_LEFT, false);
    if (v->measured) snprintf(buf, sizeof(buf), ui_tr("%u 个百分点"), total_gained);
    else snprintf(buf, sizeof(buf), "--");
    ui_text_box(fb, (mogo_rect_t){454, HERO_Y + 80, 170, 48}, 24, buf, ALIGN_RIGHT, false);
}

/* ---- 双图表可视化卡片 / Dual-plot telemetry card ---- */

static float point_x(const power_view_t *v, uint32_t utc, int *bin) {
    while (*bin + 1 < v->count && utc > v->period[*bin].end) ++(*bin);
    const power_period_t *b = &v->period[*bin];
    float x0 = (float)edge(*bin, v->count);
    float x1 = (float)edge(*bin + 1, v->count);
    if (b->end > b->start)
        return x0 + (x1 - x0) * (float)(utc - b->start) / (float)(b->end - b->start);
    return x0;
}

static float level_y(int level) {
    return (float)CURVE_BOTTOM - (float)level * (float)CURVE_H / 100.0f;
}

static void draw_curve(mogo_canvas_t *fb, const power_view_t *v, int selected) {
    // 第一遍：曲线下方柔和渐层。/ Pass 1: smooth dithered area wash beneath continuous segments.
    int bin = 0;
    const power_point_t *prev = NULL;
    float prev_x = 0.0f, prev_y = 0.0f;
    for (int i = 0; i <= v->length; ++i) {
        const power_point_t *p = i == v->length ? &v->live : &v->points[i];
        if (p->utc < v->period[0].start || p->utc > v->period[v->count - 1].end ||
            (prev && p->utc <= prev->utc)) continue;
        float x = point_x(v, p->utc, &bin);
        float y = level_y(p->level);
        if (prev && !p->gap) draw_curve_wash(fb, prev_x, prev_y, x, y);
        prev = p;
        prev_x = x;
        prev_y = y;
    }

    // 重描基线使渐层收边清晰。/ Re-stroke baseline cleanly above the wash.
    ui_fill_rect_fast((mogo_rect_t){PLOT_LEFT, CURVE_BOTTOM, PLOT_WIDTH, 1}, GRAY_BASELINE, fb);

    // 第二遍：抗锯齿实线/虚线曲线与关键节点。/ Pass 2: antialiased solid/dashed stroke and key nodes.
    bin = 0;
    prev = NULL;
    float phase = 0.0f;
    bool has_sel = false;
    float sel_x = 0.0f, sel_y = 0.0f;
    const uint32_t sel_start = v->period[selected].start;
    const uint32_t sel_end = v->period[selected].end;
    for (int i = 0; i <= v->length; ++i) {
        const power_point_t *p = i == v->length ? &v->live : &v->points[i];
        if (p->utc < v->period[0].start || p->utc > v->period[v->count - 1].end ||
            (prev && p->utc <= prev->utc)) continue;
        float x = point_x(v, p->utc, &bin);
        float y = level_y(p->level);
        if (p->utc >= sel_start && p->utc <= sel_end) {
            has_sel = true;
            sel_x = x;
            sel_y = y;
        }
        if (prev && !p->gap) {
            if (prev->charging) draw_dashed_segment(fb, prev_x, prev_y, x, y, 1.55f, 0, &phase);
            else {
                phase = 0.0f;
                draw_aa_segment(fb, prev_x, prev_y, x, y, 1.65f, 0);
            }
        } else {
            phase = 0.0f;
            if (prev) draw_ring_node(fb, prev_x, prev_y, 3.6f, 1.5f, 0x40);
            if (p->gap) draw_ring_node(fb, x, y, 3.6f, 1.5f, 0x40);
        }
        prev = p;
        prev_x = x;
        prev_y = y;
    }
    if (has_sel && (!prev || hypotf(sel_x - prev_x, sel_y - prev_y) > 12.0f))
        draw_ring_node(fb, sel_x, sel_y, 4.6f, 2.0f, 0);
    if (prev) draw_ring_node(fb, prev_x, prev_y, 5.2f, 2.2f, 0);
}

static void draw_charts(mogo_canvas_t *fb, const power_view_t *v, int selected) {
    char buf[48];
    const int n = v->count;
    const bool week = n == 7;

    draw_ios_card(fb, (mogo_rect_t){CARD_X, CHART_CARD_Y, CARD_W, CHART_CARD_H}, 26);

    // 上半图题头与图例（三语 200% 字号下互不碰撞）。/ Upper plot heading and legend with generous clearance.
    ui_text_box(fb, (mogo_rect_t){58, 450, 200, 36}, 24, "电量变化", ALIGN_LEFT, false);
    ui_fill_round_rect_raw(fb, (mogo_rect_t){306, 466, 22, 4}, 2, 0);
    ui_text_box(fb, (mogo_rect_t){334, 450, 124, 36}, 18, "放电", ALIGN_LEFT, false);
    ui_fill_round_rect_raw(fb, (mogo_rect_t){472, 466, 8, 4}, 2, 0);
    ui_fill_round_rect_raw(fb, (mogo_rect_t){486, 466, 8, 4}, 2, 0);
    ui_text_box(fb, (mogo_rect_t){500, 450, 120, 36}, 18, "充电", ALIGN_LEFT, false);

    // 选中列上下贯通柔和底带 + 曲线区黑色顶帽。/ Aligned soft selection band across both plots with a top indicator cap.
    const int x0 = edge(selected, n);
    const int sel_w = edge(selected + 1, n) - x0;
    ui_fill_round_rect_raw(fb, (mogo_rect_t){x0, CURVE_TOP, sel_w, CURVE_H}, sel_w >= 12 ? 5 : 3, GRAY_SEL_BAND);
    const int cap_inset = sel_w > 10 ? 2 : 0;
    ui_fill_rect_fast((mogo_rect_t){x0 + cap_inset, CURVE_TOP, sel_w - cap_inset * 2, 3}, 0, fb);
    ui_fill_round_rect_raw(fb, (mogo_rect_t){x0, BAR_TOP, sel_w, BAR_H}, sel_w >= 12 ? 5 : 3, GRAY_SEL_BAND);

    // 电量变化网格与纵轴刻度。/ Battery-level gridlines and Y-axis labels.
    for (int p = 0; p <= 100; p += 50) {
        const int y = CURVE_BOTTOM - p * CURVE_H / 100;
        snprintf(buf, sizeof(buf), "%d%%", p);
        ui_text_box(fb, (mogo_rect_t){48, y - 14, 60, 28}, 16, buf, ALIGN_RIGHT, false);
        if (p == 0) ui_fill_rect_fast((mogo_rect_t){PLOT_LEFT, y, PLOT_WIDTH, 1}, GRAY_BASELINE, fb);
        else draw_dashed_hline(fb, PLOT_LEFT, PLOT_LEFT + PLOT_WIDTH, y, GRAY_GRID, 4, 4);
    }
    draw_curve(fb, v, selected);

    // 卡片内部中线。/ Subtle interior divider separating level curve and usage bars.
    ui_fill_rect_fast((mogo_rect_t){58, CHART_SPLIT_Y, CARD_W - 44, 1}, GRAY_DIVIDER, fb);

    // 下半图题头与单位说明。/ Lower plot heading and unit caption.
    ui_text_box(fb, (mogo_rect_t){58, 684, 240, 36}, 24, week ? "每日耗电" : "分时耗电", ALIGN_LEFT, false);
    ui_text_box(fb, (mogo_rect_t){310, 684, 310, 36}, 17, "单位为百分点", ALIGN_RIGHT, false);

    unsigned max = 5;
    for (int i = 0; i < n; ++i) {
        unsigned value = v->period[i].used;
        if (value > max) max = (value + 4) / 5 * 5;
    }
    snprintf(buf, sizeof(buf), "%u", max);
    ui_text_box(fb, (mogo_rect_t){48, BAR_TOP - 14, 60, 28}, 16, buf, ALIGN_RIGHT, false);
    ui_text_box(fb, (mogo_rect_t){48, BAR_BOTTOM - 14, 60, 28}, 16, "0", ALIGN_RIGHT, false);
    draw_dashed_hline(fb, PLOT_LEFT, PLOT_LEFT + PLOT_WIDTH, BAR_TOP, GRAY_GRID, 4, 4);
    if (max >= 10) draw_dashed_hline(fb, PLOT_LEFT, PLOT_LEFT + PLOT_WIDTH, BAR_TOP + BAR_H / 2, 0xC8, 4, 5);
    ui_fill_rect_fast((mogo_rect_t){PLOT_LEFT, BAR_BOTTOM, PLOT_WIDTH, 1}, GRAY_BASELINE, fb);

    // 平底圆顶耗电柱与七日刻度。/ Top-rounded usage bars and 7-day X-axis labels.
    for (int i = 0; i < n; ++i) {
        const power_period_t *b = &v->period[i];
        const int cx = (edge(i, n) + edge(i + 1, n)) / 2;
        const int h = (int)(((BAR_H - 4) * b->used + max - 1) / max);
        const int bar_w = week ? 38 : 13;
        if (h > 0) {
            draw_top_rounded_bar(fb, cx - bar_w / 2, BAR_BOTTOM - h, bar_w, h, week ? 5 : 4,
                                 i == selected ? 0 : GRAY_BAR_IDLE);
        } else if (b->measured) {
            ui_fill_rect_fast((mogo_rect_t){cx - 4, BAR_BOTTOM - 2, 8, 2}, GRAY_BAR_IDLE, fb);
        }
        if (week) {
            struct tm d = civil(b->start);
            if (i == 6) snprintf(buf, sizeof(buf), "%s", ui_tr("今天"));
            else if (i == 0 || d.tm_mday == 1) snprintf(buf, sizeof(buf), "%d/%d", d.tm_mon + 1, d.tm_mday);
            else snprintf(buf, sizeof(buf), "%d", d.tm_mday);
            ui_text_box(fb, (mogo_rect_t){cx - 34, 854, 68, 32}, 18, buf, ALIGN_CENTER, false);
        }
    }

    // 24 小时 X 轴取 5 个均匀整点，首尾贴齐绘图边界防止大字号溢出或碰撞。
    // Five evenly spaced 24h ticks aligned flush with the plot edges to prevent overlap at large scales.
    if (!week) {
        for (int i = 0; i <= 24; i += 6) {
            struct tm t = civil(i == 24 ? v->period[23].end : v->period[i].start);
            snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
            if (i == 0) {
                ui_text_box(fb, (mogo_rect_t){PLOT_LEFT, 854, 96, 32}, 17, buf, ALIGN_LEFT, false);
            } else if (i == 24) {
                ui_text_box(fb, (mogo_rect_t){PLOT_LEFT + PLOT_WIDTH - 96, 854, 96, 32}, 17, buf,
                            ALIGN_RIGHT, false);
            } else {
                ui_text_box(fb, (mogo_rect_t){edge(i, n) - 48, 854, 96, 32}, 17, buf, ALIGN_CENTER, false);
            }
        }
    }
}

/* ---- 选中时段明细卡 / Selected period detail card ---- */

static void draw_nav_chip(mogo_canvas_t *fb, int cx, int cy, enum chart_icon icon, bool enabled) {
    const mogo_rect_t chip = {cx - 20, cy - 20, 40, 40};
    if (enabled) {
        ui_fill_round_rect_raw(fb, chip, 20, 0xEE);
        ui_draw_round_rect_raw(fb, chip, 20, 0xB0);
        ui_draw_icon(fb, cx, cy, 24, icon, 0);
    } else {
        ui_draw_round_rect_raw(fb, chip, 20, 0xD8);
        ui_draw_icon(fb, cx, cy, 24, icon, 0xB0);
    }
}

static void draw_details(mogo_canvas_t *fb, const power_view_t *v, int selected) {
    const power_period_t *b = &v->period[selected];
    char buf[96];
    struct tm a = civil(b->start), z = civil(b->end);

    draw_ios_card(fb, (mogo_rect_t){CARD_X, DETAIL_Y, CARD_W, DETAIL_H}, 24);

    // 顶部栏：左右切换圆钮与时段标题。/ Top bar: previous/next chips and period range title.
    const int head_cy = DETAIL_Y + 34;
    draw_nav_chip(fb, 74, head_cy, UI_ICON_CHEVRON_LEFT, selected > 0);
    draw_nav_chip(fb, 610, head_cy, UI_ICON_CHEVRON_RIGHT, selected + 1 < v->count);

    if (v->count == 7) snprintf(buf, sizeof(buf), "%04d/%02d/%02d", a.tm_year + 1900, a.tm_mon + 1, a.tm_mday);
    else snprintf(buf, sizeof(buf), "%02d:%02d - %02d:%02d", a.tm_hour, a.tm_min, z.tm_hour, z.tm_min);
    ui_text_box(fb, (mogo_rect_t){110, DETAIL_Y + 12, 464, 44}, 25, buf, ALIGN_CENTER, false);

    ui_fill_rect_fast((mogo_rect_t){58, DETAIL_Y + 64, CARD_W - 44, 1}, GRAY_DIVIDER, fb);

    if (b->first < 0) {
        ui_text_box(fb, (mogo_rect_t){58, DETAIL_Y + 86, CARD_W - 44, 46}, 22, "暂无记录",
                    ALIGN_CENTER, false);
        return;
    }

    // 三列结构化数据块：电量区间 / 耗电 / 充入；存在中断时底部附注间隔变化。
    // Three-column metrics (Range / Used / Added), with an optional gap-change footer when discontinuous.
    const int label_y = b->gap ? DETAIL_Y + 68 : DETAIL_Y + 74;
    const int label_h = b->gap ? 24 : 28;
    const int value_y = b->gap ? DETAIL_Y + 91 : DETAIL_Y + 104;
    const int value_h = b->gap ? 28 : 40;
    const int sep_y = label_y + 4;
    const int sep_h = (value_y + value_h) - label_y - 8;

    ui_text_box(fb, (mogo_rect_t){58, label_y, 216, label_h}, 18, "电量区间", ALIGN_CENTER, false);
    snprintf(buf, sizeof(buf), "%d%% → %d%%", b->first, b->last);
    ui_text_box(fb, (mogo_rect_t){58, value_y, 216, value_h}, b->gap ? 22 : 25, buf, ALIGN_CENTER, false);

    ui_fill_rect_fast((mogo_rect_t){280, sep_y, 1, sep_h}, GRAY_DIVIDER, fb);

    ui_text_box(fb, (mogo_rect_t){286, label_y, 166, label_h}, 18, "耗电", ALIGN_CENTER, false);
    if (b->measured) snprintf(buf, sizeof(buf), "%u", b->used);
    else snprintf(buf, sizeof(buf), "--");
    ui_text_box(fb, (mogo_rect_t){286, value_y, 166, value_h}, b->gap ? 22 : 25, buf, ALIGN_CENTER, false);

    ui_fill_rect_fast((mogo_rect_t){458, sep_y, 1, sep_h}, GRAY_DIVIDER, fb);

    ui_text_box(fb, (mogo_rect_t){464, label_y, 162, label_h}, 18, "充入", ALIGN_CENTER, false);
    if (b->measured) snprintf(buf, sizeof(buf), "%u", b->gained);
    else snprintf(buf, sizeof(buf), "--");
    ui_text_box(fb, (mogo_rect_t){464, value_y, 162, value_h}, b->gap ? 22 : 25, buf, ALIGN_CENTER, false);

    if (b->gap) {
        snprintf(buf, sizeof(buf), ui_tr("间隔变化 %+d 个百分点"), b->gap_delta);
        ui_text_box(fb, (mogo_rect_t){58, DETAIL_Y + 121, CARD_W - 44, 26}, 17, buf, ALIGN_CENTER, false);
    }
}

/* ---- 空态卡片 / Empty state card ---- */

static void draw_empty_state(mogo_canvas_t *fb, bool clock_ready) {
    const int empty_h = (DETAIL_Y + DETAIL_H) - CHART_CARD_Y;
    draw_ios_card(fb, (mogo_rect_t){CARD_X, CHART_CARD_Y, CARD_W, empty_h}, 26);
    const int icon_cy = CHART_CARD_Y + empty_h / 2 - 36;
    const mogo_rect_t badge = {342 - 44, icon_cy - 44, 88, 88};
    ui_fill_round_rect_raw(fb, badge, 44, 0xF0);
    ui_draw_round_rect_raw(fb, badge, 44, 0xC0);
    ui_draw_icon(fb, 342, icon_cy, 42, clock_ready ? UI_ICON_CHART_COLUMN : UI_ICON_CLOCK, 0x30);
    ui_text_box(fb, (mogo_rect_t){72, icon_cy + 64, 540, 48}, 25, clock_ready ? "暂无记录" : "请先设置时间",
                ALIGN_CENTER, false);
}

/* ---- 公开渲染入口 / Public renderer ---- */

void ui_power_usage_draw(mogo_canvas_t *fb, const power_view_t *v, int selected, bool charts_only, bool en) {
    if (!fb || !v || (v->count!=7 && v->count!=24) || (unsigned)selected>=(unsigned)v->count) return;
    english=en;
    zone_minutes=v->zone_minutes;
    if (!charts_only) draw_summary(fb, v);
    if (!v->measured && !v->has_gap) {
        draw_empty_state(fb, v->period[0].start != 0);
        return;
    }
    draw_charts(fb, v, selected);
    draw_details(fb, v, selected);
}

bool ui_power_diagnostic_hit(int x,int y) {
    return x>=CARD_X && x<CARD_X+CARD_W && y>=HERO_Y && y<HERO_Y+HERO_H;
}

static const char *block_name(power_block_t cause) {
    static const char *const labels[][2]={
        [PD_NONE]={"无","None"}, [PD_DISABLED]={"休眠关闭","Disabled"},
        [PD_BOARD]={"板级电源","Board PM"}, [PD_TOUCH]={"触摸恢复","Touch resume"},
        [PD_GUARD]={"休眠锁变化","Sleep guard"}, [PD_POWER]={"电源切换","Power transition"},
        [PD_STORAGE]={"存储交接","Storage"}, [PD_SERVICE]={"服务退出","Service exit"},
        [PD_INPUT]={"界面忙","UI busy"}, [PD_KEY]={"按键按下","Key down"},
        [PD_ACTIVITY]={"输入活动","Activity"}, [PD_TIMEOUT]={"准备超时","Timeout"},
        [PD_CLOCK]={"网络校时","Network time"}, [PD_BATTERY]={"电池服务","Battery"},
        [PD_BT]={"蓝牙","Bluetooth"}, [PD_WIFI]={"无线网络","Wi-Fi"},
        [PD_WALLPAPER]={"锁屏图","Wallpaper"}, [PD_DISPLAY]={"屏幕","Display"},
        [PD_INTERRUPTED]={"准备中断","Interrupted"}
    };
    return (unsigned)cause<sizeof labels/sizeof *labels?labels[cause][english]:"--";
}

static void diagnostic_row(mogo_canvas_t *fb,int y,const char *cn,const char *en,const char *value) {
    ui_text_box(fb,(mogo_rect_t){60,y,212,49},22,english?en:cn,ALIGN_LEFT,false);
    ui_text_box(fb,(mogo_rect_t){276,y,348,49},23,value,ALIGN_RIGHT,false);
}

static void battery_text(char *buf,size_t n,int level,unsigned mv) {
    if (level<0 || !mv) snprintf(buf,n,"--");
    else snprintf(buf,n,"%d%%   %u mV",level,mv);
}

void ui_power_diagnostic_draw(mogo_canvas_t *fb,const power_diagnostic_t *d,int level,unsigned mv,bool en) {
    english=en;
    mogo_fill(fb,(mogo_rect_t){0,UI_POWER_USAGE_CONTENT_TOP,MOGO_WIDTH,
              UI_POWER_USAGE_CONTENT_BOTTOM-UI_POWER_USAGE_CONTENT_TOP},15);
    ui_text_box(fb,(mogo_rect_t){36,194,396,64},30,en?"Last lock cycle":"最近一次锁屏诊断",ALIGN_LEFT,false);
    ui_text_box(fb,(mogo_rect_t){438,194,210,64},22,en?"Back to charts":"返回图表",ALIGN_RIGHT,false);
    if (!d->ready) {
        ui_text_box(fb,(mogo_rect_t){42,524,600,68},25,en?"Lock and unlock to see a report":"锁屏再解锁后，可查看本次记录",ALIGN_CENTER,false);
        return;
    }
    char buf[96];
    draw_ios_card(fb,(mogo_rect_t){36,274,612,272},24);
    snprintf(buf,sizeof buf,"%u s   /   %u s   /   %u",d->read_s,d->read_idle_s,d->read_returns);
    diagnostic_row(fb,286,"阅读 / 待机 / 返回","Read / idle / exits",buf);
    battery_text(buf,sizeof buf,d->read_pct,d->read_mv);
    diagnostic_row(fb,336,"阅读起点","Reading start",buf);
    battery_text(buf,sizeof buf,d->lock_pct,d->lock_mv);
    diagnostic_row(fb,386,"锁屏时","At lock",buf);
    snprintf(buf,sizeof buf,"%d%%   /   %d   /   %d   /   %d",d->light,d->wifi,d->bluetooth,d->usb);
    diagnostic_row(fb,436,"前光 / 网 / 蓝牙 / USB","Light / Wi-Fi / BT / USB",buf);
    snprintf(buf,sizeof buf,"%u s   /   %u s",d->lock_s,d->timeout_s);
    diagnostic_row(fb,486,"锁屏时长 / 设置","Locked / timeout",buf);

    draw_ios_card(fb,(mogo_rect_t){36,562,612,461},24);
    if (d->entered) snprintf(buf,sizeof buf,"%u s   /   %u s",d->delay_s,d->sleep_s);
    else snprintf(buf,sizeof buf,"%s",en?"Did not enter":"未进入休眠");
    diagnostic_row(fb,573,"入睡等待 / 休眠","Delay / sleep policy",buf);
    snprintf(buf,sizeof buf,"%u   /   %u",d->deep_returns,d->timer_wakes);
    diagnostic_row(fb,622,"深睡返回 / 定时","Deep / timer wakes",buf);
    snprintf(buf,sizeof buf,"%u   /   %u",d->attempts,d->resets);
    diagnostic_row(fb,671,"尝试 / 计时重置","Attempts / resets",buf);
    snprintf(buf,sizeof buf,"%s   /   %d",block_name(d->block),d->error);
    diagnostic_row(fb,720,"最近阻碍 / 错误","Last block / error",buf);
    diagnostic_row(fb,769,"入睡时 TF 静默断电","TF silent power-off",
                   !d->entered?"--":d->tf_off?(en?"Yes":"是"):(en?"No":"否"));
    if (d->before_mv) snprintf(buf,sizeof buf,"%u mV",d->before_mv);
    else snprintf(buf,sizeof buf,"--");
    diagnostic_row(fb,818,"休眠准备前","Before sleep",buf);
    if (d->wake_mv) snprintf(buf,sizeof buf,"%u mV",d->wake_mv);
    else snprintf(buf,sizeof buf,"--");
    diagnostic_row(fb,867,"按键唤醒时","Wake probe",buf);
    ui_fill_rect_fast((mogo_rect_t){60,918,564,1},GRAY_DIVIDER,fb);
    if (!d->lock_frame_ok) snprintf(buf,sizeof buf,"%s",en?"First frame failed":"首次刷新失败");
    else if (d->lock_key) snprintf(buf,sizeof buf,"%u / %u / %u ms",d->lock_queue_ms,d->lock_paint_ms,d->lock_present_ms);
    else snprintf(buf,sizeof buf,"-- / %u / %u ms",d->lock_paint_ms,d->lock_present_ms);
    diagnostic_row(fb,920,"松键等待 / 绘制 / 刷屏","Queue / draw / refresh",buf);
    battery_text(buf,sizeof buf,level,mv);
    diagnostic_row(fb,965,"当前读数","Current reading",buf);
    ui_text_box(fb,(mogo_rect_t){40,1030,604,45},18,en?"Cleared on restart. Policy time includes brief wakes.":"重启后清除。休眠时长包含中途短暂唤醒。",ALIGN_CENTER,false);
}
