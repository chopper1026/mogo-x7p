// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reading_journal_model.h"
#include "reading_state.h"

typedef struct { uint32_t month,slot,crc; } journal_ref_t;
typedef struct {
    reading_journal_model_t model;
    reading_journal_date_t today;
    reading_stats_month_t viewed,tail;
    reading_stats_book_detail_t detail;
    journal_ref_t refs[READING_STATS_MAX_MONTHS];
    unsigned count;
    const char *root;
    uint32_t session,index_crc,generation;
    bool loaded,published,dirty,active_dirty,error,history_error,write_failed,full;
} journal_store_t;

typedef struct {
    const char *root;
    uint32_t session,index_crc,month,month_crc;
    bool published;
    unsigned count;
    journal_ref_t refs[READING_STATS_MAX_MONTHS];
    uint8_t *month_data,*index_data;
    size_t month_size,index_size;
} journal_prepared_t;

// File operations are serialized by the factory storage lock. root is a stable mount name.
void journal_release(journal_store_t *);
bool journal_sync(journal_store_t *,const char *root,uint32_t session,int32_t day);
bool journal_flush(journal_store_t *);
bool journal_prepare(const journal_store_t *,journal_prepared_t *);
bool journal_commit_prepared(journal_prepared_t *);
void journal_prepared_clear(journal_prepared_t *);
bool journal_record(journal_store_t *,const reading_owner_t *,const char *title,
                    unsigned chapter,uint32_t ms,unsigned turns,unsigned pct);
const reading_stats_month_t *journal_month(const journal_store_t *,uint32_t ym);
bool journal_select(journal_store_t *,uint32_t ym);
bool journal_detail(journal_store_t *,uint64_t id);
const char *journal_path(journal_store_t *);
