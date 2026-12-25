/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-FileCopyrightText: 2026 chopper1026
 * SPDX-License-Identifier: Apache-2.0
 *
 * Pure E4P grid model and portable B1 serialization.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    APP_HOME_WIDGET_READING = 0,
    APP_HOME_WIDGET_WEATHER = 1,
    APP_HOME_WIDGET_EMPTY = 2,
    APP_HOME_WIDGET_JOURNAL = 3,
    APP_HOME_WIDGET_MINI_LIBRARY = 4,
    APP_HOME_WIDGET_TYPE_COUNT = 5,
} app_home_widget_t;

enum { APP_HOME_SLOT_TOP, APP_HOME_SLOT_BOTTOM, APP_HOME_SLOT_COUNT };

enum {
    APP_HOME_GRID_COLS = 2,
    APP_HOME_GRID_ROWS = 4,
    APP_HOME_GRID_CELLS = APP_HOME_GRID_COLS * APP_HOME_GRID_ROWS,
    APP_HOME_GRID_MAX_ITEMS = APP_HOME_GRID_CELLS,
    APP_HOME_GRID_STR_CAP = 20, ///< "B1" + 至多 8 项×2 字符 + NUL / "B1" + up to 8 items x 2 chars + NUL
};

typedef enum {
    APP_HOME_PRESET_ALL_IN_ONE = 0, ///< 全能四件套（新机默认） / All-in-one four widgets (default)
    APP_HOME_PRESET_STAGGERED = 1,  ///< 错落四件套 / Staggered Bento four widgets
    APP_HOME_PRESET_DUAL_COL = 2,   ///< 双栏四件套 / Dual-column four widgets
    APP_HOME_PRESET_CLASSIC = 3,    ///< 经典双大卡 / Classic two large cards
    APP_HOME_PRESET_COUNT = 4,
} app_home_preset_t;

typedef struct {
    app_home_widget_t widget; ///< 实际组件（不含 EMPTY） / Real widget (never EMPTY)
    uint8_t col;              ///< 起始列 0..1 / Starting column 0..1
    uint8_t row;              ///< 起始行 0..3 / Starting row 0..3
    uint8_t w;                ///< 跨列 1..2 / Column span 1..2
    uint8_t h;                ///< 跨行 1..2 / Row span 1..2
} app_home_grid_item_t;

typedef struct {
    uint8_t count;
    app_home_grid_item_t items[APP_HOME_GRID_MAX_ITEMS];
} app_home_grid_t;

typedef enum {
    APP_HOME_READING_STYLE_EDITORIAL = 0, ///< 书刊样式 / Editorial book spread
    APP_HOME_READING_STYLE_GALLERY = 1,   ///< 画廊样式 / Cover-first gallery
    APP_HOME_READING_STYLE_LAYERED = 2,   ///< 叠层样式 / Overlapping ink band
    APP_HOME_READING_STYLE_COUNT = 3,
} app_home_reading_style_t;

typedef enum {
    APP_HOME_CARD_STYLE_SOFT = 0,  ///< 细灰圆角（默认：R=20 + 1px 淡灰细边框）/ Soft rounded border (default)
    APP_HOME_CARD_STYLE_PAPER = 1, ///< 纸雕浮影（R=10 + 2px 实线墨框 + 6px 渐淡纸影）/ Tactile paper lift
    APP_HOME_CARD_STYLE_NONE = 2,  ///< 无边框（纯白圆角卡面，无描边、无阴影）/ Borderless (no stroke, no shadow)
    APP_HOME_CARD_STYLE_COUNT = 3,
} app_home_card_style_t;


/// 校验网格合法性：越界、重叠、非实组件、重复组件均拒绝。/ Validate bounds, overlap, real widget IDs and uniqueness.
bool app_home_grid_valid(const app_home_grid_t *grid);
/// 生成内置 Bento 预设模板。/ Populate a built-in Bento layout preset.
void app_home_grid_preset(app_home_preset_t preset, app_home_grid_t *out);
/// 编码网格为紧凑 ASCII 串（"B1..."），用于 NVS 与 v71 备份。/ Encode grid into compact ASCII ("B1...") for NVS and v71 backups.
bool app_home_grid_encode(const app_home_grid_t *grid, char out[APP_HOME_GRID_STR_CAP]);
/// 解码并校验网格字符串。/ Decode and validate an encoded grid string.
bool app_home_grid_decode(const char *encoded, app_home_grid_t *out);
/// 将合法的旧版 home_regions 字节无损映射为至多两个 2×2 项。/ Losslessly project a valid legacy home_regions byte to up to two 2x2 items.
bool app_home_grid_from_legacy_value(uint8_t legacy_regions, app_home_grid_t *out);

/// 查找指定组件在网格中的索引，不存在返回 -1。/ Return item index for widget, or -1 if absent.
int app_home_grid_find_widget(const app_home_grid_t *grid, app_home_widget_t widget);
/// 查找覆盖 (col, row) 的组件索引，空位返回 -1。/ Return item index covering (col, row), or -1 if empty.
int app_home_grid_item_at_cell(const app_home_grid_t *grid, unsigned col, unsigned row);
/// 计算忽略 ignore_index 项后的 8 位占用掩码（bit = row*2 + col）。/ Return 8-bit occupancy mask excluding ignore_index.
uint8_t app_home_grid_mask_except(const app_home_grid_t *grid, int ignore_index);
/// 检查忽略 ignore_index 项后 (col, row, w, h) 是否完全合法且无重叠。/ Check if (col, row, w, h) fits without overlap.
bool app_home_grid_can_place(const app_home_grid_t *grid, int ignore_index,
                             unsigned col, unsigned row, unsigned w, unsigned h);

/// 纯规划：改变第 index 项尺寸（严格防重叠，越界/轻碰时自动贴边微移）。/ Pure resize planner with edge-nudge and strict anti-overlap.
bool app_home_grid_plan_resize(const app_home_grid_t *grid, unsigned index,
                               unsigned new_w, unsigned new_h, app_home_grid_t *out);
/// 纯规划：将第 index 项移向 (target_col, target_row)；若命中同尺寸项则一键互换。/ Pure move planner with same-size swap.
bool app_home_grid_plan_move(const app_home_grid_t *grid, unsigned index,
                             unsigned target_col, unsigned target_row, app_home_grid_t *out);
/// 纯规划：在 (col, row) 附近添加唯一组件。/ Pure add planner placing a unique widget covering (col, row).
bool app_home_grid_plan_add(const app_home_grid_t *grid, app_home_widget_t widget,
                            unsigned col, unsigned row, unsigned w, unsigned h, app_home_grid_t *out);
/// 纯规划：移除第 index 项。/ Pure remove planner deleting item at index.
bool app_home_grid_plan_remove(const app_home_grid_t *grid, unsigned index, app_home_grid_t *out);

bool app_home_components_value_valid(uint8_t value);
