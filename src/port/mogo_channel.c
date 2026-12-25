// SPDX-License-Identifier: GPL-3.0-only
#include "weather_http.h"
#include "component_origin.h"
#define CHANNEL "X7P-WEATHER-HOST="
const char mogo_channel_id[]=CHANNEL COMPONENT_HOST;
const char *component_host(void) { return mogo_channel_id+sizeof(CHANNEL)-1; }
bool component_signed(void) { return true; }
