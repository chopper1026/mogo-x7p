// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
#include <stdbool.h>

/// 电量快照，UTC 秒与状态栏百分比。/ Battery snapshot in UTC seconds and displayed percent.
typedef struct {
    uint32_t utc; ///< 采样时间 / Sample time
    uint8_t level; ///< 剩余电量 / Remaining percentage
    uint8_t charging; ///< 充电中 / Charging
    uint8_t gap; ///< 与前点不连续 / Discontinuous from predecessor
    uint8_t reserved; ///< 保留为零 / Reserved zero
} power_point_t;

typedef struct {
    uint32_t start, end; ///< UTC 边界 / UTC boundaries
    int first, last; ///< 首尾电量，缺失为 -1 / Endpoint levels, -1 if missing
    unsigned used, gained; ///< 连续下降与上升的百分点 / Continuous drops and gains in percentage points
    int gap_delta; ///< 未观测区间的净变化 / Net change across unobserved intervals
    bool gap, measured; ///< 存在中断、存在连续记录 / Contains gap, contains measured intervals
} power_period_t;

/// 仅主任务借用，下一次采样前有效。/ Main task only, borrowed until the next sample.
typedef struct {
    power_period_t period[24]; ///< 分时或分日 / Hourly or daily
    int zone_minutes;
    int count, level; ///< 时段数与当前电量 / Period count and current percentage
    bool measured, has_gap; ///< 连续区间与间隔是否存在 / Presence of samples and gaps
    unsigned used; ///< 累计耗电百分点 / Total percentage points used
    const power_point_t *points; ///< 按时间递增的观测点 / Chronological observations
    int length; ///< 观测点个数 / Observation count
    power_point_t live; ///< 未落盘的最新读数 / Latest in-memory reading
} power_view_t;

// UI thread only. Sources are cached board readings. Use -1 for an invalid level.
void power_history_sample(uint32_t ms,uint32_t utc,int level,bool charging);
void power_history_break(void);
void power_history_flush(uint32_t ms);
void power_history_view(power_view_t *view,bool week,uint32_t utc,int zone_minutes);
