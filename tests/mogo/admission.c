// SPDX-License-Identifier: GPL-3.0-only
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#define EPD_MEMORY_HOST
#define RTM_EXPORT(symbol)
#define RT_USING_THREAD_MEM_CONTEXT
#define RT_TICK_PER_SECOND 1000
#define RT_NULL NULL
typedef unsigned rt_base_t, rt_uint32_t;
typedef int rt_err_t;
enum { RT_EOK, RT_ERROR, RT_EINVAL, RT_ENOMEM };
static unsigned level, guards, ticks, reads, context;
static unsigned rt_hw_interrupt_disable(void) { ++guards; return level++; }
static void rt_hw_interrupt_enable(unsigned old) { assert(level == old+1); level = old; }
static unsigned rt_interrupt_get_nest(void) { return 0; }
static unsigned rt_critical_level(void) { return 0; }
static unsigned rt_tick_get(void) { ++reads; return ticks; }
static void *rt_thread_self(void) { return &context; }
static unsigned rt_thread_mem_context_get(void *thread) { assert(!thread); return context; }
static int rt_thread_mem_context_set(void *thread, unsigned token)
{ assert(!thread); context = token; return RT_EOK; }
#include "epd_memory_manager.c"

#define RUNTIME_WAKE 1u
static bool initialized;
static struct rt_event { unsigned set; } wake_event;
static unsigned sends;
static void rt_event_send(struct rt_event *event, unsigned bits)
{ assert(!level); event->set |= bits; ++sends; }
#include "runtime.inc"

static void allocate_and_free(epd_memory_backend_t backend)
{
    epd_memory_change_t alloc = {.backend=backend, .size=48, .physical=64,
        .available_before=4096, .available_after=4032};
    assert(epd_memory_try_change(&alloc) == EPD_MEMORY_OK);
    epd_memory_notify(&alloc);
    epd_memory_change_t release = {.backend=backend, .kind=EPD_MEMORY_CHANGE_FREE,
        .old_size=48, .old_physical=64, .available_before=4032, .available_after=4096};
    epd_memory_notify(&release);
}

int main(void)
{
    assert(epd_memory_init() == EPD_MEMORY_OK);
    epd_memory_backend_t a, b;
    epd_memory_backend_config_t config = {.region=EPD_MEMORY_REGION_SRAM,
        .capacity=4096, .parent=EPD_MEMORY_BACKEND_NONE};
    assert(epd_memory_backend_register(&a, &config, &a) == EPD_MEMORY_OK);
    assert(epd_memory_backend_register(&b, &config, &b) == EPD_MEMORY_OK);
    rt_uint32_t owner;
    guards = 0;
    assert(rt_memheap_owner_resolve(&owner) == RT_EOK && owner == 0 && guards == 1);
    context = epd_memory_owner_create("reader");
    assert(context != EPD_MEMORY_OWNER_INVALID && context);
    assert(rt_memheap_owner_resolve(&owner) == RT_EOK && owner == context);
    context = EPD_MEMORY_OWNER_INVALID;
    assert(rt_memheap_owner_resolve(&owner) == -RT_ENOMEM);
    context = EPD_MEMORY_OWNER_SYSTEM;
    epd_memory_owner_release_trusted(owner);
    reads = 0;
    allocate_and_free(a);
    assert(reads == 0);
    epd_memory_credit_spec_t spec = {.priority=EPD_MEMORY_PRIORITY_NORMAL, .timeout_ms=2000};
    epd_memory_credit_t held, waiter;
    spec.bytes[a] = 3072;
    assert(epd_memory_credit_request(0, &spec, &held) == EPD_MEMORY_OK);
    epd_memory_change_t alloc = {.backend=a, .size=48, .physical=64,
        .available_before=3100, .available_after=3036};
    assert(epd_memory_try_change(&alloc) == EPD_MEMORY_NO_CAPACITY);
    allocate_and_free(a);
    assert(epd_memory_credit_request(0, &spec, &waiter) == EPD_MEMORY_WAITING);
    reads = 0;
    allocate_and_free(b);
    assert(reads == 0);
    for (unsigned i = 0; i < EPD_MEMORY_MAX_BYPASSES; ++i) allocate_and_free(a);
    alloc.available_before = 4096;
    alloc.available_after = 4032;
    assert(reads && epd_memory_try_change(&alloc) == EPD_MEMORY_WAITING);
    assert(epd_memory_credit_cancel(waiter));
    assert(epd_memory_credit_request(0, &spec, &waiter) == EPD_MEMORY_WAITING);
    ticks += EPD_MEMORY_FAIR_WAIT_MS;
    assert(epd_memory_try_change(&alloc) == EPD_MEMORY_WAITING);
    assert(epd_memory_credit_cancel(waiter) && epd_memory_credit_end(held));
    reads = 0;
    allocate_and_free(a);
    assert(reads == 0);
    epd_operation_runtime_wake();
    assert(!sends);
    initialized = true;
    wake_event.set = 2;
    for (unsigned i = 0; i < 100; ++i) epd_operation_runtime_wake();
    assert(sends == 1 && wake_event.set == 3);
    wake_event.set &= ~RUNTIME_WAKE;
    epd_operation_runtime_wake();
    assert(sends == 2 && !level);
    puts("PASS memory admission, per-heap fairness, reservations, owners and worker wake");
}
