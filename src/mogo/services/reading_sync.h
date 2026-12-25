// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reading_exchange.h"

enum { SYNC_PEERS=8, SYNC_DIGITS=16 };
typedef enum {
    SYNC_MENU,SYNC_START,SYNC_WAIT,SYNC_SEARCH,SYNC_CODE,SYNC_PAIR,SYNC_CONFIRM,
    SYNC_RUNNING,SYNC_DONE,SYNC_OFFLINE,SYNC_TIMEOUT,SYNC_ERROR,SYNC_CARD,SYNC_BUSY,
    SYNC_MANUAL,SYNC_REJECTED
} sync_phase_t;
typedef struct {
    sync_phase_t phase;
    uint32_t local,mask,peer,addresses[SYNC_PEERS]; /* IPv4, host byte order */
    char code[SYNC_DIGITS+1];
    unsigned count;
    rx_progress_t progress;
} sync_status_t;

bool reading_sync_busy(void);
void reading_sync_stop(void);
bool reading_sync_start(bool host,bool hotspot,uint32_t card);
void reading_sync_snapshot(sync_status_t *out);
bool reading_sync_choose(uint32_t addr,const char *code);
void reading_sync_allow(void);
void reading_sync_presented(void);
bool reading_sync_pause(void);
void reading_sync_resume(void);
bool reading_sync_allowed(uint32_t address,uint32_t mask,uint32_t peer);
