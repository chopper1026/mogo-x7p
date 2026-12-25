#include "mogo_memory.h"
#include "../mogo/services/memory_manager.h"
#include <string.h>
#include <stdalign.h>
#ifdef MOGO_HOST
#include <stdlib.h>
void *mogo_alloc(size_t n) { return malloc(n); }
void *mogo_realloc(void *p, size_t n) { return realloc(p,n); }
void mogo_free(void *p) { free(p); }
/* Host fixtures can replay the free-space sample seen at a device gate. */
size_t mogo_host_available = SIZE_MAX;
size_t mogo_available(void) { return mogo_host_available; }
#else
#include "epd_memory.h"
void *mogo_alloc(size_t n) { return epd_app_alloc(n, EPD_APP_PSRAM); }
void *mogo_realloc(void *p, size_t n) { return epd_app_realloc(p,n,EPD_APP_PSRAM); }
void mogo_free(void *p) { epd_app_free(p); }
size_t mogo_available(void) { return epd_app_psram_available(); }
#endif
void *mogo_calloc(size_t count, size_t size) {
    if (!size || !count || count > SIZE_MAX/size) return NULL;
    void *p = mogo_alloc(count*size);
    if (p) memset(p,0,count*size);
    return p;
}
