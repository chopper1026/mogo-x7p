// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reading_state.h"

enum { HL_QUOTE=4096, HL_NOTE=500, HL_TITLE=96 };
typedef struct {
    uint32_t chapter,start,end,quote,note;
    char title[HL_TITLE],date[20];
} hl_entry_t;
typedef struct {
    uint32_t magic,version,size,crc,count,slot,previous_size,previous_crc,synced;
    reading_owner_t owner;
    hl_entry_t entries[];
} hl_index_t;
typedef struct {
    hl_index_t *index;
    char path[160],folder[100],title[128],output[320];
    uint8_t *selection;
    unsigned selected;
    bool error,pending;
} highlights_t;
static inline unsigned hl_count(const highlights_t *h) { return h->index?h->index->count:0; }
static inline const char *hl_text(const hl_index_t *index,uint32_t at) { return (const char *)index+at; }
/* Caller holds storage lock. Ranges are half-open in the same space as
 * reading progress, independent of page, layout, or dictionary limits. */
void hl_open(highlights_t *h,const reading_state_t *book,const char *root);
void hl_close(highlights_t *h);
bool hl_retry(highlights_t *h,const reading_state_t *book);
bool hl_change(highlights_t *h,const reading_state_t *book,const mogo_page_source_t *src,
               uint32_t chapter,uint32_t start,uint32_t end,int replacing,unsigned *saved);
bool hl_note(highlights_t *h,const reading_state_t *book,unsigned index,const char *note);
bool hl_remove(highlights_t *h,const reading_state_t *book,unsigned index);

bool hl_begin_select(highlights_t *h);
void hl_end_select(highlights_t *h);
void hl_select(highlights_t *h,unsigned first,unsigned count);
bool hl_remove_selected(highlights_t *h,const reading_state_t *book);
