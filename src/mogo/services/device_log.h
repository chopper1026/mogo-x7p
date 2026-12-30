// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#include <stdint.h>

// Native UI thread only. No strings from the card, reader or network enter this API.
typedef enum { LOG_BOOT_INFO, LOG_PAGE_CHANGE, LOG_PANEL_FAILURE, LOG_FONT_FAILURE,
    LOG_SLEEP_START, LOG_RESUMED, LOG_STOPPING, LOG_HEARTBEAT, LOG_CARD_READY,
    LOG_SLEEP_REPORT, LOG_SLEEP_VOLTAGE, LOG_WIRELESS } device_event_t;
typedef struct {
    bool enabled, ready;
    uint32_t session, bytes, lines, dropped, errors;
} device_log_status_t;

void device_log_init(void);
bool device_log_enable(bool enable);
bool device_log_enabled(void);
void device_log_event(device_event_t event,int a,int b,int c);
void device_log_resume(uint32_t now,bool user);
void device_log_tick(uint32_t now,int percent,bool charging);
void device_log_flush(void);
device_log_status_t device_log_status(void);
bool device_log_clear(uint32_t session);
