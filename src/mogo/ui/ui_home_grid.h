/*
 * SPDX-FileCopyrightText: 2026 chopper1026
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * 中文：首页 2×4 Bento 网格纯几何与卡片尺寸分类原语，供首页与各组件绘制/命中共享。
 * English: Pure 2x4 Home Bento grid geometry and card-size classification shared by Home and widget renderers.
 */
#pragma once
#include "display/canvas.h"
#include "ui_nav_layout.h"
#include <stdbool.h>

enum {
    UI_HOME_GRID_TOP = 168,
    UI_HOME_GRID_BOTTOM = UI_NAV_TOP,
    UI_HOME_GRID_COLS = 2,
    UI_HOME_GRID_ROWS = 4,
    UI_HOME_GRID_MARGIN_X = 28,
    UI_HOME_GRID_MARGIN_Y = 12,
    UI_HOME_GRID_GAP = 16,
    UI_HOME_GRID_CELL_W = 306,
    UI_HOME_GRID_CELL_H = 218,
    UI_HOME_CARD_RADIUS_SOFT = 20,
    UI_HOME_CARD_BORDER_SOFT = 0x90,
    UI_HOME_CARD_RADIUS_PAPER = 10,
    UI_HOME_CARD_SHADOW_PAPER = 6,
    UI_HOME_CARD_BORDER_PAPER = 0x20,
    UI_HOME_CARD_RADIUS = UI_HOME_CARD_RADIUS_SOFT,
    UI_HOME_CARD_SHADOW = UI_HOME_CARD_SHADOW_PAPER,
    UI_HOME_CARD_BORDER_GRAY = UI_HOME_CARD_BORDER_SOFT,
};

typedef enum {
    UI_HOME_CARD_STYLE_SOFT = 0,  ///< 细灰圆角（默认：R=20 + 1px 淡灰细边框）/ Soft rounded border (default)
    UI_HOME_CARD_STYLE_PAPER = 1, ///< 纸雕浮影（R=10 + 2px 实线墨框 + 6px 渐淡纸影）/ Tactile paper lift
    UI_HOME_CARD_STYLE_NONE = 2,  ///< 无边框（纯白圆角卡面，无描边、无阴影）/ Borderless (no stroke, no shadow)
    UI_HOME_CARD_STYLE_COUNT = 3,
} ui_home_card_style_t;

_Static_assert(UI_HOME_GRID_MARGIN_X * 2 + UI_HOME_GRID_COLS * UI_HOME_GRID_CELL_W +
               (UI_HOME_GRID_COLS - 1) * UI_HOME_GRID_GAP == 684,
               "Home grid horizontal fit");
_Static_assert(UI_HOME_GRID_TOP + UI_HOME_GRID_MARGIN_Y * 2 + UI_HOME_GRID_ROWS * UI_HOME_GRID_CELL_H +
               (UI_HOME_GRID_ROWS - 1) * UI_HOME_GRID_GAP == UI_HOME_GRID_BOTTOM,
               "Home grid vertical fit");

typedef enum {
    UI_HOME_SIZE_1X1 = 0, ///< 小方卡 (306x218) / Small square card
    UI_HOME_SIZE_2X1 = 1, ///< 横条卡 (628x218) / Wide horizontal bar
    UI_HOME_SIZE_1X2 = 2, ///< 竖长卡 (306x452) / Tall vertical card
    UI_HOME_SIZE_2X2 = 3, ///< 大主卡 (628x452 或兼容 684x472) / Large main card
} ui_home_card_size_t;

/// 计算网格放置项 (col, row, w, h) 对应的屏幕像素卡片外框。
/// Compute the screen pixel rectangle for a grid placement (col, row, w, h).
static inline mogo_rect_t ui_home_grid_rect(unsigned col, unsigned row, unsigned w, unsigned h) {
    if (w < 1u) w = 1u;
    if (h < 1u) h = 1u;
    return (mogo_rect_t){
        .x = UI_HOME_GRID_MARGIN_X + (int)col * (UI_HOME_GRID_CELL_W + UI_HOME_GRID_GAP),
        .y = UI_HOME_GRID_TOP + UI_HOME_GRID_MARGIN_Y + (int)row * (UI_HOME_GRID_CELL_H + UI_HOME_GRID_GAP),
        .w = (int)w * UI_HOME_GRID_CELL_W + ((int)w - 1) * UI_HOME_GRID_GAP,
        .h = (int)h * UI_HOME_GRID_CELL_H + ((int)h - 1) * UI_HOME_GRID_GAP,
    };
}

/// 返回指定卡片边框样式的圆角半径。/ Return corner radius for a card border style.
static inline int ui_home_card_radius_for(uint8_t style) {
    return style == UI_HOME_CARD_STYLE_PAPER ? UI_HOME_CARD_RADIUS_PAPER : UI_HOME_CARD_RADIUS_SOFT;
}

/// 返回指定卡片边框样式的右下纸影厚度（像素）。/ Return bottom-right shadow thickness in pixels for a card style.
static inline int ui_home_card_shadow_for(uint8_t style) {
    return style == UI_HOME_CARD_STYLE_PAPER ? UI_HOME_CARD_SHADOW_PAPER : 0;
}

/// 按指定卡片样式返回扣除右下纸影偏移后的卡面绘制矩形（严格位于网格槽内）。
/// Return the card face rectangle inside a slot for a given style after reserving any shadow offset.
static inline mogo_rect_t ui_home_card_face_rect_for(mogo_rect_t r, uint8_t style) {
    const int sh = ui_home_card_shadow_for(style);
    return (mogo_rect_t){
        .x = r.x,
        .y = r.y,
        .w = (sh > 0 && r.w > sh) ? r.w - sh : r.w,
        .h = (sh > 0 && r.h > sh) ? r.h - sh : r.h,
    };
}

/// 判断局部坐标 (lx, ly) 是否落在圆角矩形内部（按像素中心圆方程 dx²+dy² <= r²+r，平滑无折角凹坑）。
/// Test whether local point (lx, ly) lies inside a rounded rectangle using pixel-center circle math (dx^2+dy^2 <= r^2+r).
static inline bool ui_home_card_in_round_rect(int lx, int ly, int w, int h, int radius) {
    if (lx < 0 || ly < 0 || lx >= w || ly >= h) return false;
    if (radius <= 0) return true;
    int r = radius;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    int dx = 0, dy = 0;
    if (lx < r) dx = r - lx;
    else if (lx > w - 1 - r) dx = lx - (w - 1 - r);
    if (ly < r) dy = r - ly;
    else if (ly > h - 1 - r) dy = ly - (h - 1 - r);
    return dx * dx + dy * dy <= r * r + r;
}

/// 根据渲染矩形宽高判定四种标准尺寸档位。
/// Classify a widget rendering rectangle into one of the four Bento card sizes.
static inline ui_home_card_size_t ui_home_card_size_for_rect(mogo_rect_t r) {
    const bool wide = r.w >= 450;
    const bool tall = r.h >= 340;
    if (wide && tall) return UI_HOME_SIZE_2X2;
    if (wide) return UI_HOME_SIZE_2X1;
    if (tall) return UI_HOME_SIZE_1X2;
    return UI_HOME_SIZE_1X1;
}

/// 将屏幕触控点映射到 2×4 网格单元坐标（含半个沟槽容差，便于点击）。
/// Map a screen tap coordinate to a 2x4 grid cell (including half-gutter tolerance).
static inline bool ui_home_grid_hit_cell(int x, int y, unsigned *out_col, unsigned *out_row) {
    if (x < UI_HOME_GRID_MARGIN_X - 8 || x >= 684 - (UI_HOME_GRID_MARGIN_X - 8)) return false;
    if (y < UI_HOME_GRID_TOP || y >= UI_HOME_GRID_BOTTOM) return false;
    const int pitch_x = UI_HOME_GRID_CELL_W + UI_HOME_GRID_GAP;
    const int pitch_y = UI_HOME_GRID_CELL_H + UI_HOME_GRID_GAP;
    int rx = x - UI_HOME_GRID_MARGIN_X + UI_HOME_GRID_GAP / 2;
    int ry = y - (UI_HOME_GRID_TOP + UI_HOME_GRID_MARGIN_Y) + UI_HOME_GRID_GAP / 2;
    if (rx < 0) rx = 0;
    if (ry < 0) ry = 0;
    unsigned col = (unsigned)(rx / pitch_x);
    unsigned row = (unsigned)(ry / pitch_y);
    if (col >= UI_HOME_GRID_COLS) col = UI_HOME_GRID_COLS - 1u;
    if (row >= UI_HOME_GRID_ROWS) row = UI_HOME_GRID_ROWS - 1u;
    if (out_col) *out_col = col;
    if (out_row) *out_row = row;
    return true;
}
