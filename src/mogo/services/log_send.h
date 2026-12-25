// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
#include <stdbool.h>
typedef enum { SEND_IDLE,SEND_CONFIRM,SEND_ACTIVE,SEND_DONE,SEND_CANCELLED,SEND_INVALID,
               SEND_CARD,SEND_OFFLINE,SEND_BUSY,SEND_FAILED,SEND_EMPTY,SEND_WRITE_ERROR,SEND_FULL } log_send_phase_t;
typedef struct {
    log_send_phase_t phase;
    uint32_t size,sent,session;
    char code[10];
    bool size_updated;
} log_send_view_t;
bool log_send_available(void);
bool log_send_busy(void);
void log_send_cancel(void);
void log_send_start(uint32_t session,uint32_t bytes);
void log_send_poll(log_send_view_t *view);
void log_send_last(char code[10]);
