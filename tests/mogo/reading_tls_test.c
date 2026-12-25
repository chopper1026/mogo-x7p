// SPDX-License-Identifier: GPL-3.0-only
#include "reading_tls.h"
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/wait.h>

static int output(void *ctx,const unsigned char *p,size_t n) {
    return (int)write(*(int *)ctx,p,n);
}
static int input(void *ctx,unsigned char *p,size_t n) {
    return (int)read(*(int *)ctx,p,n>97?97:n);
}
static void endpoint(int fd,bool host,bool mismatch,char *code) {
    alarm(10);
    sync_tls_t s;
    assert(sync_tls_init(&s,host));
    if (mismatch && !host) code[0]=code[0]=='0'?'1':'0';
    bool ok=sync_tls_pair(&s,code,&fd,output,input);
    assert(ok!=mismatch);
    if (ok) {
        unsigned char local[4096],remote[4096];
        memset(local,host?17:69,sizeof local);
        assert(sync_tls_io(&s,host?local:remote,sizeof local,host));
        assert(sync_tls_io(&s,host?remote:local,sizeof local,!host));
        for (unsigned i=0;i<sizeof remote;i++) assert(remote[i]==(host?69:17));
    }
    sync_tls_release(&s);
    close(fd);
    alarm(0);
}
int main(void) {
    assert(reading_sync_allowed(0xc0a80101,0xffffff00,0xc0a80102));
    assert(!reading_sync_allowed(0xc0a80101,0xffffff00,0xc0a80101));
    assert(!reading_sync_allowed(0xc0a80101,0xffffff00,0xc0a801ff));
    assert(!reading_sync_allowed(0xc0a80101,0xffffff00,0xc0a80100));
    assert(!reading_sync_allowed(0xc0a80101,0xffffff00,0xc0a80202));
    assert(!reading_sync_allowed(0xc0a80101,0,0x08080808));
    signal(SIGPIPE,SIG_IGN);
    for (int i=0;i<2;i++) {
        sync_tls_t s;
        char code[SYNC_DIGITS+1];
        assert(sync_tls_init(&s,true) && sync_tls_code(&s,code) && strlen(code)==SYNC_DIGITS);
        sync_tls_release(&s);
        int fds[2];
        assert(!socketpair(AF_UNIX,SOCK_STREAM,0,fds));
        pid_t child=fork();
        assert(child>=0);
        if (!child) {
            close(fds[0]);
            endpoint(fds[1],false,i,code);
            _exit(0);
        }
        close(fds[1]);
        endpoint(fds[0],true,i,code);
        int result;
        assert(waitpid(child,&result,0)==child && WIFEXITED(result) && !WEXITSTATUS(result));
    }
    puts("PASS X7P local subnet and SDK paired TLS, fragmented bidirectional I/O and wrong code rejection");
}
