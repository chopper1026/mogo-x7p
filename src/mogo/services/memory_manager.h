#pragma once
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
#define MM_TRACKED_ALLOCS 64
typedef enum { MM_OWNER_READER } mm_owner_t;
typedef enum { MM_POOL_PSRAM } mm_pool_t;
void *mm_alloc(mm_owner_t owner, mm_pool_t pool, size_t bytes, size_t alignment, size_t reserve);
void *mm_alloc_reader_block(size_t preferred, size_t minimum, size_t alignment, size_t reserve, size_t *actual);
bool mm_free(void *ptr);
