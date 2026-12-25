// SPDX-License-Identifier: GPL-3.0-only
#pragma once
/* Timers belong to the synchronous UI operation. Nested times are inclusive.
 * Keep the storage and parser layers independent of the board tick source. */
#ifdef MOGO_BOOK_TRACE
#include <stdint.h>
enum book_phase {
    BT_STATE, BT_IDENTIFY, BT_PROGRESS, BT_MARKS, BT_SOURCE, BT_ZIP, BT_SPINE, BT_NAV, BT_TEXT,
    BT_BIND, BT_EXCERPT, BT_HIGHLIGHTS, BT_ENGINE, BT_RECENT, BT_CHECKPOINT, BT_WAIT,
    BT_FLUSH, BT_SNIPPET, BT_DAYS, BT_JOURNAL, BT_RELEASE, BT_COUNT
};
uint32_t book_clock(void);
void book_accumulate(enum book_phase phase,uint32_t start);
#define book_start(key) uint32_t book_start_##key=book_clock()
#define book_stop(key) book_accumulate(BT_##key,book_start_##key)
#else
#define book_start(key) ((void)0)
#define book_stop(key) ((void)0)
#endif
