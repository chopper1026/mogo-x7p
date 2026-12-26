// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum {
    PD_NONE, PD_DISABLED, PD_BOARD, PD_TOUCH, PD_GUARD, PD_POWER, PD_STORAGE,
    PD_SERVICE, PD_INPUT, PD_KEY, PD_ACTIVITY, PD_TIMEOUT, PD_CLOCK, PD_BATTERY,
    PD_BT, PD_WIFI, PD_WALLPAPER, PD_DISPLAY, PD_INTERRUPTED
} power_block_t;

// UI-owned snapshot of the most recent lock cycle. Zero mV means unavailable.
typedef struct {
    uint32_t read_s, read_idle_s, read_returns, lock_s, timeout_s, delay_s, sleep_s;
    uint32_t lock_queue_ms,lock_paint_ms,lock_present_ms;
    bool lock_key,lock_frame_ok;
    uint32_t deep_returns, timer_wakes, attempts, resets;
    unsigned read_mv, lock_mv, before_mv, wake_mv;
    int read_pct, lock_pct, light;
    bool wifi, bluetooth, usb, entered, tf_off, ready;
    power_block_t block;
    int error;
} power_diagnostic_t;
