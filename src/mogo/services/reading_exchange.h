// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reading_state.h"

enum { RX_LIMIT=8192 };
typedef enum { RX_SCAN, RX_HASH, RX_MATCH, RX_MERGE, RX_FINISH } rx_stage_t;
typedef struct {
    rx_stage_t stage;
    unsigned scanned, candidates, hashed, matched, completed, updated;
} rx_progress_t;

/* The caller supplies an authenticated, encrypted stream after foreground consent.
 * Exact-length read/write. No I/O callback runs under the storage lock. */
typedef struct {
    void *ctx;
    bool (*io)(void *ctx,void *data,size_t n,bool send);
    bool (*cancelled)(void *ctx);
    void (*checkpoint)(void *ctx);
    void (*progress)(void *ctx,const rx_progress_t *progress);
    const char *root,*internal,*card;
    uint32_t session;
    bool host;
} rx_link_t;
bool reading_exchange(const rx_link_t *link,rx_progress_t *progress);
