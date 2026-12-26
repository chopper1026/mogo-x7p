// SPDX-License-Identifier: GPL-3.0-only
#include <stdint.h>
#include <stdbool.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef int rt_err_t,rt_tick_t;
enum { RT_EOK=0, RT_IPC_FLAG_PRIO=1, RT_WAITING_FOREVER=-1 };
#define INIT_PREV_EXPORT(fn) static int (*early_init)(void)=fn
struct rt_mutex { unsigned depth; };
static int critical,inits,last_wait;
static bool fail_init;
static void rt_thread_mdelay(int ms) {
    assert(!critical && fail_init && ms==1);
    fail_init=false;
}
static void rt_enter_critical(void) { ++critical; }
static void rt_exit_critical(void) { --critical; }
static int rt_mutex_init(struct rt_mutex *m,const char *name,int flags) {
    assert(critical && !m->depth && !strcmp(name,"storage") && flags==RT_IPC_FLAG_PRIO);
    ++inits;
    return fail_init?-1:0;
}
static int rt_mutex_take(struct rt_mutex *m,int wait) {
    assert(!critical && inits);
    last_wait=wait;
    ++m->depth;
    return RT_EOK;
}
static void rt_mutex_release(struct rt_mutex *m) { assert(m->depth); --m->depth; }
#include "locks.inc"

#define BSP_USING_PSRAM 1
#define PSRAM_BASE 1u
#define SDIO_PRE_OP() ((void)0)
#define SDIO_WR_FAIL(ret) ((void)(ret))
#define DBG_SDIO_INF(...) ((void)0)
struct test_card { int host; };
struct sdio_func { struct test_card *card; };
static struct test_card card={1};
static struct sdio_func function={&card},*sdio_function_local[]={&function};
static bool locked,oom;
static int status;
static _Alignas(32) uint8_t small[4096],burst[36864],packet[36865];
static size_t current,allocations;
static bool cached;
static void mmcsd_host_lock(int host) { assert(host==1 && !locked); locked=true; }
static void mmcsd_host_unlock(int host) { assert(host==1 && locked && !current); locked=false; }
static void *rt_malloc_align(size_t bytes,int align) {
    assert(locked && align==32 && !(bytes%32) && bytes<=sizeof burst && !current);
    if (oom) return NULL;
    ++allocations;
    if (bytes==sizeof small) { assert(!cached); cached=true; return small; }
    current=bytes;
    return burst;
}
static void rt_free_align(void *p) {
    assert(locked);
    if (p==small) { assert(cached); cached=false; }
    else { assert(p==burst && current); current=0; }
}
static int aic_sdio_io_rw_extended_block(struct sdio_func *f,int write,unsigned addr,
                                         int inc,uint8_t *data,int n) {
    assert(f==&function && locked && addr==1 && !inc && n>0);
    if (oom || n>36864) assert(data==packet);
    else if (n>4096) assert(data==burst && current==((n+31u)&~31u));
    else assert(cached && data==small);
    if (write) assert(!memcmp(data,packet,(size_t)n));
    else memset(data,0x65,(size_t)n);
    return status;
}
#include "cmd53.inc"

int main(void) {
    assert(!flash_mounted && !storage_try_lock() && !storage_lock_for(20));
    storage_unlock();
    fail_init=true;
    assert(early_init()!=0 && !storage_try_lock() && !critical);
    storage_lock();
    assert(io_lock.depth==1 && last_wait==RT_WAITING_FOREVER);
    assert(!early_init() && !storage_lock_init() && inits==3 && io_lock.depth==1);
    storage_unlock();
    assert(storage_try_lock() && !last_wait); storage_unlock();
    assert(storage_lock_for(20) && last_wait==20); storage_unlock();
    assert(!io_lock.depth && !critical);

    for (int i=0;i<2;i++) assert(!aicwf_sdio_readsb(0,packet,1,4096));
    assert(allocations==1 && cached);
    const int sizes[]={4097,8192,36864,36865};
    for (unsigned i=0;i<sizeof sizes/sizeof sizes[0];i++) {
        int n=sizes[i];
        for (status=0;status>=-1;--status) {
            memset(packet,0xa5,sizeof packet);
            assert(aicwf_sdio_readsb(0,packet,1,n)==status);
            if (n<=36864) assert(packet[n]==0xa5 && packet[n-1]==(status?0xa5:0x65));
            assert(aicwf_sdio_writesb(0,1,packet,n)==status);
            assert(aicwf_sdio_writesb_msg(0,1,packet,n)==status);
            assert(!locked && cached && !current);
        }
    }
    oom=true; status=0;
    assert(!aicwf_sdio_readsb(0,packet,1,5000));
    assert(!aicwf_sdio_writesb(0,1,packet,5000));
    assert(!aicwf_sdio_writesb_msg(0,1,packet,5000));
    mmcsd_host_lock(1);
    aicwf_sdio_sram_dma_buf_free();
    mmcsd_host_unlock(1);
    assert(!current && !cached && allocations==19);
    puts("PASS storage early mutex, retry and reentry, CMD53 small cache, burst size, error and OOM");
}
