/* SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include "dfu_records.h"
#include "dfu_package.h"
#include <string.h>

/* A pending journal bit requires a complete rewrite and readback even if the
 * surviving bytes happen to match. Never use a CRC as an equality shortcut. */
static inline bool dfu_can_compare(const dfu_package_image_t *image, uint32_t state)
{
    return image && image->size && (unsigned)image->target <= DFU_TARGET_WAVEFORM &&
           !(state & (1u << image->target));
}

static inline bool dfu_compare_chunk(uint32_t address, const uint8_t *data,
                                     uint32_t length, bool *identical)
{
    static uint8_t flash[4096] __attribute__((aligned(32)));
    while (*identical && length)
    {
        uint32_t n = length < sizeof(flash) ? length : sizeof(flash);
        if (!dfu_flash_read(address, flash, n)) return false;
        if (memcmp(data, flash, n)) *identical = false;
        address += n;
        data += n;
        length -= n;
    }
    return true;
}
