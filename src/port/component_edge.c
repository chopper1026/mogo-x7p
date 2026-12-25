// SPDX-License-Identifier: GPL-3.0-only
/* Read-only domestic gateway. HTTP/1.0 avoids transfer coding. This client has
 * no configurable destination, cookies, redirects, system clock or credentials. */
#include "weather_http.h"
#include "component_origin.h"
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <rtthread.h>
#include <lwip/sockets.h>
#include <lwip/inet.h>

static bool wait_io(int fd,bool writing,rt_tick_t start,const unsigned *stop) {
    while (!__atomic_load_n(stop,__ATOMIC_ACQUIRE) &&
           (rt_tick_t)(rt_tick_get()-start)<(rt_tick_t)rt_tick_from_millisecond(30000)) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(fd,&fds);
        struct timeval tv={0,100000};
        int n=select(fd+1,writing?NULL:&fds,writing?&fds:NULL,NULL,&tv);
        if (n>0) return true;
        if (n<0 && errno!=EINTR) return false;
    }
    return false;
}
static bool parse_headers(char *header,int *status,size_t *length,size_t cap) {
    if (sscanf(header,"HTTP/1.%*d %d",status)!=1 || *status<100 || *status>599) return false;
    char *line=strstr(header,"\r\n");
    if (!line) return false;
    for (line+=2;*line;) {
        char *end=strstr(line,"\r\n");
        if (!end) return false;
        if (end==line) return true;
        *end=0;
        char *value=strchr(line,':');
        if (!value || value==line || value[-1]==' ' || value[-1]=='\t') return false;
        *value++=0;
        while (*value==' ' || *value=='\t') ++value;
        if (!strcasecmp(line,"Content-Length")) {
            if (*length!=SIZE_MAX || !*value || strspn(value,"0123456789")!=strlen(value)) return false;
            *length=strtoul(value,NULL,10);
            if (*length>cap) return false;
        }
        if (!strcasecmp(line,"Transfer-Encoding") ||
            (!strcasecmp(line,"Content-Encoding") && strcasecmp(value,"identity"))) return false;
        line=end+2;
    }
    return false;
}
bool component_edge_get(const char *path,uint8_t *body,size_t limit,size_t *size,
                        const unsigned *stop,int *status) {
    if (!component_edge_allowed(path) || __atomic_load_n(stop,__ATOMIC_ACQUIRE)) return false;
    char buffer[4097];
    int n=snprintf(buffer,sizeof buffer,"GET %s HTTP/1.0\r\nHost: %s:%d\r\n"
        "User-Agent: Mogo-X7pro/1.0\r\nAccept: */*\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
        path,COMPONENT_EDGE,COMPONENT_PORT);
    if (n<=0 || (size_t)n>=sizeof buffer) return false;
    rt_tick_t start=rt_tick_get();
    int fd=socket(AF_INET,SOCK_STREAM,0);
    if (fd<0) return false;
    bool ok=false;
    unsigned long yes=1;
    struct sockaddr_in peer={.sin_family=AF_INET,.sin_port=htons(COMPONENT_PORT)};
    peer.sin_addr.s_addr=inet_addr(COMPONENT_EDGE);
    if (lwip_ioctl(fd,FIONBIO,&yes)<0) goto done;
    if (connect(fd,(struct sockaddr *)&peer,sizeof peer)<0) {
        int err=0;
        socklen_t len=sizeof err;
        if ((errno!=EINPROGRESS && errno!=EWOULDBLOCK) || !wait_io(fd,true,start,stop) ||
            getsockopt(fd,SOL_SOCKET,SO_ERROR,&err,&len) || err) goto done;
    }
    for (int sent=0;sent<n;) {
        if (!wait_io(fd,true,start,stop)) goto done;
        int k=send(fd,buffer+sent,n-sent,0);
        if (k<=0) goto done;
        sent+=k;
    }
    size_t used=0,length=SIZE_MAX;
    bool headers=true;
    *size=0;
    while (wait_io(fd,false,start,stop)) {
        n=recv(fd,buffer+used,sizeof(buffer)-1-used,0);
        if (n<0) break;
        if (!n) { ok=!headers && length==SIZE_MAX && *size; break; }
        used+=n;
        char *data=buffer;
        if (headers) {
            buffer[used]=0;
            char *end=strstr(buffer,"\r\n\r\n");
            if (!end) {
                if (used==sizeof(buffer)-1) break;
                continue;
            }
            data=end+4;
            used-=data-buffer;
            char saved=*data;
            *data=0;
            if (!parse_headers(buffer,status,&length,limit)) break;
            *data=saved;
            headers=false;
        }
        if (used>limit-*size || used>length-*size) break;
        memcpy(body+*size,data,used);
        *size+=used;
        used=0;
        if (*size==length) { ok=true; break; }
    }
done:
    closesocket(fd);
    return ok && !__atomic_load_n(stop,__ATOMIC_ACQUIRE);
}
