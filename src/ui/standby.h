// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>

/* The last three settings share a row in the device UI. */
typedef enum {
    STANDBY_OFF, STANDBY_SLEEP, STANDBY_10, STANDBY_30, STANDBY_60, STANDBY_COUNT
} standby_mode_t;

static inline unsigned standby_minutes(unsigned mode)
{
    static const unsigned char minutes[STANDBY_COUNT] = {0, 0, 10, 30, 60};
    return mode < STANDBY_COUNT ? minutes[mode] : 0;
}

static inline const char *standby_label(unsigned mode, bool english)
{
    static const char *const labels[STANDBY_COUNT][2] = {
        {"关机", "Power off"}, {"休眠", "Sleep"},
        {"休眠后关机 · 10 分钟", "Sleep then off · 10 min"},
        {"休眠后关机 · 30 分钟", "Sleep then off · 30 min"},
        {"休眠后关机 · 60 分钟", "Sleep then off · 60 min"}
    };
    return labels[mode < STANDBY_COUNT ? mode : STANDBY_SLEEP][english];
}
