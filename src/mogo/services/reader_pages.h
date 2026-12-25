// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reading_state.h"
#include "app/reader.h"

typedef struct {
    mogo_type_t style;
    uint32_t chapter,start,end,revision,session;
    uint32_t cursor,seen,total,step,used,capacity,*samples;
    uint32_t page,left,right;
    bool failed;
} reader_pages_t;
void reader_pages_clear(reader_pages_t *pages);
/* Cache lifetime is one open book. May count at most budget pages per call. */
unsigned reader_pages_query(reader_pages_t *,const reading_state_t *,const mogo_page_source_t *,
                            mogo_position_t,mogo_type_t,mogo_glyph_fn,unsigned budget);
