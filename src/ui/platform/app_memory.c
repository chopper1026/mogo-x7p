#include "app_memory.h"
#include "epd_memory_manager.h"
#ifndef EPD_MEMORY_HOST
#include "epd_rt_context_port.h"
#if !defined(RT_USING_MEMHEAP_OWNER) || !defined(RT_USING_THREAD_MEM_CONTEXT)
#error "Platform isolation requires RT_USING_MEMHEAP_OWNER and RT_USING_THREAD_MEM_CONTEXT"
#endif
#endif
#include "epd_json.h"
#include <mem_section.h>
#include <rthw.h>
#include <string.h>
#if !defined(EPD_MEMORY_HOST) && defined(RT_USING_DFS)
#include <dfs.h>
#endif

static app_memory_load_watch_t *load_watch;

void app_memory_load_begin(app_memory_load_watch_t *watch)
{
    memset(watch, 0, sizeof(*watch));
    watch->thread = rt_thread_self();
    rt_base_t level = rt_hw_interrupt_disable();
    watch->previous = load_watch;
    load_watch = watch;
    rt_hw_interrupt_enable(level);
}

void app_memory_load_end(app_memory_load_watch_t *watch)
{
    rt_base_t level = rt_hw_interrupt_disable();
    if (load_watch == watch) load_watch = watch->previous;
    rt_hw_interrupt_enable(level);
}

app_memory_load_watch_t *app_memory_load_current(void)
{
    if (rt_interrupt_get_nest()) return NULL;
    rt_base_t level = rt_hw_interrupt_disable();
    app_memory_load_watch_t *watch = load_watch;
    if (watch && watch->thread != rt_thread_self()) watch = NULL;
    rt_hw_interrupt_enable(level);
    return watch;
}

void app_memory_load_failed(size_t physical)
{
    app_memory_load_watch_t *watch = app_memory_load_current();
    if (watch && physical > watch->contiguous) watch->contiguous = physical;
}

void app_memory_load_busy(void)
{
    app_memory_load_watch_t *watch = app_memory_load_current();
    if (watch) watch->busy = true;
}

