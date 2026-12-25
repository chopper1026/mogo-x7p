/* SPDX-License-Identifier: Apache-2.0
 * Native POSIX companion to tools/lfs_image.py. Uses the pinned SDK LittleFS
 * sources, NOR geometry and initial wear settings from mklfsimg. */
#include "lfs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static unsigned char *flash;
static int read_block(const struct lfs_config *c,lfs_block_t block,lfs_off_t off,void *p,lfs_size_t n) {
    if (block>=c->block_count || off>c->block_size || n>c->block_size-off) return LFS_ERR_IO;
    memcpy(p,flash+block*c->block_size+off,n);
    return 0;
}
static int program(const struct lfs_config *c,lfs_block_t block,lfs_off_t off,const void *p,lfs_size_t n) {
    if (block>=c->block_count || off>c->block_size || n>c->block_size-off) return LFS_ERR_IO;
    unsigned char *dst=flash+block*c->block_size+off;
    for (size_t i=0;i<n;i++) dst[i]&=((const unsigned char *)p)[i];
    return 0;
}
static int erase(const struct lfs_config *c,lfs_block_t block) {
    if (block>=c->block_count) return LFS_ERR_IO;
    memset(flash+block*c->block_size,0xff,c->block_size);
    return 0;
}
static int sync_blocks(const struct lfs_config *c) { (void)c; return 0; }
static int transfer(lfs_t *fs,const char *path,int verify) {
    struct stat st;
    if (lstat(path,&st)) return 1;
    if (S_ISDIR(st.st_mode)) {
        if (!verify) return lfs_mkdir(fs,path);
        struct lfs_info info;
        return lfs_stat(fs,path,&info) || info.type!=LFS_TYPE_DIR;
    }
    if (!S_ISREG(st.st_mode)) return 1;
    FILE *in=fopen(path,"rb");
    if (!in) return 1;
    lfs_file_t f;
    if (lfs_file_open(fs,&f,path,verify?LFS_O_RDONLY:LFS_O_CREAT|LFS_O_EXCL|LFS_O_WRONLY)) {
        fclose(in);
        return 1;
    }
    unsigned char data[4096],copy[4096];
    size_t n;
    int error=0;
    while ((n=fread(data,1,sizeof data,in))) {
        if (verify) error=lfs_file_read(fs,&f,copy,n)!=(lfs_ssize_t)n || memcmp(copy,data,n);
        else error=lfs_file_write(fs,&f,data,n)!=(lfs_ssize_t)n;
        if (error) break;
    }
    error|=ferror(in) || (verify && lfs_file_size(fs,&f)!=st.st_size);
    fclose(in);
    return lfs_file_close(fs,&f) || error;
}
int main(int argc,char **argv) {
    if (argc!=3) return 1;
    unsigned long size=strtoul(argv[2],NULL,10);
    if (!size || size>UINT32_MAX || size%4096) return 1;
    struct lfs_config cfg={.read=read_block,.prog=program,.erase=erase,.sync=sync_blocks,.lock=sync_blocks,.unlock=sync_blocks,
        .block_size=4096,.block_count=size/4096,.read_size=32,.prog_size=256,
        .cache_size=256,.lookahead_size=128,.block_cycles=-1};
    flash=malloc(size);
    if (!flash) return 1;
    memset(flash,0xff,size);
    lfs_t fs;
    if (lfs_format(&fs,&cfg)) return 1;
    for (int pass=0;pass<2;pass++) {
        if (lfs_mount(&fs,&cfg)) return 1;
        rewind(stdin);
        char *path=NULL;
        size_t cap=0;
        while (getdelim(&path,&cap,0,stdin)>0)
            if (transfer(&fs,path,pass)) { fprintf(stderr,"LittleFS failure: %s\n",path); return 1; }
        free(path);
        if (ferror(stdin) || lfs_unmount(&fs)) return 1;
    }
    FILE *out=fopen(argv[1],"wb");
    if (!out) return 1;
    int err=fwrite(flash,1,size,out)!=size;
    free(flash);
    return fclose(out) || err;
}
