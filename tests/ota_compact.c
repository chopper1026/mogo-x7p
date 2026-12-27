/* SPDX-License-Identifier: Apache-2.0 */
/* Run the public offer selector against simulated installed partitions. */
#include <assert.h>
#include <stdlib.h>
#include "epd_ota.h"
#include "x7p_ota_policy.h"
#include "dfu_records.h"
#include "cJSON.h"
#include "mbedtls/sha256.h"

#define BUILTIN_RESOURCE_START_ADDR 0x10000
#define DFU_ACPU_FLASH_START_ADDR 0x20000
#define CUSTOM_EPD_WAVE_TABLE_START_ADDR 0x30000
#define DFU_LOADER_START_ADDR 0x40000
#define FLASH_TABLE_START_ADDR 0x50000
#define BUILTIN_RESOURCE_SIZE 16384
#define DFU_ACPU_FLASH_SIZE 16384
#define CUSTOM_EPD_WAVE_TABLE_SIZE 16384
#define DFU_LOADER_SIZE 24576
#define FLASH_TABLE_SIZE 16384
#define epd_app_alloc(size, pool) malloc(size)
#define epd_app_free free

static unsigned bad;
bool dfu_flash_read(uint32_t address, void *out, size_t size)
{
    unsigned target = address >> 16;
    assert(target && target <= 5 && (address & 65535) + size <= 16384);
    memset(out, target + (target == bad), size);
    return true;
}
#include "selector.inc"

int main(void)
{
    char wire[8193] = {0};
    assert(fread(wire, 1, 8192, stdin));
    cJSON *item = cJSON_Parse(wire);
    assert(item);
    for (bad = 0; bad <= 6; ++bad)
    {
        epd_ota_offer_t offer = {.package_size=4096, .image_sizes={10,8195,12,13,0,0}};
        if (bad == 6) offer.image_sizes[4] = offer.image_sizes[5] = 15;
        x7p_compact_t compact = {0};
        select_compact(&offer, item, &compact);
        if (!bad || bad == 2) /* main + acpu downloaded, everything else must match */
        {
            assert(compact.full_size == 4096 && compact.prefix == 111 && compact.tail_size == 2);
            assert(!memcmp(compact.tail,"PK",2) && offer.package_size == 113);
            assert(offer.image_sizes[0] == 10 && offer.image_sizes[2] == 12);
            assert(!offer.image_sizes[1] && !offer.image_sizes[3]);
        }
        else assert(!compact.prefix && offer.package_size == 4096 && offer.image_sizes[1] == 8195);
    }
    cJSON_Delete(item);
    puts("PASS compact selection, actual flash mismatch, loader migration fallback");
}
