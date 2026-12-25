// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { TURNER_FOUND=24, TURNER_KEYS=3, TURNER_PAIRED=3 };
typedef struct { uint8_t addr[6],type; char name[33]; int8_t rssi; } turner_peer_t;
typedef struct {
    uint32_t revision;
    bool ready,scanning,connecting,connected,error;
    unsigned count;
    turner_peer_t current,peers[TURNER_FOUND];
} turner_state_t;
static inline bool turner_same(const turner_peer_t *a,const turner_peer_t *b) {
    return a->type==b->type && !memcmp(a->addr,b->addr,6);
}
void turner_snapshot(turner_state_t *);
bool turner_scan(void);
bool turner_connect(const turner_peer_t *);
void turner_stop(void);
bool turner_forget(const turner_peer_t *);
uint32_t turner_poll(void);
