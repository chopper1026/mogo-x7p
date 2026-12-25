/* SPDX-License-Identifier: Apache-2.0 */
#ifndef X7P_OTA_POLICY_H
#define X7P_OTA_POLICY_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "../../../project/dfu/dfu_package.h"

#define OTA_PENDING_PATH "/flash/mogo/ota-v2.bin"
#define OTA_SD_DIR "/sdcard/.mogo-x7p/ota-v2"
#define OTA_ZIP_LIMIT (16u * 1024u * 1024u)

/* Stored using the device-bound file service with DFU_PACKAGE_LAYOUT as salt.
 * No TF path, credentials or import directives are accepted from this record. */
typedef struct {
    uint32_t release, from, target;
} x7p_ota_pending_t;

static inline bool x7p_pending_valid(const x7p_ota_pending_t *p, size_t bytes)
{
    return bytes == sizeof(*p) && p->release && p->from && p->target > p->from;
}

/* Only the OTA worker owns this timer. Timeouts are short relative to a tick wrap. */
typedef struct {
    uint32_t start, delay;
    bool retried;
} x7p_receipt_t;

static inline uint32_t x7p_receipt_left(const x7p_receipt_t *r, uint32_t now)
{
    uint32_t elapsed = now - r->start;
    return elapsed < r->delay ? r->delay - elapsed : 0;
}

static inline void x7p_receipt_result(x7p_receipt_t *r, int status, uint32_t now, uint32_t delay)
{
    r->delay = 0;
    if (!r->retried && (status == 0 || status == 408 || (status >= 500 && status < 600)))
    {
        r->retried = true;
        r->start = now;
        r->delay = delay;
    }
}

static inline bool x7p_offer_matches(const char *product, const char *board, const char *layout)
{
    return product && board && layout && !strcmp(product, "mogo-x7p") &&
           !strcmp(board, DFU_PACKAGE_BOARD) && !strcmp(layout, DFU_PACKAGE_LAYOUT);
}

static inline bool x7p_auto_due(bool enabled, int64_t now, int64_t checked)
{
    return enabled && now >= 1704067200LL && (checked <= 0 || checked > now || now - checked >= 43200);
}

static inline bool x7p_install_power(bool usb, bool charging, bool valid, int percent)
{
    return usb || charging || (valid && percent >= 30 && percent <= 100);
}

static inline bool x7p_cache_file(const char *name)
{
    if (strncmp(name, "ota_", 4)) return false;
    const char *p = name + 4;
    while (*p >= '0' && *p <= '9') ++p;
    return p > name + 4 && p <= name + 14 &&
           (!strcmp(p, ".zip") || !strcmp(p, ".zip.part"));
}

/* Budget ZIP growth and individual staging files, plus directory allocation.
 * The DFU loader independently checks actual cluster counts before staging. */
static inline bool x7p_space_available(uint64_t free_bytes, uint32_t cluster,
                                      uint64_t zip, uint64_t present,
                                      const uint32_t sizes[DFU_PACKAGE_MAX_IMAGES])
{
    if (!cluster || !zip || zip > OTA_ZIP_LIMIT || present > zip) return false;
    uint64_t clusters = (zip + cluster - 1) / cluster - (present + cluster - 1) / cluster + 3;
    for (unsigned i = 0; i < DFU_PACKAGE_MAX_IMAGES; ++i)
    {
        if (i <= DFU_TARGET_WAVEFORM && !sizes[i]) return false;
        clusters += ((uint64_t)sizes[i] + cluster - 1) / cluster;
    }
    return clusters <= free_bytes / cluster;
}
#endif
