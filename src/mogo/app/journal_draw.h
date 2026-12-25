/*
 * SPDX-FileCopyrightText: 2026 chopper1026
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * 中文：阅读统计纯绘制（瑞士极简编辑风 4bpp 图表、首页卡片、月历/图表/书籍与单书详情）及统一几何命中。
 * English: Pure reading-stats painting (Swiss editorial 4bpp charts, Home widget, calendar/chart/books and book detail) and shared hit-testing.
 */
#pragma once
#include "reader_paint.h"
#include "services/reading_journal_model.h"

typedef enum {
    READING_STATS_TAB_CALENDAR = 0, ///< 月历与按日/按月书单 / Calendar & daily/monthly books
    READING_STATS_TAB_CHART = 1,    ///< 大屏多维统计图表 / Full-screen charts
    READING_STATS_TAB_BOOKS = 2,    ///< 全部已读书籍列表 / All-books list
} reading_stats_tab_t;

typedef enum {
    READING_STATS_METRIC_DURATION = 0, ///< 阅读时长 / Reading duration
    READING_STATS_METRIC_TURNS = 1,    ///< 翻页次数 / Page turns
} reading_stats_metric_t;

typedef enum {
    READING_STATS_RANGE_14D = 0, ///< 近14天（热力图为近16周） / Last 14 days (or 16 weeks for heatmap)
    READING_STATS_RANGE_30D = 1, ///< 近30天（热力图为今年12月） / Last 30 days (or current year for heatmap)
    READING_STATS_RANGE_12M = 2, ///< 近12个月汇总 / Last 12 months
} reading_stats_range_t;

typedef struct {
    reading_stats_tab_t tab;
    bool book_detail_open;
    uint32_t cal_month;
    unsigned cal_selected_day;
    bool cal_show_month_books;
    unsigned cal_page;
    reading_stats_style_t chart_style;
    reading_stats_metric_t chart_metric;
    reading_stats_range_t chart_range;
    reading_stats_book_sort_t book_sort;
    unsigned book_page;
    uint32_t detail_month;
    unsigned detail_day;
} reading_stats_ui_state_t;

typedef enum {
    UI_STATS_HIT_NONE = 0,
    UI_STATS_HIT_HOME,
    UI_STATS_HIT_BACK,
    UI_STATS_HIT_TAB,
    UI_STATS_HIT_MONTH_PREV,
    UI_STATS_HIT_MONTH_NEXT,
    UI_STATS_HIT_CAL_DAY,
    UI_STATS_HIT_CAL_MODE,
    UI_STATS_HIT_PAGE_PREV,
    UI_STATS_HIT_PAGE_NEXT,
    UI_STATS_HIT_OPEN_BOOK_DETAIL,
    UI_STATS_HIT_CHART_STYLE,
    UI_STATS_HIT_CHART_METRIC,
    UI_STATS_HIT_CHART_RANGE,
    UI_STATS_HIT_BOOK_SORT,
    UI_STATS_HIT_DETAIL_MONTH_PREV,
    UI_STATS_HIT_DETAIL_MONTH_NEXT,
    UI_STATS_HIT_DETAIL_DAY,
    UI_STATS_HIT_OPEN_READER,
} ui_reading_stats_hit_kind_t;

typedef struct {
    ui_reading_stats_hit_kind_t kind;
    unsigned value;
    uint64_t book_id;
} ui_reading_stats_hit_t;

/// 首页阅读统计组件纯绘制（兼容 Bento 2×2/2×1/1×2/1×1 四种尺寸），支持热力图/柱状图/趋势曲线三种风格。
/// Pure Home widget (Bento 2x2/2x1/1x2/1x1) supporting heatmap, bar chart and trend curve styles.
void ui_reading_journal_widget(mogo_canvas_t *fb,bool english, mogo_rect_t region, const reading_journal_model_t *model,
                               const reading_journal_date_t *today, reading_stats_style_t style,
                               const char *notice);

/// 首页组件右上角样式胶囊命中：命中返回 0..2，否则返回 -1。
/// Hit-test the Home widget's style pill: returns 0..2 on hit, or -1 otherwise.
int ui_reading_journal_widget_style_hit(mogo_rect_t region, int x, int y);

/// 全屏阅读统计详情页纯绘制（月历 / 图表 / 书籍 / 单书统计详情）。
/// Pure full-screen Reading Stats rendering (Calendar / Chart / Books / Book Detail).
void ui_reading_stats_detail(mogo_canvas_t *fb,bool english, const reading_stats_ui_state_t *st,
                             const reading_journal_model_t *model,
                             const reading_stats_month_t *cal_month,
                             const reading_stats_book_detail_t *book_detail,
                             const reading_journal_date_t *today,
                             bool card_ready, const char *notice);

/// 全屏阅读统计详情页统一几何命中。/ Unified hit-test matching ui_reading_stats_detail().
ui_reading_stats_hit_t ui_reading_stats_hit(const reading_stats_ui_state_t *st,
                                            const reading_journal_model_t *model,
                                            const reading_stats_month_t *cal_month,
                                            const reading_stats_book_detail_t *book_detail,
                                            const reading_journal_date_t *today,
                                            bool card_ready, int x, int y);
