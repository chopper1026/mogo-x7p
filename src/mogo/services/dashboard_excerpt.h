// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reading_state.h"

enum { EXCERPT_HISTORY=4, BOOK_EXCERPT_CAP=240, BOOK_EXCERPT_INTERVAL=4 };
typedef struct {
    uint32_t magic,crc,sequence;
    reading_owner_t owner;
    mogo_position_t pos;
    uint32_t end,history[EXCERPT_HISTORY];
    uint8_t pct,pages,reserved[2];
    char excerpt[BOOK_EXCERPT_CAP];
} dash_quote_t;

typedef struct {
    dash_quote_t value;
    uint32_t session;
    int slot;
    bool dirty,boundary;
    unsigned used,chars,units;
    char fragment[BOOK_EXCERPT_CAP];
} dash_excerpt_t;

// Load and flush under the storage lock. Observing a submitted frame never opens a file.
void dash_excerpt_load(dash_excerpt_t *,const reading_owner_t *,uint32_t session,const char *root);
void dash_excerpt_flush(dash_excerpt_t *,const reading_state_t *,const char *root);
bool dash_excerpt_matches(const dash_excerpt_t *,const reading_owner_t *,uint32_t session);
void dash_excerpt_observe(dash_excerpt_t *,mogo_position_t pos,uint32_t end,unsigned pct,
                          const char *text,size_t len,bool start,bool opening,bool forward);
