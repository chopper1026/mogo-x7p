// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#define RECOMMENDED_FONT "LXGWNeoXiHeiScreen.ttf"

typedef enum {
    FONT_NET_WAIT, FONT_NET_TIME, FONT_NET_CONNECT, FONT_NET_TRANSFER, FONT_NET_VERIFY,
    FONT_NET_OFFLINE, FONT_NET_CLOCK, FONT_NET_TLS, FONT_NET_CARD, FONT_NET_INVALID,
    FONT_NET_FAILED, FONT_NET_CANCELLED, FONT_NET_DONE
} font_download_stage_t;

font_download_stage_t font_download_stage(void);
unsigned font_download_mirror(void);
unsigned font_download_percent(void);
bool font_download_start(void);
void font_download_cancel(void);
bool font_download_busy(void);
unsigned font_download_kib(void);
bool font_download_success(void);
