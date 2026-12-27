// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "boards/battery/battery.h"
#include "boards/board_pm.h"
#include "services/power_diagnostic.h"

// The pinned battery_epd worker samples at 60 s above 3600 mV unplugged,
// 30 s below that and 10 s on USB. Allow scheduling and ADC latency.
static inline int history_level(const battery_snapshot_t *b,rt_tick_t now) {
    if (!b->running || !b->percentage_valid || !b->charge_valid || !b->voltage_valid ||
        (unsigned)b->percentage>100) return -1;
    unsigned limit=b->usb_present?30u:b->voltage_mv>3600u?65u:35u;
    return (rt_tick_t)(now-b->last_success_tick)<=limit*RT_TICK_PER_SECOND?b->percentage:-1;
}

static inline void power_record_sleep(power_diagnostic_t *d,const board_pm_stats_t *start,
                                      const board_pm_stats_t *end) {
    // The board accounts for the policy window on exit, before storage and
    // radio retries. The LPTIM1 counter resets on each system sleep.
    d->sleep_s=(uint32_t)((end->deep_sleep_ms-start->deep_sleep_ms)/1000u);
    d->deep_returns=end->deep_returns-start->deep_returns;
    d->timer_wakes=end->timer_wakes;
}

void native_power_reading(uint32_t now,const battery_snapshot_t *b,int level);
/* True requests immediate shutdown after the lock checkpoint. */
bool native_power_lock_changed(bool locked);
void native_power_lock_release(uint32_t released);
void native_power_lock_frame(uint32_t painted,bool success);
const power_diagnostic_t *native_power_diagnostic(void);
