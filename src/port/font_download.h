// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#define RECOMMENDED_FONT "LXGWNeoXiHeiScreen.ttf"

bool font_download_start(void);
void font_download_cancel(void);
bool font_download_busy(void);
unsigned font_download_kib(void);
bool font_download_success(void);
