// SPDX-License-Identifier: GPL-3.0-only
#include "reading_exchange.h"
#include "storage_file.h"
#include "mogo_memory.h"
#include "mbedtls/sha256.h"
#include <stdlib.h>
#include <stdio.h>
#include <dirent.h>
#include <errno.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

enum { ID_BYTES=37, CHUNK_BYTES=8192 };
typedef struct {
    char *path;
    unsigned char id[ID_BYTES]; /* format, big-endian size, SHA-256 */
    mogo_position_t position;
    bool has;
} book_t;
typedef struct { book_t *items; unsigned n,capacity; } library_t;
typedef struct folder { struct folder *next; char path[]; } folder_t;

static void put(unsigned char *p,uint32_t value) {
    for (int i=3;i>=0;i--,value>>=8) p[i]=(unsigned char)value;
}
static uint32_t get(const unsigned char *p) {
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}
static bool ready(const rx_link_t *l) {
    return !l->cancelled(l->ctx) && storage_card_io_available() &&
           storage_session_valid(STORAGE_SD,l->session);
}
static void notify(const rx_link_t *l,rx_progress_t *p,rx_stage_t stage) {
    p->stage=stage;
    if (l->progress) l->progress(l->ctx,p);
}
static bool queue(folder_t **head,const char *path) {
    folder_t *f=mogo_alloc(sizeof *f+strlen(path)+1);
    if (!f) return false;
    strcpy(f->path,path);
    f->next=*head;
    *head=f;
    return true;
}
static bool add(library_t *lib,const char *path,uint32_t size) {
    const char *ext=strrchr(path,'.');
    if (!ext) return true;
    int type=!strcasecmp(ext,".txt")?1:!strcasecmp(ext,".epub")?2:
        (!strcasecmp(ext,".mobi") || !strcasecmp(ext,".azw3"))?3:0;
    if (!type) return true;
    if (lib->n==RX_LIMIT) return false;
    if (lib->n==lib->capacity) {
        unsigned cap=lib->capacity?lib->capacity*2:16;
        book_t *more=mogo_realloc(lib->items,cap*sizeof *more);
        if (!more) return false;
        lib->items=more;
        lib->capacity=cap;
    }
    book_t *b=&lib->items[lib->n++];
    *b=(book_t){.path=mogo_alloc(strlen(path)+1)};
    if (!b->path) return false;
    strcpy(b->path,path);
    b->id[0]=(unsigned char)type;
    put(b->id+1,size);
    return true;
}
static bool scan(const rx_link_t *l,rx_progress_t *p,library_t *lib) {
    folder_t *pending=NULL;
    unsigned directories=0;
    bool ok=queue(&pending,l->root);
    while (pending) {
        folder_t *here=pending;
        pending=here->next;
        storage_lock();
        DIR *dir=ok && ready(l)?opendir(here->path):NULL;
        int error=errno;
        ok=ok && ready(l) && (dir || (!strcmp(here->path,l->root) && (error==ENOENT || error==-ENOENT)));
        storage_unlock();
        while (ok && dir) {
            storage_lock();
            ok=ready(l);
            errno=0;
            struct dirent *e=ok?readdir(dir):NULL;
            if (!e) { ok=ok && !errno; storage_unlock(); break; }
            const char *name=e->d_name;
            if (*name!='.' && !strpbrk(name,"/\\")) {
                char path[STORAGE_PATH_MAX];
                int n=snprintf(path,sizeof path,"%s/%s",here->path,name);
                struct stat st;
                ok=n>0 && n<(int)sizeof path && !stat(path,&st);
                if (ok && S_ISDIR(st.st_mode)) ok=++directories<=RX_LIMIT && queue(&pending,path);
                else if (ok && S_ISREG(st.st_mode) && st.st_size>0 && (uint64_t)st.st_size<=INT32_MAX)
                    ok=add(lib,path,(uint32_t)st.st_size);
            }
            storage_unlock();
            if (p->scanned!=lib->n) {
                p->scanned=lib->n;
                notify(l,p,RX_SCAN);
            }
        }
        storage_lock();
        if (dir && closedir(dir)) ok=false;
        storage_unlock();
        mogo_free(here);
    }
    return ok && ready(l);
}
static bool stable(const rx_link_t *l,const book_t *book,uint32_t revision) {
    return ready(l) && revision && revision==storage_path_revision(book->path) &&
           !storage_file_writers(book->path);
}
static bool later(mogo_position_t a,mogo_position_t b) {
    return a.chapter>b.chapter || (a.chapter==b.chapter && a.offset>b.offset);
}
static bool equal(mogo_position_t a,mogo_position_t b) {
    return a.chapter==b.chapter && a.offset==b.offset;
}
static bool valid_position(const char *path,mogo_position_t target) {
    mogo_page_source_t s={0};
    mogo_position_t pos=target;
    bool ok=mogo_read_source(&s,path,&pos)==MOGO_OK && equal(pos,target);
    if (ok && s.index) {
        FILE *f=fopen(path,"rb");
        ok=f && mogo_txt_boundary(s.index,f,&pos.offset,s.start,false) && equal(pos,target);
        if (f && fclose(f)) ok=false;
    } else if (ok) {
        ok=pos.offset<s.len && ((unsigned char)s.bytes[pos.offset]&192)!=128;
    }
    mogo_source_close(&s);
    return ok;
}

/* Re-hash before advancing a checkpoint. A change token alone may have been evicted
 * while matching the remote catalogue. Bookmarks and reading statistics stay local. */
static bool inspect(const rx_link_t *l,book_t *book,unsigned char *buf,const mogo_position_t *advance) {
    storage_lock();
    bool pinned=ready(l) && storage_path_pin(book->path);
    uint32_t rev=pinned?storage_path_revision(book->path):0;
    FILE *fp=stable(l,book,rev)?fopen(book->path,"rb"):NULL;
    storage_unlock();

    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    unsigned char hash[32];
    bool ok=fp && !mbedtls_sha256_starts_ret(&ctx,0);
    for (uint32_t left=get(book->id+1);ok && left;) {
        size_t n=left>CHUNK_BYTES?CHUNK_BYTES:left;
        storage_lock();
        ok=stable(l,book,rev) && fread(buf,1,n,fp)==n;
        storage_unlock();
        if (l->checkpoint) l->checkpoint(l->ctx);
        if (ok) ok=!mbedtls_sha256_update_ret(&ctx,buf,n);
        left-=(uint32_t)n;
    }
    ok=ok && !mbedtls_sha256_finish_ret(&ctx,hash);
    mbedtls_sha256_free(&ctx);
    storage_lock();
    if (fp) {
        ok=ok && stable(l,book,rev) && fgetc(fp)==EOF && !ferror(fp);
        if (fclose(fp)) ok=false;
    }
    if (ok && advance) ok=!memcmp(hash,book->id+5,32);
    reading_state_t *s=ok?reading_state_open(book->path,l->internal,l->card,l->session):NULL;
    ok=s && !s->progress_error && s->progress.owner.bytes==get(book->id+1) && stable(l,book,rev);
    if (ok) {
        mogo_position_t pos=s->progress.pos;
        bool has=s->has_progress || pos.chapter || pos.offset;
        if (!advance) {
            memcpy(book->id+5,hash,32);
            book->position=pos;
            book->has=has;
        } else {
            ok=has==book->has && equal(pos,book->position) && (!has || later(*advance,pos)) &&
               valid_position(book->path,*advance) && reading_verify_source(s) && stable(l,book,rev);
            if (ok) {
                s->progress.pos=*advance;
                s->dirty=true;
                s->marks_pending=false; /* leave the legacy import flag for the reader */
                ok=reading_flush(s,0);
            }
        }
    }
    reading_state_release(s);
    if (pinned) storage_path_unpin(book->path);
    storage_unlock();
    return ok;
}

/* X7P-only, ordered exchange over the paired stream. Each direction is length
 * bounded. The host sends first, except for the final acknowledgement. */
static bool transfer(const rx_link_t *l,void *src,size_t len,bool send) {
    unsigned char *p=src;
    while (len) {
        size_t n=len>4096?4096:len;
        if (!ready(l) || !l->io(l->ctx,p,n,send)) return false;
        len-=n;
        p+=n;
    }
    return ready(l);
}
static bool swap(const rx_link_t *l,void *local,void *remote,size_t bytes) {
    return l->host?(transfer(l,local,bytes,true) && transfer(l,remote,bytes,false)):
                   (transfer(l,remote,bytes,false) && transfer(l,local,bytes,true));
}
static bool catalog(const rx_link_t *l,const library_t *lib,unsigned width,
                    unsigned char **other,unsigned *count) {
    unsigned char size[4],reply[4];
    *other=NULL;
    put(size,lib->n);
    if (!swap(l,size,reply,4) || get(reply)>RX_LIMIT) return false;
    *count=get(reply);
    unsigned char *send=mogo_alloc((lib->n+1)*width);
    unsigned char *recv=mogo_alloc((*count+1)*width);
    if (!send || !recv) { mogo_free(send); mogo_free(recv); return false; }
    for (unsigned i=0;i<lib->n;i++) memcpy(send+i*width,lib->items[i].id,width);
    bool ok=true;
    for (int i=0;ok && i<2;i++) {
        bool out=i==0?l->host:!l->host;
        ok=transfer(l,out?send:recv,(out?lib->n:*count)*width,out);
    }
    mogo_free(send);
    *other=recv;
    return ok;
}
static int size_order(const void *a,const void *b) { return memcmp(a,b,5); }
static int id_order(const void *a,const void *b) { return memcmp(a,b,ID_BYTES); }
static int book_order(const void *a,const void *b) {
    return id_order(((const book_t *)a)->id,((const book_t *)b)->id);
}
static void filter(library_t *lib,const unsigned char *other,unsigned n,unsigned width) {
    unsigned kept=0;
    for (unsigned i=0;i<lib->n;i++) {
        book_t *b=&lib->items[i];
        if (bsearch(b->id,other,n,width,width==5?size_order:id_order)) lib->items[kept++]=*b;
        else mogo_free(b->path);
    }
    lib->n=kept;
}
static bool merge(const rx_link_t *l,book_t *books,unsigned n,rx_progress_t *p,unsigned char *buf) {
    unsigned char a[ID_BYTES+9]={0},b[sizeof a];
    memcpy(a,books->id,ID_BYTES);
    mogo_position_t best={0};
    bool has=false;
    for (unsigned i=0;i<n;i++) {
        if (books[i].has && (!has || later(books[i].position,best))) {
            best=books[i].position;
            has=true;
        }
    }
    a[ID_BYTES]=has;
    put(a+ID_BYTES+1,best.chapter);
    put(a+ID_BYTES+5,best.offset);
    if (!swap(l,a,b,sizeof a) || id_order(a,b) || b[ID_BYTES]>1) return false;
    mogo_position_t peer={get(b+ID_BYTES+1),get(b+ID_BYTES+5)};
    if (!b[ID_BYTES] && (peer.chapter || peer.offset)) return false;
    if (b[ID_BYTES] && (!has || later(peer,best))) { best=peer; has=true; }
    for (unsigned i=0;has && i<n;i++) {
        if (books[i].has && !later(best,books[i].position)) continue;
        if (!inspect(l,&books[i],buf,&best)) return false;
        p->updated++;
        notify(l,p,RX_MERGE);
    }
    unsigned char ack=1,received=0;
    return swap(l,&ack,&received,1) && received==1;
}
bool reading_exchange(const rx_link_t *l,rx_progress_t *p) {
    if (!l || !p || !l->io || !l->cancelled || !l->root || !l->card || !l->internal ||
        !reading_valid_path(l->root,l->card)) return false;
    *p=(rx_progress_t){0};
    unsigned char hello[]={'X','7','P','R','E','A','D',1},remote[sizeof hello];
    if (!swap(l,hello,remote,sizeof hello) || memcmp(hello,remote,sizeof hello)) return false;

    library_t lib={0};
    unsigned char *other=NULL,*buf=NULL;
    unsigned n=0;
    bool ok=false;
    notify(l,p,RX_SCAN);
    if (!scan(l,p,&lib) || !catalog(l,&lib,5,&other,&n)) goto done;
    qsort(other,n,5,size_order);
    filter(&lib,other,n,5);
    mogo_free(other);
    other=NULL;
    p->candidates=lib.n;
    notify(l,p,RX_HASH);
    buf=mogo_alloc(CHUNK_BYTES);
    if (!buf) goto done;
    for (unsigned i=0;i<lib.n;i++) {
        if (!inspect(l,&lib.items[i],buf,NULL)) goto done;
        p->hashed++;
        notify(l,p,RX_HASH);
    }
    notify(l,p,RX_MATCH);
    if (lib.n) qsort(lib.items,lib.n,sizeof *lib.items,book_order);
    if (!catalog(l,&lib,ID_BYTES,&other,&n)) goto done;
    qsort(other,n,ID_BYTES,id_order);
    filter(&lib,other,n,ID_BYTES);
    for (unsigned i=0;i<lib.n;i++)
        if (!i || book_order(&lib.items[i-1],&lib.items[i])) p->matched++;
    unsigned char summary[4],answer[4];
    put(summary,p->matched);
    if (!swap(l,summary,answer,4) || memcmp(summary,answer,4)) goto done;
    notify(l,p,RX_MERGE);
    for (unsigned i=0;i<lib.n;) {
        unsigned end=i+1;
        while (end<lib.n && !book_order(&lib.items[i],&lib.items[end])) end++;
        if (!merge(l,lib.items+i,end-i,p,buf)) goto done;
        i=end;
        p->completed++;
        notify(l,p,RX_MERGE);
    }
    notify(l,p,RX_FINISH);
    unsigned char final=l->host?'H':'J',reply=0;
    ok=l->host?(transfer(l,&reply,1,false) && reply=='J' && transfer(l,&final,1,true)):
               (transfer(l,&final,1,true) && transfer(l,&reply,1,false) && reply=='H');
done:
    for (unsigned i=0;i<lib.n;i++) mogo_free(lib.items[i].path);
    mogo_free(lib.items);
    mogo_free(other);
    mogo_free(buf);
    return ok;
}
