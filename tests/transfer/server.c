// SPDX-License-Identifier: GPL-3.0-only
/* Loopback harness for the shipping HTTP handler. RTOS, SD mount and native
 * UI calls are replaced, but requests, data, files and web assets are real. */
#include <arpa/inet.h>
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include "portal_ui.h"

typedef int rt_base_t,rt_err_t,rt_tick_t,epd_service_t,epd_activity_work_t,epd_activity_guard_t;
typedef struct { bool mounted; uint64_t total,used; } storage_info_t;
#define RT_EOK 0
#define RT_EINVAL EINVAL
#define RT_ENOMEM ENOMEM
#define RT_EIO EIO
#define rt_hw_interrupt_disable() 0
#define rt_hw_interrupt_enable(x) (void)(x)
static rt_tick_t rt_tick_get(void) {
    struct timeval now;
    gettimeofday(&now,NULL);
    return (int)(now.tv_sec%86400)*1000+(int)now.tv_usec/1000;
}
#define rt_tick_from_millisecond(x) 2000
#define rt_thread_mdelay(x) usleep(1000*(x))
#define rt_thread_yield() ((void)0)
#define rt_kprintf printf
#define epd_locale_get() "zh_cn"
#define epd_service_cancelled(x) false
#define epd_service_sleep_acquire(x) true
#define epd_service_sleep_release(x) ((void)0)
#define epd_activity_work_open(a,b) ((void*)1)
#define epd_activity_work_enter(a,b) true
#define epd_activity_work_leave(a) ((void)0)
#define epd_activity_work_close(a) ((void)0)
#define closesocket close
#define lwip_ioctl ioctl
#define board_power_pending() false
#define system_reset_busy() false
#define system_reset_write_allowed() true
#define storage_lock() ((void)0)
#define storage_unlock() ((void)0)
#define storage_changing() false
#define storage_release_requested() false
#define storage_card_session() 1
#define storage_session_valid(v,s) ((s)==1)
#define storage_info(v,s) (*(s)=(storage_info_t){true,1ull<<32,0},true)
static bool storage_mkdirs(const char *dir) {
    if (!strncmp(dir,"card/pictures/",14)) mkdir("card/pictures",0700);
    return mkdir(dir,0700)==0 || errno==EEXIST;
}
static char signature_value[64];
bool portal_ui_request(portal_job_t *job) {
    if (job->command==WEB_SAVE_SIGNATURE) strcpy(signature_value,job->signature);
    if (job->command==WEB_SIGNATURE) strcpy(job->signature,signature_value);
    if (job->command==WEB_LOGS) job->logs=(device_log_status_t){.enabled=true,.lines=2};
    if (job->command==WEB_WALLPAPER) return access(job->path,R_OK)==0;
    return true;
}
/* FatFs ignores the mode parameter. The host requires owner permissions. */
#define mkdir(p,m) mkdir(p,0700)
#define open(p,f,m) open(p,f,0600)
#define STORAGE_SD_ROOT PORTAL_CARD_ROOT
#define storage_card_io_available() true
#include "../../src/mogo/services/tts_key.c"
#include "portal_files.c"
#include "portal_http.c"
void *portal_listener_memory_open(portal_listener_t *l,size_t n) { return malloc(n); }
void portal_listener_memory_close(portal_listener_t *l,void *p) { free(p); }
int portal_listener_wait(portal_listener_t *l,int fd) { return 1; }

int main(void) {
    signal(SIGPIPE,SIG_IGN);
    int server=socket(AF_INET,SOCK_STREAM,0);
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    socklen_t length=sizeof addr;
    assert(bind(server,(struct sockaddr *)&addr,length)==0);
    assert(getsockname(server,(struct sockaddr *)&addr,&length)==0 && listen(server,8)==0);
    char host[64];
    snprintf(host,sizeof host,"127.0.0.1:%d",ntohs(addr.sin_port));
    puts(host); fflush(stdout);
    for (;;) {
        static connection_t c;
        memset(&c,0,sizeof c);
        c.config.address=host;
        c.socket=accept(server,NULL,NULL);
        assert(c.socket>=0);
        struct timeval timeout={2,0};
        setsockopt(c.socket,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof timeout);
        handle(&c);
        close(c.socket);
        assert(portal_http_files_idle());
    }
}
