#include "services/tts_key.h"
#include "storage_internal.h"
#include "portal_http.h"
#include "portal_listener.h"
#include "portal.h"
#include "portal_protocol.h"
#include "portal_assets.h"
#include "portal_files.h"
#include "portal_ui.h"
#include "services/system_log_core.h"
#include <strings.h>
#include "epd_activity_work.h"
#include "storage_file.h"
#include "system_reset_guard.h"
#include "boards/board_service.h"
#include "platform/epd_locale.h"
#include <dfs_posix.h>
#include <cJSON.h>
#include <rthw.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <lwip/sockets.h>
#include <lwip/inet.h>
/* Keep file descriptors on DFS; socket operations use the lwIP entry points. */
#undef read
#undef write
#undef close
#undef fcntl
#undef ioctl

#define IO_SIZE 32768
#define RESPONSE_SIZE 32768
typedef struct
{
    portal_http_config_t config;
    portal_request_t request;
    int socket;
    char header[PORTAL_HEADER_MAX], path[PORTAL_PATH_MAX], relative[PORTAL_PATH_MAX];
    unsigned char io[IO_SIZE];
    char response[RESPONSE_SIZE];
    size_t initial, consumed, header_bytes;
    uint32_t session;
} connection_t;
static bool files_blocked;
static unsigned file_users;
static unsigned upload_serial;
static portal_upload_t progress;

void portal_upload_snapshot(portal_upload_t *out)
{
    rt_base_t level=rt_hw_interrupt_disable();
    *out=progress;
    rt_hw_interrupt_enable(level);
}

static void upload_begin(const connection_t *c)
{
    portal_upload_t next={.active=true,.total=(uint32_t)c->request.length};
    const char *name=strrchr(c->path,'/')+1;
    size_t n=strlen(name);
    if (n>=sizeof next.name) {
        n=sizeof next.name-1;
        while (n && ((unsigned char)name[n]&0xc0)==0x80) --n;
    }
    memcpy(next.name,name,n);
    rt_base_t level=rt_hw_interrupt_disable();
    next.revision=progress.revision+1;
    next.completed=progress.completed;
    progress=next;
    rt_hw_interrupt_enable(level);
}

static void upload_progress(uint32_t remaining,int result)
{
    rt_base_t level=rt_hw_interrupt_disable();
    progress.received=progress.total-remaining;
    if (result) {
        progress.active=false;
        progress.failed=result!=200;
        if (!progress.failed) ++progress.completed;
    }
    ++progress.revision;
    rt_hw_interrupt_enable(level);
}

void portal_http_storage_block(bool blocked)
{
    rt_base_t level=rt_hw_interrupt_disable(); files_blocked=blocked; rt_hw_interrupt_enable(level);
}
bool portal_http_files_idle(void)
{
    rt_base_t level=rt_hw_interrupt_disable(); bool idle=file_users==0; rt_hw_interrupt_enable(level);
    return idle;
}
bool portal_http_storage_idle(void)
{
    return portal_http_files_idle();
}
static bool cancelled(connection_t *c)
{
    return epd_service_cancelled(c->config.service) || board_power_pending() || system_reset_busy() ||
        (c->config.keep_running && !c->config.keep_running());
}
static bool card_ready(connection_t *c)
{ return !files_blocked && !storage_changing() && !storage_release_requested() && storage_session_valid(STORAGE_SD,c->session); }
static bool file_begin(connection_t *c)
{
    rt_base_t level=rt_hw_interrupt_disable(); bool ok=!files_blocked;
    if (ok) ++file_users;
    rt_hw_interrupt_enable(level);
    if (!ok) return false;
    c->session=storage_card_session();
    if (card_ready(c)) return true;
    level=rt_hw_interrupt_disable(); --file_users; rt_hw_interrupt_enable(level); return false;
}
static void file_end(void)
{ rt_base_t level=rt_hw_interrupt_disable(); --file_users; rt_hw_interrupt_enable(level); }
static int socket_io(connection_t *c,void *buffer,size_t size,bool writing)
{
    rt_tick_t start=rt_tick_get();
    const rt_tick_t idle_timeout=rt_tick_from_millisecond(15000);
    while (!cancelled(c))
    {
        int n=writing?send(c->socket,buffer,size,0):recv(c->socket,buffer,size,0);
        int error=errno;
        if (n>=0) return n;
        if (error!=EINTR && error!=EAGAIN && error!=EWOULDBLOCK) return -1;
        if ((rt_tick_t)(rt_tick_get()-start)>=idle_timeout)
        { errno=ETIMEDOUT; return -1; }
        /* The short socket timeout bounds cancellation latency. A
         * temporary timeout is not EOF; wait for progress within this limit. */
        rt_thread_mdelay(1);
    }
    errno=ECANCELED;
    return -1;
}
static bool send_all(connection_t *c,const void *data,size_t length)
{
    const unsigned char *p=data;
    while (length && !cancelled(c))
    {
        size_t chunk=length>IO_SIZE?IO_SIZE:length;
        int n=socket_io(c,(void *)p,chunk,true);
        if (n<=0)
        {
            int error=errno;
            rt_kprintf("portal: send failed rc=%d errno=%d remaining=%lu\n",n,error,(unsigned long)length);
            return false;
        }
        p+=n; length-=n;
    }
    return !length;
}
static bool headers(connection_t *c,int status,const char *type,uint64_t length,const char *extra)
{
    char head[1400],length_header[64]="";
    if (length!=UINT64_MAX)
        snprintf(length_header,sizeof length_header,"Content-Length: %llu\r\n",(unsigned long long)length);
    int n=snprintf(head,sizeof(head),"HTTP/1.1 %d %s\r\nContent-Type: %s\r\n%sConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: same-origin\r\nContent-Security-Policy: default-src 'self'; %simg-src 'self' data: blob:; style-src 'self' 'unsafe-inline'; frame-ancestors 'none'; base-uri 'none'; form-action 'self'\r\n%s\r\n",
        status,status<300?"OK":"Error",type,length_header,!strcmp(c->request.target,"/tts") ?
        "script-src 'sha256-G/XYKHFzZryjbjZL9k/EFQ6259YQPk3K4OK3DCc3nNo='; " : "",extra?extra:"");
    return n>0 && n<(int)sizeof(head) && send_all(c,head,(size_t)n);
}
static bool reply(connection_t *c,int status,const char *body,const char *extra)
{
    char error[96];
    if (status>=400 && (!body || !strcmp(body,"{}")))
    {
        const char *code=status==400?"invalid_request":status==403?"forbidden":
            status==404?"not_found":status==409?"conflict":status==413?"payload_too_large":
            status==417?"expectation_failed":status==431?"headers_too_large":status==503?"unavailable":
            status==507?"storage_full":"internal_error";
        snprintf(error,sizeof(error),"{\"error\":\"%s\"}",code); body=error;
    }
    size_t n=body?strlen(body):0;
    return headers(c,status,"application/json; charset=utf-8",n,extra) && (!n || send_all(c,body,n));
}
static void failure(connection_t *c,int status)
{ reply(c,status,"{}",NULL); }
static bool read_header(connection_t *c)
{
    size_t n=0;
    while (n<PORTAL_HEADER_MAX-1 && !cancelled(c))
    {
        int got=socket_io(c,c->header+n,PORTAL_HEADER_MAX-1-n,false);
        if (got<=0) return false;
        n+=(size_t)got; c->header[n]=0;
        char *end=strstr(c->header,"\r\n\r\n");
        if (end)
        {
            c->header_bytes=(size_t)(end-c->header)+4;
            c->initial=n-c->header_bytes; c->consumed=0;
            /* Parsing terminates the header at its end; retain any body bytes. */
            if (c->initial) memcpy(c->io,c->header+c->header_bytes,c->initial);
            int error=portal_request_parse(c->header,c->header_bytes,&c->request);
            if (error) { failure(c,error); return false; }
            if (c->initial>c->request.length) { failure(c,400); return false; }
            return true;
        }
    }
    failure(c,431); return false;
}
static int receive(connection_t *c,void *buffer,size_t size)
{
    if (cancelled(c)) return -1;
    if (c->consumed<c->initial)
    {
        size_t n=c->initial-c->consumed; if (n>size) n=size;
        memcpy(buffer,c->io+c->consumed,n); c->consumed+=n; return (int)n;
    }
    return socket_io(c,buffer,size,false);
}
static bool json_depth_bounded(const char *text,size_t length)
{
    unsigned depth=0; bool quoted=false;
    for (size_t i=0;i<length;++i)
    {
        char ch=text[i];
        if (quoted)
        {
            if (ch=='\\') { if (++i==length) return false; }
            else if (ch=='"') quoted=false;
        }
        else if (ch=='"') quoted=true;
        else if (ch=='{' || ch=='[') { if (++depth>16) return false; }
        else if (ch=='}' || ch==']') { if (!depth) return false; --depth; }
    }
    return !quoted && !depth;
}
static cJSON *body_json(connection_t *c)
{
    if (!c->request.has_length || c->request.length>=PORTAL_JSON_MAX) { failure(c,413); return NULL; }
    if (c->request.expect_continue && !send_all(c,"HTTP/1.1 100 Continue\r\n\r\n",25)) return NULL;
    size_t n=0;
    while (n<c->request.length)
    { int got=receive(c,c->response+n,(size_t)c->request.length-n); if (got<=0) return NULL; n+=(size_t)got; }
    c->response[n]=0;
    if (cancelled(c)) return NULL;
    /* Bound recursive parsing before cJSON uses the service thread's stack. */
    bool safe=!memchr(c->response,0,n) && !strstr(c->response,"\\u0000") &&
              json_depth_bounded(c->response,n);
    cJSON *json=safe?cJSON_ParseWithOpts(c->response,NULL,1):NULL;
    if (!json) {
        if (!strcmp(c->request.target,"/api/tts-key")) reply(c,400,"{\"error\":\"JSON 格式无效\"}",NULL);
        else failure(c,400);
    }
    return json;
}
static void string_field(portal_json_t *j,const char *name,const char *value)
{ portal_json_string(j,name); portal_json_raw(j,":"); portal_json_string(j,value); }
static void info(connection_t *c)
{
    storage_info_t sd={0};
    bool ready=!files_blocked && storage_info(STORAGE_SD,&sd) && sd.mounted;
    uint64_t free_bytes=ready && sd.total>=sd.used ? sd.total-sd.used : 0;
    snprintf(c->response,sizeof c->response,
        "{\"mode\":\"%s\",\"locale\":\"%s\",\"is_flash\":%s,\"free_bytes\":%llu,"
        "\"file_limit\":2147483647,\"relative_path_limit\":238,\"book_name_limit\":120,\"media_name_limit\":120}",
        c->config.keep_awake?"ap":"sta",!strcmp(epd_locale_get(),"en_us")?"en":"zh-CN",
        ready?"false":"true",(unsigned long long)free_bytes);
    reply(c,200,c->response,NULL);
}

static bool requested_path(connection_t *c,bool root)
{
    c->relative[0]=0;
    int result=portal_query_value(c->request.target,"path",c->relative,sizeof c->relative);
    return result>=0 && (root || *c->relative) && portal_web_path(c->relative,c->path,sizeof c->path);
}

static bool shortcut(const char *path)
{
    static const char *const dirs[]={"books","fonts","pictures","pictures/wallpapers",
                                     "pictures/covers","pictures/backgrounds"};
    for (unsigned i=0;i<sizeof dirs/sizeof *dirs;i++)
        if (!strcmp(path,dirs[i])) return true;
    return false;
}

static bool extension(const char *name,const char *suffix)
{
    const char *dot=strrchr(name,'.');
    return dot && dot!=name && !strcasecmp(dot,suffix);
}

static bool named_path(connection_t *c,const char *dir)
{
    char name[256];
    if (!portal_query(c->request.target,"name",name,sizeof name) || !*name || strchr(name,'/')) return false;
    int n=snprintf(c->relative,sizeof c->relative,"%s/%s",dir,name);
    return n>0 && n<(int)sizeof c->relative && portal_web_path(c->relative,c->path,sizeof c->path);
}

static bool unsigned_query(connection_t *c,const char *key,unsigned fallback,unsigned limit,unsigned *out)
{
    char value[24]; *out=fallback;
    int result=portal_query_value(c->request.target,key,value,sizeof(value));
    if (!result) return true;
    if (result<0) return false;
    if (!*value) return false;
    uint64_t n=0; for (char *p=value;*p;++p) { if (*p<'0'||*p>'9') return false; n=n*10+(unsigned)(*p-'0'); if (n>limit) return false; }
    *out=(unsigned)n; return true;
}
static void entry_json(portal_json_t *j,const char *name,const struct stat *st)
{
    portal_json_raw(j,"{"); string_field(j,"name",name);
    portal_json_raw(j,S_ISDIR(st->st_mode)?",\"directory\":true":",\"directory\":false");
    portal_json_raw(j,",\"size\":"); portal_json_number(j,st->st_size);
    portal_json_raw(j,",\"mtime\":"); portal_json_number(j,st->st_mtime);
    portal_json_raw(j,"}");
}

static void list(connection_t *c)
{
    unsigned page;
    if (!requested_path(c,true) || !unsigned_query(c,"page",0,1000000,&page)) { failure(c,400); return; }
    if (!file_begin(c)) { failure(c,503); return; }
    portal_json_t j; portal_json_init(&j,c->response,sizeof c->response);
    portal_json_raw(&j,"{\"items\":[");
    storage_lock();
    DIR *directory=card_ready(c)?opendir(c->path):NULL;
    bool empty=!directory && (errno==ENOENT || errno==-ENOENT) && shortcut(c->relative);
    storage_unlock();
    if (!directory && !empty) { file_end(); failure(c,404); return; }
    unsigned count=0;
    while (directory && !cancelled(c)) {
        char child[PORTAL_PATH_MAX],full[PORTAL_PATH_MAX];
        struct stat st;
        storage_lock();
        struct dirent *e=card_ready(c)?readdir(directory):NULL;
        if (!e) { storage_unlock(); break; }
        int n=snprintf(child,sizeof child,"%s%s%s",c->relative,*c->relative?"/":"",e->d_name);
        if (n>0 && n<(int)sizeof child && portal_web_path(child,full,sizeof full) && stat(full,&st)==0) {
            if (count/20==page) {
                if (count%20) portal_json_raw(&j,",");
                entry_json(&j,e->d_name,&st);
            }
            count++;
        }
        storage_unlock();
    }
    storage_lock();
    if (directory) closedir(directory);
    bool ready=card_ready(c);
    storage_unlock();
    file_end();
    if (!ready) { failure(c,503); return; }
    portal_json_raw(&j,"],\"total\":"); portal_json_number(&j,count);
    portal_json_raw(&j,",\"pages\":"); portal_json_number(&j,count?(count+19)/20:1);
    portal_json_raw(&j,"}");
    reply(c,j.failed?500:200,j.failed?"{}":c->response,NULL);
}

/* The caller pins the card. Never hold the storage lock while sending. */
static bool stream_file(connection_t *c,int fd,uint64_t remaining)
{
    while (remaining && card_ready(c) && !cancelled(c)) {
        size_t amount=remaining>IO_SIZE?IO_SIZE:(size_t)remaining;
        storage_lock();
        int got=card_ready(c)?read(fd,c->io,amount):-1;
        storage_unlock();
        if (got<=0 || !send_all(c,c->io,(size_t)got)) return false;
        remaining-=(unsigned)got;
    }
    return !remaining;
}

static void download(connection_t *c,bool text)
{
    if (!file_begin(c)) { failure(c,503); return; }
    struct stat st={0}; storage_lock();
    int fd=card_ready(c)&&stat(c->path,&st)==0&&S_ISREG(st.st_mode)?open(c->path,O_RDONLY,0):-1;
    storage_unlock();
    if (fd<0) { file_end(); failure(c,404); return; }
    const unsigned char *name=(const unsigned char *)strrchr(c->path,'/')+1;
    char disposition[900]="Content-Disposition: attachment; filename=\"download\"; filename*=UTF-8''";
    size_t used=strlen(disposition); const char *digits="0123456789ABCDEF";
    while (*name && used+5<sizeof(disposition)) { disposition[used++]='%'; disposition[used++]=digits[*name>>4]; disposition[used++]=digits[*name&15]; ++name; }
    memcpy(disposition+used,"\r\n",3);
    if (headers(c,200,text?"text/plain; charset=utf-8":"application/octet-stream",
                (uint64_t)st.st_size,text?NULL:disposition))
        stream_file(c,fd,st.st_size);
    storage_lock(); close(fd); storage_unlock(); file_end();
}
static void upload(connection_t *c,const char *dir)
{
    unsigned replace=0,wallpaper=0;
    if (!c->request.has_length || !unsigned_query(c,"overwrite",0,1,&replace) ||
        !unsigned_query(c,"wallpaper",0,1,&wallpaper) ||
        (wallpaper && (!dir || strcmp(dir,"pictures")))) { failure(c,400); return; }
    if (wallpaper) dir="pictures/wallpapers";
    if (!(dir ? named_path(c,dir) : requested_path(c,false))) { failure(c,400); return; }
    const char *name=strrchr(c->path,'/')+1;
    uint32_t limit=INT32_MAX;
    if (dir) {
        bool valid;
        if (!strcmp(dir,"books"))
            valid=extension(name,".epub") || extension(name,".txt") || extension(name,".mobi") || extension(name,".azw3");
        else if (!strcmp(dir,"fonts")) {
            valid=extension(name,".ttf") || extension(name,".otf");
            limit=32u<<20;
        } else {
            valid=extension(name,".jpg") || (!wallpaper && (extension(name,".jpeg") || extension(name,".png")));
            limit=wallpaper?(2u<<20):(20u<<20);
        }
        if (!valid || !c->request.length || strlen(name)>120) { failure(c,400); return; }
    }
    if (c->request.length>limit) { failure(c,413); return; }
    if (!file_begin(c)) { failure(c,503); return; }
    char parent[PORTAL_PATH_MAX];
    strcpy(parent,c->path);
    *strrchr(parent,'/')=0;
    if (strcmp(parent,PORTAL_CARD_ROOT) && shortcut(parent+sizeof(PORTAL_CARD_ROOT)) &&
        (!card_ready(c) || cancelled(c) || !storage_mkdirs(parent))) { file_end(); failure(c,503); return; }
    struct stat st; char temporary[PORTAL_PATH_MAX]; strcpy(temporary,c->path);
    char *base=strrchr(temporary,'/')+1;
    size_t name_capacity=sizeof(temporary)-(size_t)(base-temporary);
    if (name_capacity<24) { file_end(); failure(c,400); return; }
    upload_begin(c);
    storage_lock();
    bool exists=stat(c->path,&st)==0;
    int fd=-1,status=200;
    if (cancelled(c) || !card_ready(c) || !system_reset_write_allowed()) status=503;
    else if (exists && (!replace || !S_ISREG(st.st_mode))) status=409;
    else
    {
        for (unsigned attempt=0;attempt<64;++attempt)
        {
            snprintf(base,name_capacity,".portal-upload-%08x",++upload_serial);
            fd=open(temporary,O_CREAT|O_EXCL|O_WRONLY,0);
            if (fd>=0 || (errno!=EEXIST && errno!=-EEXIST)) break;
        }
        if (fd<0) status=507;
    }
    storage_unlock();
    if (fd<0) { upload_progress(c->request.length,status); file_end(); failure(c,status); return; }
    if (c->request.expect_continue && !send_all(c,"HTTP/1.1 100 Continue\r\n\r\n",25)) status=400;
    uint64_t remaining=c->request.length;
    /* Preserve bytes coalesced with the HTTP header before using the I/O buffer. */
    if (status==200 && c->initial)
    {
        storage_lock(); int written=card_ready(c)&&!cancelled(c)?write(fd,c->io,c->initial):-1; storage_unlock();
        if (written!=(int)c->initial) status=507; else remaining-=c->initial;
        c->consumed=c->initial;
        upload_progress(remaining,0);
    }
    while (status==200 && remaining)
    {
        if (!card_ready(c) || cancelled(c)) { status=503; break; }
        int got=receive(c,c->io,remaining>IO_SIZE?IO_SIZE:(size_t)remaining);
        if (got<=0) { status=400; break; }
        storage_lock(); int written=card_ready(c)&&!cancelled(c)?write(fd,c->io,(size_t)got):-1; storage_unlock();
        if (written!=got) { status=507; break; } remaining-=(unsigned)got;
        upload_progress(remaining,0);
    }
    storage_lock();
    if (status==200 && cancelled(c)) status=403;
    if (status==200 && fsync(fd)!=0) status=507;
    if (close(fd)!=0 && status==200) status=507;
    if (status==200 && (!card_ready(c) || !system_reset_write_allowed() || cancelled(c))) status=503;
    if (status==200 && !replace && stat(c->path,&st)==0) status=409;
    if (status==200)
    {
        /* Configuration-file recovery owns fixed .old names. User files do
         * not: reserve a separate backup name without removing existing data. */
        char backup[PORTAL_PATH_MAX]; strcpy(backup,temporary);
        char *base=strrchr(backup,'/')+1;
        snprintf(base,sizeof(backup)-(size_t)(base-backup),".portal-backup-%08x",upload_serial);
        status=cancelled(c)?403:portal_upload_publish(temporary,c->path,backup,replace!=0);
    }
    if (status!=200 && storage_session_valid(STORAGE_SD,c->session)) unlink(temporary);
    storage_unlock();
    if (status==200 && wallpaper) {
        portal_job_t job={.command=WEB_WALLPAPER,.session=c->session};
        strcpy(job.path,c->path);
        if (cancelled(c) || !portal_ui_request(&job)) status=503;
    }
    file_end();
    upload_progress(remaining,status);
    reply(c,status,"{}",NULL);
}

static bool writable(connection_t *c)
{
    return card_ready(c) && !cancelled(c) && system_reset_write_allowed();
}

/* Called with the storage lock. Drop it between chunks, then recheck the
 * pinned card and foreground page before touching either file again. */
static int copy_file(connection_t *c,const char *from,const char *to)
{
    int in=open(from,O_RDONLY,0);
    if (in<0) return 404;
    int out=open(to,O_WRONLY|O_CREAT|O_EXCL,0);
    if (out<0) { close(in); return 409; }
    int status=200;
    while (true) {
        if (!writable(c)) { status=503; break; }
        int n=read(in,c->io,sizeof c->io);
        if (!n) break;
        if (n<0 || write(out,c->io,n)!=n) { status=507; break; }
        storage_unlock();
        rt_thread_yield();
        storage_lock();
    }
    if (status==200 && fsync(out)!=0) status=507;
    if (close(out)!=0) status=507;
    close(in);
    if (status!=200 && storage_session_valid(STORAGE_SD,c->session)) unlink(to);
    return status;
}

/* Bound recursion and reuse the two full paths. A validation pass rejects
 * private descendants before deleting or renaming a directory. */
typedef enum { CHECK_TREE, DELETE_TREE, COPY_TREE } tree_action_t;
static int edit_tree(connection_t *c,tree_action_t action,unsigned depth,unsigned *nodes)
{
    if (!writable(c)) return 503;
    if (depth>8 || ++*nodes>1000) return 400;
    char *src=c->path,*dst=c->relative;
    struct stat st;
    if (stat(src,&st)!=0) return 404;
    if (S_ISREG(st.st_mode)) {
        if (action==COPY_TREE) return copy_file(c,src,dst);
        return action==DELETE_TREE && unlink(src)!=0?500:200;
    }
    if (!S_ISDIR(st.st_mode)) return 403;
    DIR *dir=opendir(src);
    if (!dir) return 503;
    int status=200;
    if (action==COPY_TREE && mkdir(dst,0)!=0) status=409;
    size_t a=strlen(src),b=strlen(dst);
    while (status==200) {
        if (!writable(c)) { status=503; break; }
        errno=0;
        struct dirent *entry=readdir(dir);
        if (!entry) { if (errno) status=500; break; }
        const char *name=entry->d_name;
        if (!strcmp(name,".") || !strcmp(name,"..")) continue;
        size_t n=strlen(name)+2;
        if (a+n>PORTAL_PATH_MAX || b+n>PORTAL_PATH_MAX) { status=400; break; }
        src[a]='/'; strcpy(src+a+1,name);
        dst[b]='/'; strcpy(dst+b+1,name);
        if (!portal_web_path(src+sizeof(PORTAL_CARD_ROOT),c->response,sizeof c->response) ||
            !portal_web_path(dst+sizeof(PORTAL_CARD_ROOT),c->response,sizeof c->response)) status=403;
        else status=edit_tree(c,action,depth+1,nodes);
        src[a]=dst[b]=0;
    }
    closedir(dir);
    if (status==200 && action==DELETE_TREE && (!writable(c) || rmdir(src)!=0)) status=409;
    return status;
}

static const char *field(cJSON *body,const char *name)
{
    cJSON *value=cJSON_GetObjectItemCaseSensitive(body,name);
    return cJSON_IsString(value)?value->valuestring:NULL;
}

static void edit_files(connection_t *c)
{
    cJSON *body=body_json(c);
    if (!body) return;
    const char *action=field(body,"action"),*path=field(body,"path"),*target=field(body,"target");
    bool create=action && !strcmp(action,"mkdir"),remove=action && !strcmp(action,"delete");
    bool move=action && !strcmp(action,"rename"),copy=action && !strcmp(action,"copy");
    int status=400;
    if (!(create || remove || move || copy) || !portal_web_path(path,c->path,sizeof c->path) ||
        (!create && !*path)) goto done;
    if (remove) strcpy(c->relative,c->path);
    else {
        if (!portal_web_path(target,c->relative,sizeof c->relative) || !*target) goto done;
        const char *end=create?c->path+strlen(c->path):strrchr(c->path,'/');
        size_t prefix=(size_t)(end-c->path);
        if (strrchr(c->relative,'/')!=c->relative+prefix || memcmp(c->path,c->relative,prefix)) goto done;
    }
    status=503;
    if (!file_begin(c)) goto done;
    if (create && shortcut(path) && writable(c)) storage_mkdirs(c->path);
    storage_lock();
    struct stat st;
    if (!writable(c)) status=503;
    else if (!remove && stat(c->relative,&st)==0) status=409;
    else if (create) status=mkdir(c->relative,0)==0?200:500;
    else {
        unsigned nodes=0;
        status=edit_tree(c,CHECK_TREE,0,&nodes);
        nodes=0;
        if (status==200 && writable(c)) {
            if (move) status=rename(c->path,c->relative)==0?200:500;
            else status=edit_tree(c,remove?DELETE_TREE:COPY_TREE,0,&nodes);
        } else if (status==200) status=503;
    }
    storage_unlock();
    file_end();
done:
    cJSON_Delete(body);
    reply(c,status,"{}",NULL);
}

static void signature(connection_t *c,bool save)
{
    portal_job_t job={.command=save?WEB_SAVE_SIGNATURE:WEB_SIGNATURE};
    if (save) {
        if (!c->request.has_length || c->request.length>=sizeof job.signature) { failure(c,413); return; }
        if (c->request.expect_continue && !send_all(c,"HTTP/1.1 100 Continue\r\n\r\n",25)) return;
        size_t n=0;
        while (n<c->request.length) {
            int got=receive(c,job.signature+n,c->request.length-n);
            if (got<=0) return;
            n+=(size_t)got;
        }
        if (memchr(job.signature,0,n) || !portal_valid_text(job.signature)) { failure(c,400); return; }
    }
    if (cancelled(c) || !portal_ui_request(&job)) { failure(c,503); return; }
    portal_json_t j; portal_json_init(&j,c->response,sizeof c->response);
    portal_json_raw(&j,"{"); string_field(&j,"signature",job.signature); portal_json_raw(&j,"}");
    reply(c,200,c->response,NULL);
}

/* Only the two diagnostic files and public TXT exports are eligible. Never
 * accept a URL path under the private reader metadata directory. */
static void exports(connection_t *c,bool logs,bool download_all)
{
    portal_job_t job={.command=WEB_LOGS};
    if (logs && !portal_ui_request(&job)) { failure(c,503); return; }
    if (!file_begin(c)) {
        if (download_all) failure(c,503);
        else reply(c,200,"{\"sd_ready\":false,\"available\":false,\"files\":[]}",NULL);
        return;
    }
    portal_json_t j; portal_json_init(&j,c->response,sizeof c->response);
    portal_json_raw(&j,"{\"sd_ready\":true,\"files\":[");
    unsigned count=0;
    uint64_t bytes=0;
    /* A large highlights collection may exceed one response buffer. */
    bool streaming=false;
    storage_lock();
    DIR *dir=!logs && card_ready(c)?opendir(PORTAL_CARD_ROOT "/highlights"):NULL;
    const char *paths[]={SYSLOG_BACKUP_PATH,SYSLOG_PATH};
    bool ok=true;
    for (unsigned i=0;ok && card_ready(c) && !cancelled(c) && count<256;i++) {
        if (logs) {
            if (i>=2) break;
            strcpy(c->path,paths[i]);
        } else {
            struct dirent *entry=dir?readdir(dir):NULL;
            if (!entry) break;
            if (!extension(entry->d_name,".txt")) continue;
            int n=snprintf(c->relative,sizeof c->relative,"highlights/%s",entry->d_name);
            if (n<0 || n>=(int)sizeof c->relative || !portal_web_path(c->relative,c->path,sizeof c->path)) continue;
        }
        struct stat st;
        if (stat(c->path,&st)!=0 || !S_ISREG(st.st_mode)) continue;
        if (download_all) {
            int fd=open(c->path,O_RDONLY,0);
            if (fd<0) { ok=false; break; }
            storage_unlock();
            if (!count) {
                const char *disposition=logs?"Content-Disposition: attachment; filename=mogo-syslog.log\r\n":
                                             "Content-Disposition: attachment; filename=mogo-highlights.txt\r\n";
                ok=headers(c,200,"text/plain; charset=utf-8",UINT64_MAX,disposition);
            } else ok=send_all(c,"\n",1);
            if (ok) ok=stream_file(c,fd,st.st_size);
            storage_lock();
            close(fd);
        } else {
            if (j.used>sizeof c->response-2048) {
                storage_unlock();
                if (!streaming) ok=headers(c,200,"application/json; charset=utf-8",UINT64_MAX,NULL);
                streaming=true;
                if (ok) ok=send_all(c,j.data,j.used);
                portal_json_init(&j,c->response,sizeof c->response);
                storage_lock();
            }
            if (count) portal_json_raw(&j,",");
            char *name=strrchr(c->path,'/')+1;
            if (logs) entry_json(&j,name,&st);
            else {
                portal_json_raw(&j,"{"); string_field(&j,"name",name);
                *strrchr(name,'.')=0;
                portal_json_raw(&j,","); string_field(&j,"title",name);
                portal_json_raw(&j,",\"size\":"); portal_json_number(&j,st.st_size);
                portal_json_raw(&j,",\"mtime\":"); portal_json_number(&j,st.st_mtime);
                portal_json_raw(&j,"}");
            }
            if (j.failed) break;
        }
        count++;
        bytes+=st.st_size;
    }
    if (dir) closedir(dir);
    storage_unlock();
    file_end();
    if (download_all) { if (!count) failure(c,ok?404:503); return; }
    portal_json_raw(&j,bytes?"],\"available\":true":"],\"available\":false");
    if (logs) {
        device_log_status_t *s=&job.logs;
        portal_json_raw(&j,s->enabled?",\"enabled\":true":",\"enabled\":false");
        portal_json_raw(&j,",\"total_bytes\":"); portal_json_number(&j,bytes);
        portal_json_raw(&j,",\"written_lines\":"); portal_json_number(&j,s->lines);
        portal_json_raw(&j,",\"dropped_lines\":"); portal_json_number(&j,s->dropped);
        portal_json_raw(&j,",\"io_errors\":"); portal_json_number(&j,s->errors);
    }
    portal_json_raw(&j,"}");
    if (streaming) send_all(c,j.data,j.used);
    else reply(c,j.failed?500:200,j.failed?"{}":c->response,NULL);
}

static void key_request(connection_t *c,bool get,bool post)
{
    char mask[TTS_KEY_MASK_BYTES]={0};
    if (!get && (!portal_http_files_idle() || storage_changing() || storage_release_requested())) {
        reply(c,409,post?"{\"error\":\"正在传输，请完成后再保存密钥\"}":
                         "{\"error\":\"正在传输，请完成后重试\"}",NULL);
        return;
    }
    bool ready=file_begin(c);
    if (get) {
        char key[TTS_KEY_BYTES];
        bool configured=ready && tts_load_key_for(c->session,key) && tts_key_mask(key,mask);
        tts_clear_key(key);
        bool changed=ready && !card_ready(c);
        if (ready) file_end();
        if (changed) { reply(c,500,"{\"error\":\"读取听书密钥状态失败\"}",NULL); return; }
        snprintf(c->response,sizeof c->response,
            "{\"sd_ready\":%s,\"configured\":%s,\"masked\":\"%s\"}",
            ready?"true":"false",configured?"true":"false",mask);
        reply(c,200,c->response,NULL);
        return;
    }
    if (!ready) {
        reply(c,503,"{\"error\":\"保存失败，请确认 TF 卡已插入且可写\"}",NULL);
        return;
    }
    if (!post) {
        bool ok=writable(c) && tts_key_delete_for(c->session);
        if (ok) tts_web_publish(c->session,TTS_WEB_DELETED);
        reply(c,ok?200:500,ok?"{\"ok\":true}":"{\"error\":\"删除密钥失败\"}",NULL);
    } else if (!c->request.length || c->request.length>=512) {
        reply(c,400,"{\"error\":\"请求内容无效或过长\"}",NULL);
    } else {
        cJSON *json=body_json(c);
        if (json) {
            char key[TTS_KEY_BYTES]={0};
            char *raw=(char *)field(json,"key");
            bool verify=cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(json,"verify"));
            if (!raw) reply(c,400,"{\"error\":\"缺少密钥内容\"}",NULL);
            else if (!tts_key_sanitize(raw,strlen(raw),key))
                reply(c,400,"{\"error\":\"密钥格式无效，需以 sk- 开头且长度不少于 11 位\"}",NULL);
            else if (!writable(c) || !tts_key_publish(c->session,key))
                reply(c,500,"{\"error\":\"保存失败，请确认 TF 卡已插入且可写\"}",NULL);
            else {
                tts_key_mask(key,mask);
                tts_web_publish(c->session,verify?TTS_WEB_PENDING:TTS_WEB_SAVED);
                snprintf(c->response,sizeof c->response,
                    "{\"ok\":true,\"masked\":\"%s\",\"verifying\":%s}",mask,verify?"true":"false");
                reply(c,200,c->response,NULL);
            }
            if (raw) for (volatile char *p=raw;*p;p++) *p=0;
            tts_clear_key(key);
            cJSON_Delete(json);
        }
    }
    file_end();
}

static void dispatch(connection_t *c)
{
    if (!read_header(c)) return;
    char expected[64],origin[80],origin_port[80]; snprintf(expected,sizeof(expected),"%s:80",c->config.address);
    snprintf(origin,sizeof(origin),"http://%s",c->config.address); snprintf(origin_port,sizeof(origin_port),"http://%s:80",c->config.address);
    if (strcmp(c->request.host,c->config.address) && strcmp(c->request.host,expected)) { failure(c,403); return; }
    if (*c->request.origin && strcmp(c->request.origin,origin) && strcmp(c->request.origin,origin_port)) { failure(c,403); return; }
    char *query=strchr(c->request.target,'?'); size_t path_size=query?(size_t)(query-c->request.target):strlen(c->request.target);
    bool get=!strcmp(c->request.method,"GET"),post=!strcmp(c->request.method,"POST"),put=!strcmp(c->request.method,"PUT");
    if (!get && !*c->request.origin) { failure(c,403); return; }
#define ROUTE(path) (path_size==sizeof(path)-1 && !memcmp(c->request.target,path,sizeof(path)-1))
    if (ROUTE("/api/tts-key") && !query && (get || post || !strcmp(c->request.method,"DELETE"))) {
        key_request(c,get,post);
        return;
    }
    if (get && ROUTE("/api/tts-verify")) {
        snprintf(c->response,sizeof c->response,"{\"status\":\"%s\"}",tts_web_status());
        reply(c,200,c->response,NULL);
        return;
    }
    if (get)
    {
        const char *path=ROUTE("/")?"/index.html":ROUTE("/tts")?"/tts_setup.html":c->request.target;
        for (unsigned i=0;i<portal_asset_count;++i) if (!strcmp(path,portal_assets[i].path))
        {
            const portal_asset_t *asset=&portal_assets[i];
            if (headers(c,200,asset->type,asset->size,"Content-Encoding: gzip\r\n")) send_all(c,asset->bytes,asset->size);
            return;
        }
    }
    if (get && ROUTE("/info")) { info(c); return; }
    if (get && ROUTE("/files")) { list(c); return; }
    if (post && ROUTE("/files")) { edit_files(c); return; }
    if (get && ROUTE("/files/download")) {
        if (requested_path(c,false)) download(c,false); else failure(c,400);
        return;
    }
    if (put && ROUTE("/upload")) { upload(c,"books"); return; }
    if (put && ROUTE("/font-upload")) { upload(c,"fonts"); return; }
    if (put && ROUTE("/image-upload")) { upload(c,"pictures"); return; }
    if (put && ROUTE("/file-upload")) { upload(c,NULL); return; }
    if ((get || post) && ROUTE("/signature")) { signature(c,post); return; }
    if (get && (ROUTE("/highlights/content") || ROUTE("/highlights/download"))) {
        if (named_path(c,"highlights") && extension(c->path,".txt")) download(c,ROUTE("/highlights/content"));
        else failure(c,400);
        return;
    }
    if (get && (ROUTE("/highlights") || ROUTE("/highlights/download-all"))) {
        exports(c,false,ROUTE("/highlights/download-all")); return;
    }
    if (get && (ROUTE("/logs") || ROUTE("/logs/download"))) {
        exports(c,true,ROUTE("/logs/download")); return;
    }
    failure(c,404);
#undef ROUTE
}
static void handle(connection_t *c)
{
    dispatch(c);
    bool sensitive=!strncmp(c->request.target,"/api/tts-key",12);
    /* An early rejection (especially a 409 before overwrite confirmation)
     * can leave a request body in flight. Send FIN before closing so TCP
     * does not reset the connection and discard the browser's response. */
    if (c->request.length>c->initial && !cancelled(c) && !c->request.expect_continue) {
        shutdown(c->socket,SHUT_WR);
        for (unsigned i=0;i<8 && !cancelled(c);i++)
            if (recv(c->socket,c->io,sizeof c->io,MSG_DONTWAIT)<=0) break;
    }
    if (sensitive) {
        memset(c->io,0,sizeof c->io);
        memset(c->header,0,sizeof c->header);
        memset(c->response,0,sizeof c->response);
    }
}

int portal_http_run(const portal_http_config_t *config)
{
    if (!config || !config->address || !config->service || !config->netmask) return -RT_EINVAL;
    uint32_t inverse=~ntohl(config->netmask);
    if ((inverse & (inverse+1))!=0) return -RT_EINVAL;
    portal_listener_t listening;
    connection_t *c=portal_listener_memory_open(&listening,sizeof(*c)); if (!c) return -RT_ENOMEM;
    memset(c,0,sizeof(*c)); c->config=*config;
    int listener=socket(AF_INET,SOCK_STREAM,0), result=-RT_EIO;
    if (listener<0) goto done;
    struct sockaddr_in address={0}; address.sin_family=AF_INET; address.sin_port=htons(80);
    if (!inet_aton(config->address,&address.sin_addr) || address.sin_addr.s_addr==INADDR_ANY || address.sin_addr.s_addr==INADDR_BROADCAST) goto close_listener;
    int reuse=1; setsockopt(listener,SOL_SOCKET,SO_REUSEADDR,&reuse,sizeof(reuse));
    /* A stale select notification must not block accept during sleep drain. */
    int nonblocking=1;
    if (lwip_ioctl(listener,FIONBIO,&nonblocking)<0) goto close_listener;
    if (bind(listener,(struct sockaddr *)&address,sizeof(address))<0 || listen(listener,4)<0) goto close_listener;
    rt_base_t reset_level=rt_hw_interrupt_disable();
    progress=(portal_upload_t){.revision=progress.revision+1};
    rt_hw_interrupt_enable(reset_level);
    if (config->ready) config->ready();
    while (!cancelled(c) && (!config->accepting || config->accepting()))
    {
        int ready=portal_listener_wait(&listening,listener);
        if (cancelled(c)) break;
        if (ready<0) { result=ready; break; } if (!ready) continue;
        /* Admission and preparation share an interrupt-protected boundary.
         * A winning acquire cancels prepare; committed sleep rejects it. */
        rt_base_t level=rt_hw_interrupt_disable();
        bool accepted=(!config->accepting || config->accepting()) &&
            epd_service_sleep_acquire(config->service);
        rt_hw_interrupt_enable(level);
        if (!accepted) { result=RT_EOK; break; }
        struct sockaddr_in peer; socklen_t length=sizeof(peer);
        c->socket=accept(listener,(struct sockaddr *)&peer,&length);
        if (c->socket<0)
        {
            if (!config->keep_awake) epd_service_sleep_release(config->service);
            continue;
        }
        epd_activity_work_t *memory_work = epd_activity_work_open(64u * 1024u, 8192u);
        epd_activity_guard_t memory_guard;
        bool memory_entered = memory_work && epd_activity_work_enter(memory_work, &memory_guard);
        /* The selected interface supplies both the address and its netmask. */
        if (memory_entered && (peer.sin_addr.s_addr&config->netmask)==(address.sin_addr.s_addr&config->netmask) && !cancelled(c))
        {
            struct timeval io_timeout={0,200000};
            if (setsockopt(c->socket,SOL_SOCKET,SO_RCVTIMEO,&io_timeout,sizeof(io_timeout))==0 &&
                setsockopt(c->socket,SOL_SOCKET,SO_SNDTIMEO,&io_timeout,sizeof(io_timeout))==0)
                handle(c);
        }
        closesocket(c->socket); c->socket=-1;
        if (memory_entered) epd_activity_work_leave(&memory_guard);
        epd_activity_work_close(memory_work);
        /* Also erase partial requests before reusing buffers. */
        memset(c->response,0,sizeof(c->response));
        memset(c->io,0,sizeof(c->io));
        memset(c->header,0,sizeof(c->header));
        memset(&c->request,0,sizeof(c->request));
        if (!config->keep_awake) epd_service_sleep_release(config->service);
    }
    if (cancelled(c) || (config->accepting && !config->accepting())) result=RT_EOK;
close_listener:
    closesocket(listener);
done:
    memset(c,0,sizeof(*c)); portal_listener_memory_close(&listening,c); return result;
}
