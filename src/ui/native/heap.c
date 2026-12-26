// SPDX-License-Identifier: Apache-2.0
#include <rtthread.h>
#include <mem_section.h>
#include "mogo_memory.h"

/* Same retention class and initialization phase as the SDK application heap.
 * Drivers and network workers may allocate before the UI thread starts. */
L2_RET_BSS_SECT_BEGIN(mogo_heap)
ALIGN(32) static uint8_t mogo_app_psram_pool[MOGO_X7P_POOL_BYTES] L2_RET_BSS_SECT(mogo_heap);
L2_RET_BSS_SECT_END
struct rt_memheap app_image_psram_memheap;
static int mogo_heap_init(void)
{
    return rt_memheap_init(&app_image_psram_memheap, "app_image_psram_memheap",
                           mogo_app_psram_pool, sizeof mogo_app_psram_pool);
}
INIT_PREV_EXPORT(mogo_heap_init);
