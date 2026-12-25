// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { ZONE_BEIJING=0, ZONE_CITIES=32, ZONE_CUSTOM=32, ZONE_MIN=-720, ZONE_MAX=840 };
int device_zone_minutes(uint8_t id,int64_t utc);
bool device_zone_to_utc(uint8_t id,int64_t civil,int64_t *utc);
