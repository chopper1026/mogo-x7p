/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：电源使用情况子页纯绘制与点击命中接口。
 * English: Pure renderer and hit-testing interface for the battery usage sub-page.
 */
#pragma once
#include "display/canvas.h"
#include "services/power_history.h"
#include "services/power_diagnostic.h"

/// 内容区与局部图表刷新边界，供设置页局部刷新共用。/ Content and chart refresh bounds shared with Settings.
enum {
    UI_POWER_USAGE_CONTENT_TOP = 188,
    UI_POWER_USAGE_CHARTS_TOP = 428,
    UI_POWER_USAGE_CONTENT_BOTTOM = 1084,
};

/// 时间范围和选中列。/ Range and selected column.
typedef struct {
    bool week; ///< 近七日 / Seven days
    int selected; ///< 从左到右的列号 / Column from left
} ui_power_selection_t;

/// 命中分段栏、图表和箭头。/ Hit-test range tabs, plots and arrows.
bool ui_power_usage_tap(ui_power_selection_t *selection, int x, int y);
/// 只绘制题头和底栏之间的内容。/ Paint content between header and navigation only.
void ui_power_usage_draw(mogo_canvas_t *fb, const power_view_t *view, int selected, bool charts_only, bool english);

bool ui_power_diagnostic_hit(int x,int y);
void ui_power_diagnostic_draw(mogo_canvas_t *fb,const power_diagnostic_t *d,int level,unsigned mv,bool en);
