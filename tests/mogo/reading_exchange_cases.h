// SPDX-License-Identifier: GPL-3.0-only
#include "services/reading_exchange.h"
#include <sys/socket.h>
#include <sys/wait.h>
#include <signal.h>

enum rx_fault { RX_NORMAL, RX_AGAIN, RX_SHORT, RX_MAX, RX_BAD_ID, RX_MID_UTF8, RX_STALE,
                RX_SWAP, RX_WRITE, RX_CANCEL, RX_DIFFERENT };
typedef struct { int fd; bool host; enum rx_fault fault; unsigned sent; bool cancel; } rx_test_t;
static unsigned rx_pins;
bool storage_path_pin(const char *path) { assert(path && !rx_pins); rx_pins++; return true; }
void storage_path_unpin(const char *path) { assert(path && rx_pins); rx_pins--; }
static const char rx_file[]=BOOK_ROOT "/山河.txt",rx_copy[]=BOOK_ROOT "/sub/备份.txt";
static const char rx_other[]=BOOK_ROOT "/other.txt";
static const char rx_content[]="山河相遇，明月千里。";
static bool rx_io(void *ctx,void *data,size_t n,bool sending) {
    rx_test_t *t=ctx;
    unsigned char *p=data;
    assert(!rx_pins && n<=4096);
    if (sending && !t->host) {
        unsigned pkt=++t->sent;
        if (pkt==1 && t->fault==RX_SHORT) return false;
        if (pkt==2 && t->fault==RX_MAX) memset(p,255,n);
        if (n==46 && t->fault==RX_BAD_ID) p[8]^=1;
        if (n==46 && t->fault==RX_MID_UTF8) p[45]=13;
    }
    while (n) {
        size_t chunk=n>7?7:n;
        ssize_t r=sending?write(t->fd,p,chunk):read(t->fd,p,chunk);
        if (r<=0) return false;
        p+=r;
        n-=(size_t)r;
    }
    return true;
}
static bool rx_cancelled(void *ctx) { return ((rx_test_t *)ctx)->cancel; }
static void rx_report(void *ctx,const rx_progress_t *p) {
    rx_test_t *t=ctx;
    if (!t->host || p->completed || p->updated) return;
    if (t->fault==RX_CANCEL && p->stage==RX_HASH) t->cancel=true;
    if (p->stage!=RX_MERGE) return;
    if (t->fault==RX_WRITE) fail_save=true;
    if (t->fault==RX_SWAP) session++;
    if (t->fault==RX_STALE) {
        assert(replace(rx_file,"大河相遇，明月千里。",sizeof rx_content-1));
        assert(replace(rx_copy,"大河相遇，明月千里。",sizeof rx_content-1));
    }
}
static void rx_seed(const char *path,unsigned offset) {
    assert(replace(path,rx_content,sizeof rx_content-1));
    reading_state_t *s=reading_state_open(path,PRIVATE_ROOT,STORAGE_SD_ROOT,session);
    assert(s && !s->progress_error);
    s->progress.pos.offset=offset;
    s->progress.turns=offset;
    s->progress.read_ms=8001;
    s->progress.depth=1;
    s->progress.history[0].offset=3;
    s->dirty=true;
    assert(reading_flush(s,0));
    reading_state_release(s);
}
static void rx_validate(const char *path,unsigned offset,unsigned turns) {
    reading_state_t *s=reading_state_open(path,PRIVATE_ROOT,STORAGE_SD_ROOT,session);
    assert(s && !s->progress_error && s->has_progress && s->progress.pos.offset==offset);
    assert(s->progress.turns==turns && s->progress.read_ms==8001 && s->progress.depth==1 &&
           s->progress.history[0].offset==3);
    reading_state_release(s);
}
static void rx_endpoint(int fd,bool host,enum rx_fault fault) {
    char dir[32];
    snprintf(dir,sizeof dir,"endpoint-%d-%d",fault,host);
    assert(!mkdir(dir,0700) && !chdir(dir) && storage_mkdirs(BOOK_ROOT));
    if (host) {
        rx_seed(rx_file,3);
        rx_seed(rx_copy,6);
        assert(replace(BOOK_ROOT "/.secret.txt",rx_content,sizeof rx_content-1));
        assert(replace(BOOK_ROOT "/extra.txt","outside",7));
    } else if (fault==RX_DIFFERENT)
        assert(replace(rx_other,"大河相遇，明月千里。",sizeof rx_content-1));
    else rx_seed(rx_other,12);
    rx_test_t t={.fd=fd,.host=host,.fault=fault};
    rx_link_t l={.ctx=&t,.io=rx_io,.cancelled=rx_cancelled,.progress=rx_report,
        .root=BOOK_ROOT,.internal=PRIVATE_ROOT,.card=STORAGE_SD_ROOT,.session=session,.host=host};
    rx_progress_t p;
    bool ok=reading_exchange(&l,&p);
    assert(!rx_pins);
    fail_save=false;
    if (fault==RX_NORMAL || fault==RX_AGAIN || fault==RX_DIFFERENT) {
        assert(ok && p.stage==RX_FINISH && p.scanned==(host?3u:1u) && p.hashed==(host?2u:1u));
        assert(p.completed==(fault!=RX_DIFFERENT) && p.updated==(host && fault!=RX_DIFFERENT?2u:0u));
        if (fault==RX_AGAIN) assert(reading_exchange(&l,&p) && !p.updated);
    } else assert(!ok);
    if (host && fault!=RX_STALE) {
        bool merged=fault==RX_NORMAL || fault==RX_AGAIN;
        rx_validate(rx_file,merged?12:3,3);
        rx_validate(rx_copy,merged?12:6,6);
    } else if (!host && fault!=RX_DIFFERENT) rx_validate(rx_other,12,12);
    assert(!close(fd) && !chdir(".."));
}
static void rx_regression(void) {
    parked=exporting=writing=fail_save=fail_card=false;
    void (*previous)(int)=signal(SIGPIPE,SIG_IGN);
    for (int i=0;i<=RX_DIFFERENT;i++) {
        int pair[2];
        assert(!socketpair(AF_UNIX,SOCK_STREAM,0,pair));
        pid_t child=fork();
        assert(child>=0);
        if (!child) {
            close(pair[0]);alarm(10);rx_endpoint(pair[1],false,i);_exit(0);
        }
        close(pair[1]);
        rx_endpoint(pair[0],true,i);
        int status=0;
        assert(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));
    }
    signal(SIGPIPE,previous);
    puts("PASS X7P reading exchange, two libraries, renamed duplicates, SHA-256, invalid frames, stale and cancelled writes");
}

extern uint16_t sync_test_port(void);
extern void sync_test_address(bool creator,bool hotspot,uint16_t port);
extern void sync_join_test(void);
static void rx_wait(sync_screen_t *s,sync_phase_t phase) {
    for (int i=0;i<800 && s->view.phase!=phase;i++) {
        usleep(10000);
        sync_screen_tick(s,now+=10);
        if (s->view.phase>=SYNC_DONE && s->view.phase!=phase) break;
    }
    assert(s->view.phase==phase);
}
static void rx_tap(sync_screen_t *s,int x,int y) {
    assert(sync_screen_input(s,false,0,x,y,x,y)==SYNC_STAY);
}
static void rx_digits(sync_screen_t *s,const char *digits) {
    for (const char *p=digits;*p;p++) {
        int i=*p=='.'?9:*p=='0'?10:*p-'1';
        rx_tap(s,130+i%3*210,470+i/3*132);
    }
}
static void rx_more_formats(bool creator,bool check) {
    const char *books[]={"book.epub","book.mobi","book.azw3"};
    for (int i=0;i<3;i++) {
        char name[96],path[96];
        snprintf(name,sizeof name,"../%s",books[i]);
        snprintf(path,sizeof path,BOOK_ROOT "/%s",books[i]);
        if (!check) assert(!link(name,path));
        reading_state_t *r=reading_state_open(path,PRIVATE_ROOT,STORAGE_SD_ROOT,session);
        assert(r && !r->progress_error);
        mogo_position_t pos={i==0?1u:0u,2u};
        if (check) {
            assert(r->has_progress && r->progress.pos.chapter==pos.chapter && r->progress.pos.offset==pos.offset);
            mogo_page_source_t source={0};
            assert(mogo_read_source(&source,path,&pos)==MOGO_OK && source.len>2 &&
                   !memcmp(source.bytes,"Sec",3));
            mogo_source_close(&source);
        } else if (creator) {
            r->progress.pos=pos;
            r->dirty=true;
            assert(reading_flush(r,0));
        }
        reading_state_release(r);
    }
}
static void rx_stream(bool creator,uint16_t port,int pipefd,int scenario) {
    alarm(20);
    bool hotspot=scenario==1;
    sync_test_address(creator,hotspot,port);
    char dir[32];
    snprintf(dir,sizeof dir,"tls-%d-%d",scenario,creator);
    assert(!mkdir(dir,0700) && !chdir(dir) && storage_mkdirs(BOOK_ROOT));
    rx_seed(creator?rx_file:rx_other,creator?3:12);
    if (!scenario) rx_more_formats(creator,false);
    sync_screen_t s={.card=session};
    if (hotspot) rx_tap(&s,500,330);
    assert(s.hotspot==hotspot);
    rx_tap(&s,262,creator?501:700);
    assert(s.active && !reading_sync_start(creator,hotspot,session));
    if (creator) {
        rx_wait(&s,SYNC_WAIT);
        assert(strlen(s.view.code)==SYNC_DIGITS &&
               write(pipefd,s.view.code,SYNC_DIGITS)==SYNC_DIGITS);
    } else {
        rx_wait(&s,SYNC_SEARCH);
        char pin[SYNC_DIGITS+1]={0};
        assert(read(pipefd,pin,SYNC_DIGITS)==SYNC_DIGITS);
        if (hotspot) {
            rx_tap(&s,220,995);
            rx_digits(&s,"10.0.0.3");
            rx_tap(&s,340,1020);
            assert(s.view.phase==SYNC_MANUAL && s.invalid);
            rx_tap(&s,256,1111);
            rx_tap(&s,220,995);
            rx_digits(&s,"192.168.1.10");
            usleep(150000);
            rx_tap(&s,340,1020);
        } else {
            for (int i=0;i<400 && !s.view.count;i++) {
                usleep(10000);
                sync_screen_tick(&s,now+=10);
            }
            assert(s.view.count==1 && s.view.addresses[0]==0xc0a8010a);
            rx_tap(&s,126,390);
        }
        assert(s.view.phase==SYNC_CODE);
        rx_digits(&s,pin);
        rx_tap(&s,340,1020);
    }
    assert(!close(pipefd));
    if (creator) {
        rx_wait(&s,SYNC_CONFIRM);
        assert(!s.view.code[0] && !s.view.progress.scanned);
        rx_validate(rx_file,3,3);
        rx_tap(&s,308,scenario==2?1070:984);
    }
    if (scenario!=2) {
        rx_wait(&s,SYNC_RUNNING);
        usleep(50000);
        sync_status_t waiting;
        reading_sync_snapshot(&waiting);
        assert(!waiting.progress.scanned);
        assert(!reading_sync_pause());
        reading_sync_presented();
        for (int i=0;i<300 && !reading_sync_pause();i++) usleep(10000);
        assert(reading_sync_pause());
        reading_sync_resume();
        rx_wait(&s,SYNC_DONE);
        assert(s.view.progress.completed==(scenario?1u:4u) &&
               s.view.progress.updated==(creator?1u:scenario?0u:3u));
    } else if (!creator) {
        rx_wait(&s,SYNC_REJECTED);
    }
    sync_join_test();
    assert(!reading_sync_busy() && !rx_pins);
    if (!scenario) rx_more_formats(creator,true);
    rx_validate(creator?rx_file:rx_other,creator && scenario==2?3:12,creator?3:12);
    assert(!chdir(".."));
    alarm(0);
}
static void rx_network_regression(void) {
    void (*previous)(int)=signal(SIGPIPE,SIG_IGN);
    for (int i=0;i<3;i++) {
        uint16_t port=sync_test_port();
        int channel[2];
        assert(!pipe(channel));
        pid_t child=fork();
        assert(child>=0);
        if (!child) {
            close(channel[1]);
            rx_stream(false,port,channel[0],i);
            _exit(0);
        }
        close(channel[0]);
        rx_stream(true,port,channel[1],i);
        int status=0;
        assert(waitpid(child,&status,0)==child && WIFEXITED(status) && !WEXITSTATUS(status));
    }
    signal(SIGPIPE,previous);
    puts("PASS X7P firmware pair, UDP discovery, manual IP, TLS, consent, display barrier, resume and refusal");
}
