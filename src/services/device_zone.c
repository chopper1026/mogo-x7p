// SPDX-License-Identifier: Apache-2.0
// City conversion and 2024–2099 transition table from the E4P time service.
// 离线换算，不改进程 TZ、系统时钟或 RTC。/ Offline conversion; never mutate process TZ, system clock or RTC.
#include "device_zone.h"


typedef struct { uint16_t first, count; } zone_span_t;
#include "zone_data.inc"
_Static_assert(sizeof(spans) / sizeof(*spans) == ZONE_CITIES, "zone data mismatch");
int device_zone_minutes(uint8_t id, int64_t utc) {
    if (id >= ZONE_CITIES) id = ZONE_BEIJING;
    // 高位为 UTC 刻钟，低七位为从 UTC-12 起的刻钟数。/ Upper bits: UTC quarter-hours; low seven: quarters above UTC-12.
    zone_span_t span = spans[id];
    unsigned lo = span.first, hi = lo + span.count;
    const int64_t quarter = utc / 900;
    while (lo + 1 < hi) {
        unsigned mid = (lo + hi) / 2;
        if ((transitions[mid] >> 7) <= quarter) lo = mid;
        else hi = mid;
    }
    return ZONE_MIN + (int)(transitions[lo] & 127) * 15;
}

bool device_zone_to_utc(uint8_t id, int64_t civil, int64_t *utc) {
    if (!utc || id >= ZONE_CITIES || civil < 1703980800 || civil >= 4102531200LL) return false;
    // 两侧偏移逐一反算并回验，不能把夏令时缺口悄悄归一化。/ Round-trip both offsets without silently normalizing DST gaps.
    for (int side = -1; side <= 1; side += 2) {
        int minutes = device_zone_minutes(id, civil + side * 86400);
        int64_t candidate = civil - minutes * 60;
        if (device_zone_minutes(id, candidate) == minutes) {
            *utc = candidate;
            return true;
        }
    }
    return false;
}
