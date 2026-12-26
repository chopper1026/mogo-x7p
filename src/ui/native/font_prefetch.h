// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#ifdef MOGO_ACPU_FONT
#include <stdbool.h>
#include <stdint.h>
enum { FONT_BATCH=16 };
typedef struct {
    uint32_t codes[FONT_BATCH],generation;
    unsigned count,px,seen;
} font_plan_t;
/* The command, result and shared blocks are statically reserved. The
 * dashboard has a separate budget. A cold worker still needs its stack. */
static inline unsigned font_plan_reserve(bool seed,bool worker_started) {
    return seed ? 3072u*1024u : (worker_started ? 1536u : 2048u)*1024u;
}
static inline void font_plan_insert(font_plan_t *plan,uint32_t cp,unsigned px) {
    if (cp<0x80 || !px || plan->count>=FONT_BATCH) return;
    if (px>64) return;
    if (plan->px && plan->px!=px) return;
    for (unsigned i=0;i<plan->count;i++) if (plan->codes[i]==cp) return;
    plan->px=px;
    plan->codes[plan->count++]=cp;
}
bool font_family_embedded(uint32_t family_key);
/* Only the current owner of reader painting may plan, consume or invalidate. */
bool font_prefetch_begin(font_plan_t *);
void font_prefetch_add(font_plan_t *,uint32_t cp,unsigned px);
void font_prefetch_submit(const font_plan_t *,bool valid);
bool font_prefetch_idle(unsigned px);
void font_prefetch_cancel(void);
#else
#define font_prefetch_cancel() ((void)0)
#endif
