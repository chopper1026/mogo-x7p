/* SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include "epd_memory.h"
#include "mbedtls/entropy.h"
#include <stdbool.h>
#include <stdint.h>

static inline void x7p_hex(char *out, const uint8_t *bytes, size_t n)
{
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < n; i++) {
        *out++ = hex[bytes[i] >> 4];
        *out++ = hex[bytes[i] & 15];
    }
    *out = 0;
}

/* Never derive an ID from a chip, a network interface or a clock. */
static inline bool x7p_random_id(char out[33])
{
    uint8_t bytes[16];
    mbedtls_entropy_context *entropy = epd_app_alloc(sizeof(*entropy), EPD_APP_PSRAM);
    if (!entropy) return false;
    mbedtls_entropy_init(entropy);
    int rc = mbedtls_entropy_func(entropy, bytes, sizeof(bytes));
    mbedtls_entropy_free(entropy);
    epd_app_free(entropy);
    if (rc) return false;
    bytes[6] = (bytes[6] & 15) | 0x40;
    bytes[8] = (bytes[8] & 63) | 0x80;
    x7p_hex(out, bytes, sizeof(bytes));
    return true;
}
