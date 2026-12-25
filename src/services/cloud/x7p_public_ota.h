/* SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#define X7P_SITE "mogo.mantake.shop"
#define X7P_CNB "cnb.cool"
#define X7P_SITE_ROOT "/api/v2/firmware/devices/mogo-x7p/ota/"
#define X7P_CNB_ROOT "/mogo-ota/mogo-x7p/-/git/raw/main/"
#define X7P_FEED "update.json"

/* The signature covers the exact UTF-8 bytes of the inner object. Never
 * parse, normalize or use mirror-provided metadata before verification. */
static inline bool x7p_split_feed(char *wire, size_t length, char **payload,
                                  size_t *size, char **signature)
{
    const char prefix[] = "{\"signed\":";
    const char sep[] = ",\"signature\":\"";
    const size_t tail = sizeof(sep)-1 + 128 + 2;
    while (length && (wire[length-1]=='\n' || wire[length-1]=='\r')) --length;
    if (length < sizeof(prefix)-1 + 2 + tail || memchr(wire, 0, length) ||
        memcmp(wire, prefix, sizeof(prefix)-1) ||
        memcmp(wire+length-tail, sep, sizeof(sep)-1) ||
        memcmp(wire+length-2, "\"}", 2)) return false;
    *payload = wire + sizeof(prefix)-1;
    *size = length-tail-(sizeof(prefix)-1);
    *signature = wire+length-130;
    (*signature)[128] = 0;
    (*payload)[*size] = 0;
    return (*payload)[0]=='{' && (*payload)[*size-1]=='}' &&
           strspn(*signature, "0123456789abcdef")==128;
}
