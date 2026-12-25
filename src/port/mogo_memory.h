#pragma once
#include <stddef.h>
void *mogo_alloc(size_t bytes);
void *mogo_realloc(void *ptr, size_t bytes);
void *mogo_calloc(size_t count, size_t size);
void mogo_free(void *ptr);
size_t mogo_available(void);
#ifdef MOGO_HOST
extern size_t mogo_host_available;
#endif
