// SPDX-License-Identifier: GPL-3.0-only
#include "screenshot.h"
#include "storage_file.h"
#include "system_reset_guard.h"
#include "mogo_memory.h"
#include "miniz.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    uint32_t session;
    int fd;
    char dir[96],path[160],temp[176];
    uint8_t row[1+MOGO_HEIGHT/2],chunk[4096];
} capture_t;

static bool writable(const capture_t *job) {
    return system_reset_write_allowed() && storage_card_io_available() &&
        storage_session_valid(STORAGE_SD,job->session);
}
static bool unused(const char *path) {
    struct stat st;
    return !storage_file_writers(path) && stat(path,&st)<0 && (errno==ENOENT || errno==-ENOENT);
}
static bool sequence(capture_t *job,unsigned *best) {
    DIR *d=opendir(job->dir);
    if (!d) return false;
    struct dirent *e;
    bool ok=true;
    while ((e=readdir(d))) {
        if (!writable(job)) { ok=false; break; }
        if (strncasecmp(e->d_name,"screenshot_",11)) continue;
        const char *s=e->d_name+11;
        unsigned n=0,i=0;
        while (i<7 && s[i]>='0' && s[i]<='9') { n=n*10+s[i]-'0'; i++; }
        if (i>=4 && !strcasecmp(s+i,".png") && n>*best) *best=n;
    }
    return closedir(d)==0 && ok;
}
static bool reserve(capture_t *job,const struct tm *t) {
    if (!writable(job) || !storage_mkdirs(job->dir)) return false;
    char stamp[48]={0};
    unsigned best=0;
    if (t && t->tm_year>=124 && t->tm_year<=8099)
        snprintf(stamp,sizeof stamp,"%04d%02d%02d_%02d%02d%02d",t->tm_year+1900,
                 t->tm_mon+1,t->tm_mday,t->tm_hour,t->tm_min,t->tm_sec);
    else if (!sequence(job,&best)) return false;
    for (unsigned i=0;i<100 && writable(job);i++) {
        char suffix[8]={0};
        if (*stamp && i) snprintf(suffix,sizeof suffix,"_%u",i);
        if (*stamp) snprintf(job->path,sizeof job->path,"%s/screenshot_%s%s.png",job->dir,stamp,suffix);
        else {
            if (++best>9999999) return false;
            snprintf(job->path,sizeof job->path,"%s/screenshot_%04u.png",job->dir,best);
        }
        snprintf(job->temp,sizeof job->temp,"%s.tmp",job->path);
        if (!unused(job->path) || !unused(job->temp)) continue;
        job->fd=storage_file_owned_open(job->temp,O_WRONLY|O_CREAT|O_EXCL,true);
        return job->fd>=0;
    }
    return false;
}
static void be32(uint8_t *p,uint32_t value) {
    p[0]=value>>24; p[1]=value>>16; p[2]=value>>8; p[3]=value;
}
static bool emit(capture_t *job,const void *data,size_t size) {
    storage_lock();
    bool ok=writable(job) && write(job->fd,data,size)==(ssize_t)size;
    storage_unlock();
    return ok;
}
/* IDAT payload is compressed directly into chunk+8. One <=4 KiB write per lock. */
static bool chunk(capture_t *job,const char *tag,unsigned n) {
    uint8_t *p=job->chunk;
    be32(p,n);
    memcpy(p+4,tag,4);
    be32(p+8+n,mz_crc32(0,p+4,n+4));
    return emit(job,p,n+12);
}
static void *allocate(void *ctx,size_t items,size_t size) {
    (void)ctx;
    return mogo_calloc(items,size);
}
static void release(void *ctx,void *p) { (void)ctx; mogo_free(p); }
static bool encode(capture_t *job,const mogo_canvas_t *c) {
    const unsigned width=c->rotation&1?MOGO_HEIGHT:MOGO_WIDTH;
    const unsigned height=c->rotation&1?MOGO_WIDTH:MOGO_HEIGHT;
    uint8_t *buf=job->chunk+8;
    unsigned capacity=sizeof job->chunk-12;
    be32(buf,width); be32(buf+4,height);
    buf[8]=4; memset(buf+9,0,4);
    if (!emit(job,"\x89PNG\r\n\x1a\n",8) || !chunk(job,"IHDR",13)) return false;
    mz_stream z={.zalloc=allocate,.zfree=release,.next_out=buf,.avail_out=capacity};
    if (mz_deflateInit(&z,MZ_BEST_SPEED)!=MZ_OK) return false;
    bool ok=true;
    for (unsigned y=0;y<height && ok;y++) {
        job->row[0]=0;
        for (unsigned x=0;x<width;x+=2)
            job->row[1+x/2]=(mogo_gray(c,x,y)<<4)|mogo_gray(c,x+1,y);
        z.next_in=job->row;
        z.avail_in=1+width/2;
        bool last=y+1==height;
        do {
            int r=mz_deflate(&z,last?MZ_FINISH:MZ_NO_FLUSH);
            if (r!=MZ_OK && r!=MZ_STREAM_END) { ok=false; break; }
            if (!z.avail_out || r==MZ_STREAM_END) {
                if (z.avail_out!=capacity) ok=chunk(job,"IDAT",capacity-z.avail_out);
                z.next_out=buf; z.avail_out=capacity;
            }
            if (!ok || r==MZ_STREAM_END) break;
        } while (z.avail_in || last);
    }
    mz_deflateEnd(&z);
    return ok && chunk(job,"IEND",0);
}
bool screenshot_save(const mogo_canvas_t *c,const char *card,const struct tm *local) {
    if (!c || !c->bits || c->rotation>3 || !card || !*card || strlen(card)>64) return false;
    capture_t *job=mogo_alloc(sizeof *job);
    if (!job) return false;
    snprintf(job->dir,sizeof job->dir,"%s/pictures/screenshot",card);
    storage_lock();
    job->session=storage_card_session();
    bool ok=reserve(job,local);
    storage_unlock();
    if (ok) {
        ok=encode(job,c);
        storage_lock();
        ok=ok && writable(job) && fsync(job->fd)==0;
        bool closed=storage_file_owned_close(job->fd);
        ok=ok && closed && writable(job) && unused(job->path) && rename(job->temp,job->path)==0;
        if (!ok && closed && writable(job)) unlink(job->temp);
        storage_unlock();
    }
    mogo_free(job);
    return ok;
}
