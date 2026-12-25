// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

enum { INBOX_LIMIT=32, INBOX_NAME=120 };
typedef struct {
    char id[33],name[INBOX_NAME+1],sha256[65];
    uint32_t size;
} inbox_item_t;
typedef struct {
    inbox_item_t items[INBOX_LIMIT];
    unsigned count;
} inbox_list_t;
typedef enum {
    IB_LIST, IB_CONFIRM, IB_CHECKING, IB_RECEIVING, IB_VERIFYING, IB_ACK,
    IB_DONE, IB_CANCELLED, IB_BAD_LIST, IB_CARD, IB_OFFLINE, IB_BUSY, IB_FAILED,
    IB_CONFLICT, IB_SPACE, IB_DIGEST, IB_UNCONFIRMED
} inbox_phase_t;
typedef struct { inbox_phase_t phase; uint32_t bytes; } inbox_status_t;

struct cJSON;
const char *inbox_folder(const char *name,uint32_t bytes);
bool inbox_decode(inbox_list_t *list,const struct cJSON *root);
bool inbox_available(void);
bool inbox_busy(void);
void inbox_cancel(void);
void inbox_release(void);
// UI thread only. A null item requests a new list. Results remain valid until the next job.
void inbox_start(const inbox_item_t *item,uint32_t session);
inbox_status_t inbox_poll(void);
const inbox_list_t *inbox_results(void);
