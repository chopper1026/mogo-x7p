/* SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include "dfu_display.h"
#include "dfu_labels.h"
#include "dfu_glyphs.h"
#include <stdio.h>
#include <string.h>

/* The resource area can be mid-erase. Only use bitmaps compiled into the loader. */

/* ---- 1-bit geometric primitives ---- */

static void dfu_disc(int cx, int cy, int r, bool black)
{
    if (r <= 0) return;
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy)
    {
        int span = 0;
        while ((span + 1) * (span + 1) + dy * dy <= r2) ++span;
        dfu_display_rect(cx - span, cy + dy, 2 * span + 1, 1, black);
    }
}

static void dfu_ring(int cx, int cy, int r, int thick, bool black)
{
    int out2 = r * r;
    int in = r > thick ? r - thick : 0;
    int in2 = in * in;
    for (int dy = -r; dy <= r; ++dy)
    {
        int dy2 = dy * dy;
        int ox = 0;
        while ((ox + 1) * (ox + 1) + dy2 <= out2) ++ox;
        if (dy2 >= in2)
        {
            dfu_display_rect(cx - ox, cy + dy, 2 * ox + 1, 1, black);
        }
        else
        {
            int ix = 0;
            while ((ix + 1) * (ix + 1) + dy2 <= in2) ++ix;
            int w = ox - ix;
            if (w > 0)
            {
                dfu_display_rect(cx - ox, cy + dy, w, 1, black);
                dfu_display_rect(cx + ix + 1, cy + dy, w, 1, black);
            }
        }
    }
}

static void dfu_fill_round_rect(int x, int y, int w, int h, int rad, bool black)
{
    if (w <= 0 || h <= 0) return;
    if (2 * rad > w) rad = w / 2;
    if (2 * rad > h) rad = h / 2;
    dfu_display_rect(x, y + rad, w, h - 2 * rad, black);
    int r2 = rad * rad;
    for (int dy = 0; dy < rad; ++dy)
    {
        int dist = rad - dy;
        int dx = 0;
        while ((dx + 1) * (dx + 1) + dist * dist <= r2) ++dx;
        int inset = rad - dx;
        dfu_display_rect(x + inset, y + dy, w - 2 * inset, 1, black);
        dfu_display_rect(x + inset, y + h - 1 - dy, w - 2 * inset, 1, black);
    }
}

static void dfu_stroke_round_rect(int x, int y, int w, int h, int rad, int border)
{
    dfu_fill_round_rect(x, y, w, h, rad, true);
    if (w > 2 * border && h > 2 * border)
        dfu_fill_round_rect(x + border, y + border, w - 2 * border, h - 2 * border,
                            rad > border ? rad - border : 0, false);
}

/* Quarter-turn sine table scaled by 10000 for angle 0..90 degrees. */
static int dfu_sin10k(int deg)
{
    static const uint16_t q[91] = {
        0, 175, 349, 523, 698, 872, 1045, 1219, 1392, 1564,
        1736, 1908, 2079, 2250, 2419, 2588, 2756, 2924, 3090, 3256,
        3420, 3584, 3746, 3907, 4067, 4226, 4384, 4540, 4695, 4848,
        5000, 5150, 5299, 5446, 5592, 5736, 5878, 6018, 6157, 6293,
        6428, 6561, 6691, 6820, 6947, 7071, 7193, 7314, 7431, 7547,
        7660, 7771, 7880, 7986, 8090, 8192, 8290, 8387, 8480, 8572,
        8660, 8746, 8829, 8910, 8988, 9063, 9135, 9205, 9272, 9336,
        9397, 9455, 9511, 9563, 9613, 9659, 9703, 9744, 9781, 9816,
        9848, 9877, 9903, 9925, 9945, 9962, 9976, 9986, 9994, 9998,
        10000
    };
    deg %= 360;
    if (deg < 0) deg += 360;
    if (deg <= 90) return q[deg];
    if (deg <= 180) return q[180 - deg];
    if (deg <= 270) return -(int)q[deg - 180];
    return -(int)q[360 - deg];
}

static int dfu_cos10k(int deg)
{
    return dfu_sin10k(deg + 90);
}

static int dfu_div10k_round(int num)
{
    return num >= 0 ? (num + 5000) / 10000 : (num - 5000) / 10000;
}

static void dfu_progress_ring(int cx, int cy, int r, unsigned percent)
{
    /* Dotted full track: 60 symmetrically rounded delicate circular dots. */
    for (int i = 0; i < 60; ++i)
    {
        int deg = i * 6;
        int x = cx + dfu_div10k_round(r * dfu_sin10k(deg));
        int y = cy - dfu_div10k_round(r * dfu_cos10k(deg));
        dfu_display_rect(x - 1, y, 3, 1, true);
        dfu_display_rect(x, y - 1, 1, 3, true);
    }
    /* Exact analytical 1-bit progress arc (11 px thick, zero-bump annulus + round caps). */
    if (percent > 100) percent = 100;
    if (percent > 0)
    {
        int deg = (int)(percent * 360u / 100u);
        int ex = dfu_sin10k(deg);
        int ey = -dfu_cos10k(deg);
        int r_in2 = (2 * r - 11) * (2 * r - 11);
        int r_out2 = (2 * r + 11) * (2 * r + 11);
        int cap_x = dfu_div10k_round(r * ex);
        int cap_y = dfu_div10k_round(r * ey);
        int bound = r + 6;
        for (int dy = -bound; dy <= bound; ++dy)
        {
            int run_start = 0;
            bool in_run = false;
            for (int dx = -bound; dx <= bound; ++dx)
            {
                int d2 = 4 * (dx * dx + dy * dy);
                bool hit = false;
                if (d2 >= r_in2 && d2 <= r_out2)
                {
                    if (percent >= 100)
                    {
                        hit = true;
                    }
                    else
                    {
                        int cross = dx * ey - dy * ex;
                        hit = (deg <= 180) ? (dx >= 0 && cross >= 0) : (dx >= 0 || cross >= 0);
                    }
                }
                if (!hit && percent < 100)
                {
                    int sdx = dx, sdy = dy + r;
                    int edx = dx - cap_x, edy = dy - cap_y;
                    if (4 * (sdx * sdx + sdy * sdy) <= 121 || 4 * (edx * edx + edy * edy) <= 121)
                        hit = true;
                }
                if (hit && !in_run) { run_start = dx; in_run = true; }
                else if (!hit && in_run)
                {
                    dfu_display_rect(cx + run_start, cy + dy, dx - run_start, 1, true);
                    in_run = false;
                }
            }
            if (in_run)
                dfu_display_rect(cx + run_start, cy + dy, bound + 1 - run_start, 1, true);
        }
    }
    /* Inner crisp framing ring (2 px analytical annulus). */
    dfu_ring(cx, cy, 110, 2, true);
}

/* ---- Crisp MogoSC bitmap text renderers ---- */

static void dfu_blit_rows64(int x, int y, int w, int h, const uint64_t *rows, bool black)
{
    for (int row = 0; row < h; ++row)
    {
        uint64_t bits = rows[row];
        int col = 0;
        while (col < w)
        {
            while (col < w && !(bits & (1ull << col))) ++col;
            int start = col;
            while (col < w && (bits & (1ull << col))) ++col;
            if (col > start) dfu_display_rect(x + start, y + row, col - start, 1, black);
        }
    }
}

static void dfu_blit_rows32(int x, int y, int w, int h, const uint32_t *rows, bool black)
{
    for (int row = 0; row < h; ++row)
    {
        uint32_t bits = rows[row];
        int col = 0;
        while (col < w)
        {
            while (col < w && !(bits & (1u << col))) ++col;
            int start = col;
            while (col < w && (bits & (1u << col))) ++col;
            if (col > start) dfu_display_rect(x + start, y + row, col - start, 1, black);
        }
    }
}

static void dfu_blit_rows16(int x, int y, int w, int h, const uint16_t *rows, bool black)
{
    for (int row = 0; row < h; ++row)
    {
        uint16_t bits = rows[row];
        int col = 0;
        while (col < w)
        {
            while (col < w && !(bits & (1u << col))) ++col;
            int start = col;
            while (col < w && (bits & (1u << col))) ++col;
            if (col > start) dfu_display_rect(x + start, y + row, col - start, 1, black);
        }
    }
}

static int dfu_measure_ascii22(const char *s, int tracking)
{
    int w = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p)
    {
        if (*p < 32 || *p > 126) continue;
        if (w > 0) w += tracking;
        w += dfu_ascii22[*p - 32].advance;
    }
    return w;
}

static void dfu_draw_ascii22(int x, int y, const char *s, int tracking, bool black)
{
    bool first = true;
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p)
    {
        if (*p < 32 || *p > 126) continue;
        if (!first) x += tracking;
        first = false;
        const dfu_ascii22_t *g = &dfu_ascii22[*p - 32];
        dfu_blit_rows16(x, y, 16, 28, g->rows, black);
        x += g->advance;
    }
}

static int dfu_measure_mixed28(const char *s)
{
    int w = 0;
    while (*s)
    {
        unsigned char c = (unsigned char)*s;
        if (c >= 0xe0 && c < 0xf0 && s[1] && s[2]) { w += 28; s += 3; }
        else if (c == 0xc2 && (unsigned char)s[1] == 0xb7) { w += 14; s += 2; } /* middle dot · */
        else if (c >= 32 && c <= 126) { w += dfu_ascii22[c - 32].advance; ++s; }
        else ++s;
    }
    return w;
}

static void dfu_draw_mixed28(int x, int y, const char *s, bool black)
{
    while (*s)
    {
        unsigned char c = (unsigned char)*s;
        if (c >= 0xe0 && c < 0xf0 && s[1] && s[2])
        {
            for (unsigned i = 0; i < sizeof(dfu_labels) / sizeof(dfu_labels[0]); ++i)
            {
                if (!memcmp(s, dfu_labels[i].utf8, 3))
                {
                    dfu_blit_rows32(x, y, 28, 28, dfu_labels[i].rows, black);
                    break;
                }
            }
            x += 28;
            s += 3;
        }
        else if (c == 0xc2 && (unsigned char)s[1] == 0xb7)
        {
            dfu_disc(x + 7, y + 14, 2, black);
            x += 14;
            s += 2;
        }
        else if (c >= 32 && c <= 126)
        {
            const dfu_ascii22_t *g = &dfu_ascii22[c - 32];
            dfu_blit_rows16(x, y + 1, 16, 28, g->rows, black);
            x += g->advance;
            ++s;
        }
        else ++s;
    }
}

static void dfu_draw_title38_center(int cx, int y, const char *s)
{
    int count = 0;
    for (const char *p = s; *p; )
    {
        unsigned char c = (unsigned char)*p;
        if (c >= 0xe0 && c < 0xf0 && p[1] && p[2]) { ++count; p += 3; }
        else ++p;
    }
    int x = cx - count * 38 / 2;
    for (const char *p = s; *p; )
    {
        unsigned char c = (unsigned char)*p;
        if (c >= 0xe0 && c < 0xf0 && p[1] && p[2])
        {
            for (unsigned i = 0; i < sizeof(dfu_title38) / sizeof(dfu_title38[0]); ++i)
            {
                if (!memcmp(p, dfu_title38[i].utf8, 3))
                {
                    dfu_blit_rows64(x, y, 38, 38, dfu_title38[i].rows, true);
                    break;
                }
            }
            x += 38;
            p += 3;
        }
        else ++p;
    }
}

static void dfu_draw_percent_center(int cx, int y, unsigned percent)
{
    char buf[8];
    snprintf(buf, sizeof(buf), "%u", percent);
    int w = 0;
    for (const char *p = buf; *p; ++p)
        if (*p >= '0' && *p <= '9') w += dfu_digits64[*p - '0'].advance;
    w += 4 + dfu_pct34.advance;
    int x = cx - w / 2;
    for (const char *p = buf; *p; ++p)
    {
        if (*p >= '0' && *p <= '9')
        {
            const dfu_digit64_t *g = &dfu_digits64[*p - '0'];
            dfu_blit_rows64(x, y, 44, 64, g->rows, true);
            x += g->advance;
        }
    }
    x += 4;
    dfu_blit_rows32(x, y + 26, 32, 34, dfu_pct34.rows, true);
}

/* ---- Stage & target mapping ---- */

static const char *dfu_target_zh(const char *target, bool font_update)
{
    if (font_update) return "系统字体";
    if (!target) return "系统升级包";
    if (!strcmp(target, "Main firmware")) return "主程序镜像";
    if (!strcmp(target, "Resources")) return "系统资源";
    if (!strcmp(target, "ACPU")) return "副核固件";
    if (!strcmp(target, "Waveform")) return "波形数据";
    if (!strcmp(target, "DFU loader")) return "升级加载器";
    if (!strcmp(target, "Flash table")) return "分区引导表";
    return "固件镜像";
}

static void dfu_progress_panel(const char *phase, const char *target,
                               unsigned percent, bool font_update)
{
    if (percent > 100) percent = 100;
    const char *title = font_update ? "字体更新" : "系统升级";
    const char *stage_zh = "正在准备";
    const char *stage_en = "Preparing";
    int step_idx = 0;

    if (!strcmp(phase, "Preparing"))
    {
        stage_zh = "正在解压";
        stage_en = "Preparing Package";
        step_idx = 0;
    }
    else if (!strcmp(phase, "Checking"))
    {
        stage_zh = "正在检查";
        stage_en = "Checking Package";
        step_idx = 0;
    }
    else if (!strcmp(phase, "Writing"))
    {
        stage_zh = font_update ? "正在写入字体" : "正在写入固件";
        stage_en = font_update ? "Writing Font" : "Writing Firmware";
        step_idx = 1;
    }
    else if (!strcmp(phase, "Updating waveform"))
    {
        stage_zh = "正在更新波形";
        stage_en = "Updating Waveform";
        step_idx = 1;
    }
    else if (!strcmp(phase, "Verifying"))
    {
        stage_zh = "正在校验数据";
        stage_en = "Verifying Data";
        step_idx = 2;
    }
    else if (!strcmp(phase, "Update complete"))
    {
        stage_zh = font_update ? "字体更新完成" : "系统升级完成";
        stage_en = "Update Complete";
        step_idx = 3;
    }

    dfu_display_clear();

    /* Top Brand Eyebrow: MOGO only + crisp hairline + bold title */
    int brand_w = dfu_measure_ascii22("MOGO", 6);
    dfu_draw_ascii22(342 - brand_w / 2, 78, "MOGO", 6, true);
    dfu_display_rect(286, 118, 112, 2, true);
    dfu_draw_title38_center(342, 144, title);

    /* Concentric 1-bit Progress Ring with crisp center numerals */
    dfu_progress_ring(342, 410, 134, percent);
    dfu_draw_percent_center(342, 354, percent);
    int en_w = dfu_measure_ascii22(stage_en, 0);
    dfu_draw_ascii22(342 - en_w / 2, 434, stage_en, 0, true);

    /* Large stage title + solid black target pill */
    dfu_draw_title38_center(342, 582, stage_zh);

    char pill[64];
    if (step_idx == 3 && percent == 100)
        snprintf(pill, sizeof(pill), "4 / 4 · 即将自动重启");
    else
        snprintf(pill, sizeof(pill), "%d / 4 · %s", step_idx + 1, dfu_target_zh(target, font_update));
    int pill_tw = dfu_measure_mixed28(pill);
    int pill_w = pill_tw + 56;
    if (pill_w < 300) pill_w = 300;
    if (pill_w > 560) pill_w = 560;
    dfu_fill_round_rect(342 - pill_w / 2, 646, pill_w, 48, 24, true);
    dfu_draw_mixed28(342 - pill_tw / 2, 656, pill, false);

    /* Dotted separator */
    for (int x = 68; x < 616; x += 9)
        dfu_display_rect(x, 744, 3, 2, true);

    /* 4-Step Pipeline: 解压 — 写入 — 校验 — 完成 */
    static const char *const step_labels[4] = {"解压", "写入", "校验", "完成"};
    for (int i = 0; i < 4; ++i)
    {
        int cx = 126 + i * 144;
        bool done = (i < step_idx) || (percent == 100 && i == 3);
        bool curr = (i == step_idx) && !done;
        if (i < 3)
        {
            bool solid = (i < step_idx) || (percent == 100);
            if (solid)
            {
                dfu_display_rect(cx + 22, 811, 100, 3, true);
            }
            else
            {
                for (int dx = cx + 24; dx < cx + 120; dx += 12)
                    dfu_display_rect(dx, 811, 6, 2, true);
            }
        }
        if (done)
            dfu_blit_rows64(cx - 17, 812 - 17, 34, 34, dfu_badge_step_done, true);
        else if (curr)
            dfu_blit_rows64(cx - 19, 812 - 19, 38, 38, dfu_badge_step_curr, true);
        else
            dfu_blit_rows64(cx - 15, 812 - 15, 30, 30, dfu_badge_step_wait, true);
        int lw = dfu_measure_mixed28(step_labels[i]);
        dfu_draw_mixed28(cx - lw / 2, 846, step_labels[i], true);
    }

    /* Bottom Safety Notice Card */
    dfu_stroke_round_rect(52, 990, 580, 128, 24, 2);
    dfu_blit_rows64(100 - 19, 1054 - 19, 38, 38,
                    percent == 100 ? dfu_badge_ok : dfu_badge_alert, true);
    dfu_draw_mixed28(138, 1018, percent == 100 ? "更新已完成，即将自动重启" : "请保持供电 · 请勿拔出 TF 卡", true);
    dfu_draw_ascii22(138, 1060,
                     percent == 100 ? "Restarting into new firmware..." : "Keep power connected and TF card inserted",
                     0, true);
}
