// SPDX-License-Identifier: GPL-3.0-only
#include "cloud_fixture.h"
#define INBOX_ROOT "inbox-card"
#include "../../src/port/inbox_receive.c"

#define ID "0123456789abcdef0123456789abcdef"
#define TARGET INBOX_ROOT "/books/春日.txt"
#define TEMP PART_DIR "/" ID ".part"
enum fault { CLEAN, SHORT, CORRUPT, DROP, CANCEL, FULL, TLS, OTHER, LATE,
             ALREADY, FAIL_CLOSE, BAD_ID, LOST, BAD_ACK, BAD_NAME, BAD_SIZE, NUL_NAME, STALE };
static enum fault fault;
static bool loopback;
static unsigned attempts,acks,opened,pins,revision=11;
static unsigned fetch(const char *method,const char *path,const void *body,size_t n) {
    assert(loopback && !locked && !opened);
    printf("%s %s %zu\n",method,path,n);
    if (n) assert(fwrite(body,1,n,stdout)==n);
    fflush(stdout);
    unsigned bytes;
    assert(scanf("%u",&bytes)==1 && getchar()=='\n');
    return bytes;
}
static unsigned char data[140127];
static char digest[65];
static void seed(void) {
    FILE *f=fopen(TARGET,"wb");
    assert(f && fputs("existing",f)>=0 && !fclose(f));
}
bool storage_info(storage_volume_t v,storage_info_t *i) {
    assert(v==STORAGE_SD);
    *i=(storage_info_t){.mounted=true,.total=fault==FULL?3:10000000};
    return true;
}
bool storage_mkdirs(const char *p) { assert(locked); return !mkdir(p,0700) || errno==EEXIST; }
bool storage_path_pin(const char *p) { assert(locked && p && !pins);pins++;return true; }
void storage_path_unpin(const char *p) { assert(locked && p && pins);pins--; }
uint32_t storage_file_writers(const char *p) { assert(locked && p); return 0; }
uint32_t storage_path_revision(const char *p) { assert(locked && p);return revision; }
int storage_file_owned_open(const char *p,int flags,bool temp) {
    assert(locked && temp==(flags!=O_RDONLY));
    int fd=open(p,flags,0600);
    if (fd>=0) opened++;
    return fd;
}
bool storage_file_owned_close(int fd) {
    assert(locked && opened && !close(fd));
    opened--;
    if (fault==STALE && pins) revision++;
    return fault!=FAIL_CLOSE || !pins;
}
const char *epd_device_id_get(void) { return "fixture"; }
bool epd_cloud_get_endpoint(char *h,size_t n,uint16_t *p,char *prefix,size_t m) {
    assert(!locked && n>8 && m>5);
    strcpy(h,"test"); strcpy(prefix,loopback?"":"/lab"); *p=19443;return true;
}
bool epd_cloud_download_auth(const char *p,char t[24],char s[65]) {
    assert(!locked && !opened && (loopback || !strcmp(p,"/lab" INBOX_API "data/" ID)));
    strcpy(t,"1");strcpy(s,"fixture");return true;
}
bool epd_http_stream_perform(const epd_http_stream_request_t *r,epd_http_stream_response_t *resp) {
    assert(!locked && !opened && guard.held && r->port==19443 && !strcmp(r->host,"test"));
    if (loopback) {
        unsigned bytes=fetch(r->method,r->path,NULL,0);
        assert(bytes==r->body_limit);
        resp->status=200;
        unsigned char buf[5171];
        while (bytes) {
            size_t n=bytes<sizeof buf?bytes:sizeof buf;
            bool valid=false;
            assert(fread(buf,1,n,stdin)==n);
            assert(r->on_body(r->user,buf,n,&valid)==EPD_HTTP_STREAM_CONTINUE && valid);
            bytes-=n;
        }
        resp->http_complete=true;
        return true;
    }
    assert(r->body_limit==sizeof data && r->header_count==3 && !strcmp(r->method,"GET"));
    attempts++;
    resp->status=fault==OTHER?403:200;
    resp->verify_flags=fault==TLS;
    size_t total=sizeof data-(fault==SHORT);
    for (size_t pos=0;pos<total;) {
        size_t n=pos?16001:7;
        if (n>total-pos) n=total-pos;
        bool valid=false;
        if (pos>4096 && fault==DROP) card_id++;
        if (pos>4096 && fault==CANCEL) inbox_cancel();
        if (r->cancelled(r->user)) return false;
        if (fault==CORRUPT) data[pos]^=1;
        epd_http_stream_action_t a=r->on_body(r->user,data+pos,n,&valid);
        if (fault==CORRUPT) data[pos]^=1;
        assert(!locked && !opened);
        if (a!=EPD_HTTP_STREAM_CONTINUE) return false;
        assert(valid);
        pos+=n;
    }
    if (fault==LATE) seed();
    resp->http_complete=true;
    return true;
}
bool epd_cloud_signed_request(const char *method,const char *path,const void *body,size_t n,
        const char *type,const char *encoding,int *status,char **out,size_t *len) {
    assert(!opened && !locked && !pins && guard.held && !encoding && inbox_busy());
    if (loopback) {
        *len=fetch(method,path,body,n);
        assert(*len<32768);
        *out=calloc(1,*len+1);
        assert(*out && fread(*out,1,*len,stdin)==*len);
        *status=200;
        return true;
    }
    char json[700];
    *status=200;
    if (!strcmp(path,INBOX_API "list")) {
        assert(!strcmp(method,"GET") && !body && !n && !type);
        snprintf(json,sizeof json,"{\"items\":[{\"id\":\"%s\",\"name\":\"%s\",\"size\":%zu%s,\"sha256\":\"%s\"}]}",
            fault==BAD_ID?"bad":ID,fault==BAD_NAME?"../x.txt":fault==NUL_NAME?"a.txt\\u0000x":"春日.txt",
            sizeof data,fault==BAD_SIZE?".25":"",digest);
    } else {
        assert(!strcmp(method,"POST") && !strcmp(path,INBOX_API "ack/" ID));
        assert(n==strlen(body) && strstr(body,digest) && !strcmp(type,"application/json"));
        FILE *f=fopen(TARGET,"rb");
        assert(f && access(TEMP,F_OK));
        for (size_t i=0;i<sizeof data;i++) assert(getc(f)==data[i]);
        assert(getc(f)==EOF && !fclose(f));
        acks++;
        if (fault==LOST) return false;
        snprintf(json,sizeof json,"{\"received\":\"%s\"}",fault==BAD_ACK?"other":ID);
    }
    *len=strlen(json);
    *out=strdup(json);
    return true;
}
static void run(bool fetch,inbox_phase_t expected) {
    inbox_start(fetch?NULL:&list->items[0],card_id);
    assert(pending && inbox_busy() && !inbox_results() && guard.held);
    assert(inbox_poll().phase==(fetch?IB_CHECKING:IB_RECEIVING));
    pending(NULL);pending=NULL;
    assert(!inbox_busy() && !guard.held && !locked && !opened && !pins);
    assert(inbox_poll().phase==expected);
}
int main(int argc,char **argv) {
    if (argc==2 && !strcmp(argv[1],"--loopback")) {
        loopback=true;
        run(true,IB_LIST);
        assert(list->count==1);
        run(false,IB_DONE);
        inbox_release();
        return 0;
    }
    const char *bad[]={"../a.txt","nUl .txt","COM1.png","LpT2.x.ttf","a.exe",".b.txt"," a.txt","a:b.ttf",
                      "x\\a.epub","a\nb.txt","x\177.txt","a\300.txt","a\u202eb.txt"};
    for (unsigned i=0;i<sizeof bad/sizeof *bad;i++) assert(!inbox_folder(bad[i],2));
    assert(!strcmp(inbox_folder("书.EPUB",100u<<20),"books") && !inbox_folder("a.txt",(100u<<20)+1));
    assert(!strcmp(inbox_folder("图.PNG",20u<<20),"pictures") && !inbox_folder("a.png",(20u<<20)+1));
    assert(!strcmp(inbox_folder("字体.ttf",32u<<20),"fonts") && !inbox_folder("a.ttf",0));
    assert(!mkdir(INBOX_ROOT,0700) && !mkdir(INBOX_ROOT "/.mogo-x7p",0700));
    unsigned char sum[32];
    for (size_t i=0;i<sizeof data;i++) data[i]=(unsigned char)(i*7);
    assert(!mbedtls_sha256_ret(data,sizeof data,sum,0));
    for (int i=0;i<32;i++) snprintf(digest+2*i,3,"%02x",sum[i]);
    wifi=false; inbox_start(NULL,card_id);assert(inbox_poll().phase==IB_OFFLINE);
    wifi=true;hotspot=true;inbox_start(NULL,card_id);assert(inbox_poll().phase==IB_BUSY);
    hotspot=false;upgrade=true;inbox_start(NULL,card_id);assert(inbox_poll().phase==IB_BUSY);
    upgrade=false;
    fault=BAD_NAME;run(true,IB_BAD_LIST);
    fault=NUL_NAME;run(true,IB_BAD_LIST);
    fault=BAD_SIZE;run(true,IB_BAD_LIST);
    fault=BAD_ID;run(true,IB_BAD_LIST);
    fault=CLEAN;run(true,IB_LIST);
    assert(list->count==1 && !strcmp(list->items[0].name,"春日.txt"));
    const struct { enum fault f; inbox_phase_t expected; } errors[]={
        {SHORT,IB_FAILED},{CORRUPT,IB_DIGEST},{CANCEL,IB_CANCELLED},{FULL,IB_SPACE},
        {TLS,IB_FAILED},{OTHER,IB_FAILED},{FAIL_CLOSE,IB_CARD},{STALE,IB_CARD},{DROP,IB_CARD}};
    for (unsigned i=0;i<sizeof errors/sizeof *errors;i++) {
        fault=errors[i].f;run(false,errors[i].expected);
        assert(access(TARGET,F_OK) && (fault==DROP || access(TEMP,F_OK)) && !acks);
    }
    fault=LATE;run(false,IB_CONFLICT);
    unsigned first=attempts;
    fault=ALREADY;run(false,IB_CONFLICT);
    struct stat st;
    assert(!stat(TARGET,&st) && st.st_size==8 && !acks && attempts==first);
    assert(!unlink(TARGET));
    fault=LOST;run(false,IB_UNCONFIRMED);
    assert(attempts==first+1 && acks==1);
    fault=BAD_ACK;run(false,IB_UNCONFIRMED);
    fault=CLEAN;run(false,IB_DONE);
    assert(acks==3 && attempts==first+1);
    FILE *f=fopen(TARGET,"r+b");
    assert(f && putc(42,f)==42 && !fclose(f));
    run(false,IB_CONFLICT);
    assert(acks==3 && attempts==first+1);
    inbox_release();
    assert(!inbox_results());
    puts("X7P inbox: signed requests, bounded TF writes, readback, session, collision and ack retry passed");
}
