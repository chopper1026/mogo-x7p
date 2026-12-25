// SPDX-License-Identifier: GPL-3.0-only
#include "reading_tls.h"
#include "mbedtls/platform_util.h"
#include "network.h"
#include "sleep_guard.h"
#include "epd_memory.h"
#include "mogo_memory.h"
#include "cloud/epd_ota.h"
#include <rtthread.h>
#include <rthw.h>
#include <errno.h>
#include <string.h>
#include <lwip/sockets.h>
#include <lwip/inet.h>

enum { SYNC_PORT=37659, DISCOVER_MS=180000, PAIR_MS=45000, APPROVE_MS=90000,
       SESSION_MS=1200000 };
static const char beacon[]="mogo-x7p/reading/1";
static sleep_guard_owner_t hold={.id="read_sync"};
static unsigned busy,stop,chosen,allowed,presented,refresh;
static sync_status_t status;
static uint32_t session;
static bool host;
static network_source_t source;

typedef struct {
    sync_tls_t tls;
    uint32_t address,mask,peer,started,limit;
    int fd;
    bool timed_out,offline;
    char pin[SYNC_DIGITS+1];
} connection_t;

static bool raised(unsigned *flag) { return __atomic_load_n(flag,__ATOMIC_ACQUIRE)!=0; }
static void set(unsigned *flag,unsigned v) { __atomic_store_n(flag,v,__ATOMIC_RELEASE); }
bool reading_sync_busy(void) { return raised(&busy); }
void reading_sync_stop(void) { set(&stop,1); set(&refresh,0); }
/* Request on one UI tick, check on the next. Never wait for an SD operation
 * from the UI. The worker parks only between chunks or between books. */
bool reading_sync_pause(void) {
    unsigned expected=0;
    __atomic_compare_exchange_n(&refresh,&expected,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    return expected==2;
}
void reading_sync_resume(void) { set(&refresh,0); }
static void checkpoint(void *ctx) {
    (void)ctx;
    unsigned expected=1;
    if (!__atomic_compare_exchange_n(&refresh,&expected,2,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return;
    uint32_t start=rt_tick_get();
    while (raised(&refresh) && !raised(&stop) &&
           (uint32_t)(rt_tick_get()-start)<(uint32_t)rt_tick_from_millisecond(4000))
        rt_thread_mdelay(20);
    set(&refresh,0);
}
void reading_sync_allow(void) { set(&allowed,1); }
void reading_sync_presented(void) { set(&presented,1); }

void reading_sync_snapshot(sync_status_t *out) {
    rt_base_t level=rt_hw_interrupt_disable();
    *out=status;
    rt_hw_interrupt_enable(level);
}
static void publish(sync_phase_t phase) {
    rt_base_t level=rt_hw_interrupt_disable();
    if (phase!=SYNC_WAIT && phase!=SYNC_SEARCH) mbedtls_platform_zeroize(status.code,sizeof status.code);
    status.phase=phase;
    rt_hw_interrupt_enable(level);
}
static void progress(void *ctx,const rx_progress_t *p) {
    (void)ctx;
    rt_base_t level=rt_hw_interrupt_disable();
    status.progress=*p;
    rt_hw_interrupt_enable(level);
    checkpoint(ctx);
}
bool reading_sync_choose(uint32_t peer,const char *code) {
    if (!reading_sync_busy() || raised(&chosen) || !code || strlen(code)!=SYNC_DIGITS ||
        strspn(code,"0123456789")!=SYNC_DIGITS) return false;
    rt_base_t level=rt_hw_interrupt_disable();
    bool ok=status.phase==SYNC_SEARCH && reading_sync_allowed(status.local,status.mask,peer);
    if (ok) {
        status.peer=peer;
        memcpy(status.code,code,SYNC_DIGITS+1);
        set(&chosen,1);
    }
    rt_hw_interrupt_enable(level);
    return ok;
}
static void timeout(connection_t *c,uint32_t ms) {
    c->started=rt_tick_get();
    c->limit=rt_tick_from_millisecond(ms);
}
static bool card_ok(void) {
    return storage_card_io_available() && storage_session_valid(STORAGE_SD,session);
}
static bool stopped(void *ctx) {
    connection_t *c=ctx;
    if (raised(&stop) || !card_ok()) return true;
    if ((uint32_t)(rt_tick_get()-c->started)>=c->limit) return c->timed_out=true;
    return false;
}
static bool connected(connection_t *c) {
    if (stopped(c)) return false;
    network_interface_snapshot_t net;
    if (network_interface_snapshot(source,&net)!=RT_EOK || !net.ready ||
        ntohl(net.address)!=c->address || ntohl(net.netmask)!=c->mask) {
        c->offline=true;
        return false;
    }
    return true;
}
static struct sockaddr_in address(uint32_t ip,unsigned port) {
    struct sockaddr_in a={0};
    a.sin_family=AF_INET;
    a.sin_addr.s_addr=htonl(ip);
    a.sin_port=htons(port);
    return a;
}
static int open_bound(int kind,uint32_t ip,unsigned port) {
    int fd=socket(AF_INET,kind,0);
    if (fd<0) return -1;
    int yes=1;
    struct sockaddr_in a=address(ip,port);
    if (port) (void)setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof yes);
    if (lwip_ioctl(fd,FIONBIO,&yes)<0 || bind(fd,(struct sockaddr *)&a,sizeof a)<0) {
        closesocket(fd);
        return -1;
    }
    return fd;
}
static bool pending_error(void) {
    return errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR;
}
static bool listen_for_join(connection_t *c) {
    int server=open_bound(SOCK_STREAM,c->address,SYNC_PORT);
    if (server<0) return false;
    if (listen(server,1)<0) { closesocket(server); return false; }
    int udp=open_bound(SOCK_DGRAM,c->address,0),yes=1;
    if (udp>=0) (void)setsockopt(udp,SOL_SOCKET,SO_BROADCAST,&yes,sizeof yes);
    struct sockaddr_in dst=address(c->address|~c->mask,SYNC_PORT);
    unsigned i=0;
    while (connected(c)) {
        if (udp>=0 && i++%20==0)
            (void)sendto(udp,beacon,sizeof beacon-1,0,(struct sockaddr *)&dst,sizeof dst);
        struct sockaddr_in from={0};
        socklen_t len=sizeof from;
        int fd=accept(server,(struct sockaddr *)&from,&len);
        if (fd>=0) {
            uint32_t ip=ntohl(from.sin_addr.s_addr);
            if (reading_sync_allowed(c->address,c->mask,ip) && !lwip_ioctl(fd,FIONBIO,&yes)) {
                c->fd=fd;
                c->peer=ip;
                break;
            }
            closesocket(fd);
        } else if (!pending_error()) break;
        rt_thread_mdelay(80);
    }
    closesocket(server);
    if (udp>=0) closesocket(udp);
    return c->fd>=0;
}
static void discover(connection_t *c) {
    int udp=open_bound(SOCK_DGRAM,0,SYNC_PORT);
    while (!raised(&chosen) && connected(c)) {
        if (udp>=0) {
            struct sockaddr_in from={0};
            socklen_t len=sizeof from;
            char msg[sizeof beacon];
            int n=recvfrom(udp,msg,sizeof msg,0,(struct sockaddr *)&from,&len);
            uint32_t addr=ntohl(from.sin_addr.s_addr);
            if (n==(int)sizeof beacon-1 && !memcmp(msg,beacon,sizeof beacon-1) &&
                reading_sync_allowed(c->address,c->mask,addr)) {
                rt_base_t level=rt_hw_interrupt_disable();
                unsigned i=0;
                while (i<status.count && status.addresses[i]!=addr) i++;
                if (i==status.count && i<SYNC_PEERS) status.addresses[status.count++]=addr;
                rt_hw_interrupt_enable(level);
            }
        }
        rt_thread_mdelay(80);
    }
    if (udp>=0) closesocket(udp);
    if (raised(&chosen)) {
        rt_base_t level=rt_hw_interrupt_disable();
        c->peer=status.peer;
        memcpy(c->pin,status.code,sizeof c->pin);
        rt_hw_interrupt_enable(level);
    }
}
static bool dial(connection_t *c) {
    c->fd=open_bound(SOCK_STREAM,c->address,0);
    if (c->fd<0) return false;
    struct sockaddr_in target=address(c->peer,SYNC_PORT);
    if (!connect(c->fd,(struct sockaddr *)&target,sizeof target)) return true;
    if (errno!=EINPROGRESS && errno!=EWOULDBLOCK) return false;
    while (connected(c)) {
        fd_set fds;
        FD_ZERO(&fds); FD_SET(c->fd,&fds);
        struct timeval t={0,80000};
        int n=select(c->fd+1,NULL,&fds,NULL,&t);
        if (n<0 && errno!=EINTR) return false;
        if (n>0) {
            int err=0;
            socklen_t len=sizeof err;
            return !getsockopt(c->fd,SOL_SOCKET,SO_ERROR,&err,&len) && !err;
        }
    }
    return false;
}
static int tls_send(void *ctx,const unsigned char *data,size_t n) {
    connection_t *c=ctx;
    if (!connected(c)) return MBEDTLS_ERR_SSL_TIMEOUT;
    int r=send(c->fd,data,n,0);
    if (r<0 && pending_error()) { rt_thread_mdelay(10);return MBEDTLS_ERR_SSL_WANT_WRITE; }
    return r>0?r:MBEDTLS_ERR_SSL_CONN_EOF;
}
static int tls_receive(void *ctx,unsigned char *data,size_t n) {
    connection_t *c=ctx;
    if (!connected(c)) return MBEDTLS_ERR_SSL_TIMEOUT;
    int r=recv(c->fd,data,n,0);
    if (r<0 && pending_error()) { rt_thread_mdelay(10);return MBEDTLS_ERR_SSL_WANT_READ; }
    return r>=0?r:MBEDTLS_ERR_SSL_CONN_EOF;
}
static bool exchange_io(void *ctx,void *data,size_t n,bool writing) {
    connection_t *c=ctx;
    return connected(c) && sync_tls_io(&c->tls,data,n,writing);
}
static bool wait_for(connection_t *c,unsigned *flag) {
    while (!raised(flag) && connected(c)) rt_thread_mdelay(40);
    return raised(flag) && connected(c);
}
static sync_phase_t run(connection_t *c) {
    network_interface_snapshot_t net;
    if (network_interface_snapshot(source,&net)!=RT_EOK || !net.ready ||
        !net.address || !net.netmask) return SYNC_OFFLINE;
    c->address=ntohl(net.address);
    c->mask=ntohl(net.netmask);
    if (host && !sync_tls_code(&c->tls,c->pin)) return SYNC_ERROR;
    timeout(c,DISCOVER_MS);
    rt_base_t level=rt_hw_interrupt_disable();
    status.local=c->address; status.mask=c->mask;
    if (host) memcpy(status.code,c->pin,sizeof c->pin);
    status.phase=host?SYNC_WAIT:SYNC_SEARCH;
    rt_hw_interrupt_enable(level);
    if (host) {
        if (!listen_for_join(c)) return SYNC_ERROR;
    } else discover(c);
    if (!connected(c) || !reading_sync_allowed(c->address,c->mask,c->peer)) return SYNC_ERROR;
    level=rt_hw_interrupt_disable();
    status.peer=c->peer;
    rt_hw_interrupt_enable(level);
    publish(SYNC_PAIR);
    timeout(c,PAIR_MS);
    if (!host && !dial(c)) return SYNC_ERROR;
    if (!sync_tls_pair(&c->tls,c->pin,c,tls_send,tls_receive)) return SYNC_REJECTED;
    mbedtls_platform_zeroize(c->pin,sizeof c->pin);
    timeout(c,APPROVE_MS);
    publish(SYNC_CONFIRM);
    unsigned char consent=host?1:0;
    if (host && !wait_for(c,&allowed)) return SYNC_ERROR;
    if (!exchange_io(c,&consent,1,host) || consent!=1) return SYNC_REJECTED;
    publish(SYNC_RUNNING);
    if (!wait_for(c,&presented)) return SYNC_ERROR;
    timeout(c,SESSION_MS);
    rx_link_t link={.ctx=c,.io=exchange_io,.cancelled=stopped,.checkpoint=checkpoint,.progress=progress,.session=session,
        .root=STORAGE_SD_ROOT "/books",.internal=STORAGE_FLASH_ROOT "/mogo",
        .card=STORAGE_SD_ROOT,.host=host};
    rx_progress_t p;
    return reading_exchange(&link,&p)?SYNC_DONE:SYNC_ERROR;
}
static void sync_worker(void *arg) {
    (void)arg;
    connection_t *c=mogo_calloc(1,sizeof *c);
    sync_phase_t result=SYNC_ERROR;
    if (c) {
        c->fd=-1;
        if (sync_tls_init(&c->tls,host)) result=run(c);
        if (c->fd>=0) closesocket(c->fd);
        sync_tls_release(&c->tls);
        if (result!=SYNC_DONE) {
            if (!card_ok()) result=SYNC_CARD;
            else if (c->offline) result=SYNC_OFFLINE;
            else if (c->timed_out) result=SYNC_TIMEOUT;
        }
        mbedtls_platform_zeroize(c,sizeof *c);
        mogo_free(c);
    }
    set(&refresh,0);
    publish(result);
    sleep_guard_release(&hold);
    set(&busy,0);
}
bool reading_sync_start(bool creator,bool hotspot,uint32_t card) {
    if (reading_sync_busy()) return false;
    session=card;
    host=creator;
    source=host && hotspot?NETWORK_WIFI_AP:NETWORK_WIFI;
    status=(sync_status_t){.phase=SYNC_START};
    if (!card_ok()) { publish(SYNC_CARD);return true; }
    epd_ota_snapshot_t ota;
    epd_ota_get_snapshot(&ota);
    if (ota.state==EPD_OTA_DOWNLOADING || ota.state==EPD_OTA_VERIFYING ||
        ota.state==EPD_OTA_REBOOTING || ota.state==EPD_OTA_CHECKING || !sleep_guard_acquire(&hold))
        return false;
    set(&stop,0); set(&refresh,0); set(&chosen,0); set(&allowed,0); set(&presented,0);
    set(&busy,1);
    rt_thread_t worker=epd_thread_create_psram("rdsync",sync_worker,NULL,32768,24,10);
    if (worker && rt_thread_startup(worker)==RT_EOK) return true;
    if (worker) rt_thread_delete(worker);
    sleep_guard_release(&hold);
    set(&busy,0);
    return false;
}
