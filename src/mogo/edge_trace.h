// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#ifdef MOGO_TURN_TRACE
/* Values are part of the engineering CSV format. All memory counts are bytes.
 * gate/mapfree are the actual values compared, not later heap samples. */
enum edge_reason {
    EDGE_NONE = 0, EDGE_END, EDGE_READY, EDGE_LOCK, EDGE_SOURCE,
    EDGE_STOP, EDGE_LOW_ZIP, EDGE_ZIP, EDGE_MISMATCH, EDGE_ENTRY,
    EDGE_LAYOUT, EDGE_LOW_MAP, EDGE_MAP, EDGE_STAGED, EDGE_ART,
    EDGE_RETRY_PAGE, EDGE_INVALID
};
typedef struct {
    unsigned reason, gate, mapfree, other, returning, need, cached;
} edge_probe_t;
#define EDGE_NOTE(engine, value) ((engine)->probe.reason = (value))
#else
#define EDGE_NOTE(engine, value) ((void)0)
#endif
