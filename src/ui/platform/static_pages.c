// SPDX-License-Identifier: GPL-3.0-only
#include "app_card.h"
#include "app_module.h"

/* No installer dialog can hold the panel. No external page may own a
 * custom waveform. Built-in screens always use the factory refresh policy. */
bool app_card_prompt_visible(void) { return false; }
epd_memory_owner_t app_module_owner_acquire(const char *id)
{
    (void)id;
    return EPD_MEMORY_OWNER_INVALID;
}
