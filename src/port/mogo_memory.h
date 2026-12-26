#pragma once
#include <stddef.h>
/* X7pro application pool inside PSRAM_DATA. The SDK image-cache setting
 * stays at its factory value. The ACPU partition starts at 0x60d80000. */
enum { MOGO_X7P_POOL_BYTES = 11136u * 1024u };
void *mogo_alloc(size_t bytes);
void *mogo_realloc(void *ptr, size_t bytes);
void *mogo_calloc(size_t count, size_t size);
void mogo_free(void *ptr);
size_t mogo_available(void);
#ifdef MOGO_HOST
extern size_t mogo_host_available;
#endif
