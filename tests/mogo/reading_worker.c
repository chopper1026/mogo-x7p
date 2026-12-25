// SPDX-License-Identifier: GPL-3.0-only
/* Run the firmware worker on loopback only. Pretend each side has a distinct
 * WLAN address, map both sockets onto a private ephemeral test port. */
#include <assert.h>
#include <errno.h>
#include <arpa/inet.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <pthread.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "services/reading_sync.h"
#include "sleep_guard.h"
#include "cloud/epd_ota.h"
#undef STORAGE_FLASH_ROOT
#undef STORAGE_SD_ROOT
#define STORAGE_FLASH_ROOT "flash"
#define STORAGE_SD_ROOT "card"
#define RT_EOK 0
typedef int rt_base_t;
typedef int rt_thread_t;
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static rt_base_t rt_hw_interrupt_disable(void) { assert(!pthread_mutex_lock(&lock)); return 0; }
static void rt_hw_interrupt_enable(rt_base_t level) { assert(!level && !pthread_mutex_unlock(&lock)); }
static uint32_t rt_tick_get(void) {
    struct timespec now;
    assert(!clock_gettime(CLOCK_MONOTONIC,&now));
    return now.tv_sec*1000u+now.tv_nsec/1000000;
}
static uint32_t rt_tick_from_millisecond(uint32_t ms) { return ms; }
static void rt_thread_mdelay(unsigned ms) { usleep(ms*1000); }
static void (*job)(void *);
static pthread_t worker;
static void *start(void *unused) { job(unused);return NULL; }
static int epd_thread_create_psram(const char *name,void (*fn)(void *),void *arg,int bytes,int prio,int ticks) {
    assert(name && !arg && bytes>=16384 && prio && ticks);
    job=fn;
    return 1;
}
static int rt_thread_startup(int id) { assert(id);return pthread_create(&worker,NULL,start,NULL); }
static void rt_thread_delete(int id) { (void)id; assert(false); }
void sync_join_test(void) { assert(!pthread_join(worker,NULL)); }
bool sleep_guard_acquire(sleep_guard_owner_t *owner) { return sleep_guard_acquire_drain(owner); }
void epd_ota_get_snapshot(epd_ota_snapshot_t *s) { *s=(epd_ota_snapshot_t){0}; }
typedef enum { NETWORK_WIFI, NETWORK_WIFI_AP } network_source_t;
typedef struct { uint32_t address,netmask;bool ready; } network_interface_snapshot_t;
static uint32_t fake_local,fake_peer;
static uint16_t port;
static bool fake_ap;
static int network_interface_snapshot(network_source_t network,network_interface_snapshot_t *out) {
    assert(network==(fake_ap?NETWORK_WIFI_AP:NETWORK_WIFI));
    *out=(network_interface_snapshot_t){htonl(fake_local),htonl(0xffffff00),true};
    return RT_EOK;
}
void sync_test_address(bool creator,bool ap,uint16_t selected) {
    fake_local=creator?0xc0a8010a:0xc0a8010b;
    fake_peer=creator?0xc0a8010b:0xc0a8010a;
    fake_ap=creator && ap;
    port=selected;
}
uint16_t sync_test_port(void) {
    int fd=socket(AF_INET,SOCK_STREAM,0);
    struct sockaddr_in a={0};
    a.sin_family=AF_INET; a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    socklen_t size=sizeof a;
    assert(fd>=0 && !bind(fd,(struct sockaddr *)&a,size));
    assert(!getsockname(fd,(struct sockaddr *)&a,&size));
    assert(!close(fd));
    return a.sin_port;
}
static struct sockaddr_in mapped(const struct sockaddr *a) {
    struct sockaddr_in b=*(const struct sockaddr_in *)a;
    b.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    if (b.sin_port) b.sin_port=port;
    return b;
}
static int local_bind(int fd,const struct sockaddr *a,socklen_t n) {
    struct sockaddr_in b=mapped(a);
    return bind(fd,(struct sockaddr *)&b,n);
}
static int local_accept(int fd,struct sockaddr *a,socklen_t *n) {
    int result=accept(fd,a,n);
    if (result>=0) ((struct sockaddr_in *)a)->sin_addr.s_addr=htonl(fake_peer);
    return result;
}
static int local_connect(int fd,const struct sockaddr *a,socklen_t n) {
    assert(ntohl(((const struct sockaddr_in *)a)->sin_addr.s_addr)==fake_peer);
    struct sockaddr_in b=mapped(a);
    return connect(fd,(struct sockaddr *)&b,n);
}
static int local_broadcast(int fd,const void *data,size_t n,int flags,const struct sockaddr *a,socklen_t len) {
    struct sockaddr_in b=mapped(a);
    assert(ntohl(((const struct sockaddr_in *)a)->sin_addr.s_addr)==0xc0a801ff);
    assert(n==strlen("mogo-x7p/reading/1") && !memcmp(data,"mogo-x7p/reading/1",n));
    return (int)sendto(fd,data,n,flags,(struct sockaddr *)&b,len);
}
static int local_discover(int fd,void *p,size_t n,int flags,struct sockaddr *a,socklen_t *len) {
    int result=(int)recvfrom(fd,p,n,flags,a,len);
    if (result>0) ((struct sockaddr_in *)a)->sin_addr.s_addr=htonl(fake_peer);
    return result;
}
#define sendto local_broadcast
#define recvfrom local_discover
#define bind local_bind
#define connect local_connect
#define accept local_accept
#define lwip_ioctl ioctl
#define closesocket close
#include "../../src/port/reading_sync.c"
