#include "memory_manager.h"
#include "mogo_memory.h"
#include <stdalign.h>
void *mm_alloc(mm_owner_t owner, mm_pool_t pool, size_t n, size_t a, size_t reserve) {
    size_t avail=mogo_available();
    if (owner!=MM_OWNER_READER || pool!=MM_POOL_PSRAM || !n || !a || (a & (a-1)) ||
        n>avail || reserve>avail-n) return NULL;
    if (a<alignof(void *)) a=alignof(void *);
    if (n>SIZE_MAX-a-sizeof(void *)) return NULL;
    void *base=mogo_alloc(n+a+sizeof(void *));
    if (!base || mogo_available()<reserve) { mogo_free(base); return NULL; }
    void **aligned=(void **)(((uintptr_t)base+sizeof(void *)+a-1) & ~(uintptr_t)(a-1));
    aligned[-1]=base;
    return aligned;
}
bool mm_free(void *ptr) {
    if (ptr) mogo_free(((void **)ptr)[-1]);
    return ptr!=NULL;
}
void *mm_alloc_reader_block(size_t preferred,size_t min,size_t a,size_t reserve,size_t *actual) {
    if (!actual || !min || min>preferred) return NULL;
    for (;;) {
        void *p=mm_alloc(MM_OWNER_READER,MM_POOL_PSRAM,preferred,a,reserve);
        if (p) { *actual=preferred; return p; }
        if (preferred==min) return NULL;
        preferred=min+(preferred-min)/2;
    }
}
