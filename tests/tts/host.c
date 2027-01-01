/* No network, card or speaker. Exercise the production workers and SSE parser. */
#include "services/tts_runtime.h"
#include "services/tts_key.h"
#include "epd_http_stream.h"
#include <pthread.h>
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <unistd.h>
#include <time.h>

atomic_uint test_requests, test_samples, test_probes, test_open, test_leases;
atomic_int test_http=200;
atomic_bool test_starved,test_continue;
atomic_uint test_audio_count,test_holds;
static bool expect_ramp;
atomic_bool test_configured=true;
#if !defined(TEST_TTS_ONLY) && !defined(TEST_TTS_SETUP)
void tts_setup_start(bool book) { assert(book); }
#endif
bool tts_key_configured(char *mask) { if (mask) strcpy(mask,"sk-****test"); return test_configured; }
bool tts_load_key_for(uint32_t session,char *key) {
    assert(session==1);
    strcpy(key,"fixture");
    return test_configured;
}
void tts_clear_key(char *key) { memset(key,0,TTS_KEY_BYTES); }
uint32_t tts_card_session(void) { return 1; }
static pthread_mutex_t mu=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond=PTHREAD_COND_INITIALIZER;
static unsigned signals;
bool tts_signals_init(unsigned count) { return count<=32; }
void tts_signal(unsigned i) {
    pthread_mutex_lock(&mu);
    signals|=1u<<i;
    pthread_cond_broadcast(&cond);
    pthread_mutex_unlock(&mu);
}
void tts_wait(unsigned i) {
    pthread_mutex_lock(&mu);
    while (!(signals&(1u<<i))) pthread_cond_wait(&cond,&mu);
    signals&=~(1u<<i);
    pthread_mutex_unlock(&mu);
}
typedef struct { void (*fn)(void *); void *arg; } start_t;
static void *launch(void *arg) {
    start_t job=*(start_t *)arg;
    free(arg);
    job.fn(job.arg);
    return NULL;
}
bool tts_thread(const char *name,void (*fn)(void *),void *arg,unsigned bytes,unsigned priority) {
    (void)name; (void)bytes; (void)priority;
    pthread_t t;
    start_t *job=malloc(sizeof(*job));
    *job=(start_t){fn,arg};
    assert(!pthread_create(&t,NULL,launch,job));
    assert(!pthread_detach(t));
    return true;
}
int64_t tts_clock_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (int64_t)t.tv_sec*1000000+t.tv_nsec/1000;
}
bool tts_network_acquire(void) { assert(atomic_fetch_add(&test_leases,1)==0); return true; }
bool tts_network_ready(bool (*stop)(void)) { return !stop(); }
void tts_network_release(void) { assert(atomic_fetch_sub(&test_leases,1)==1); }
tts_state_t tts_output_open(bool (*stop)(void)) {
    (void)stop;
    assert(atomic_fetch_add(&test_open,1)==0);
    return TTS_IDLE;
}
tts_state_t tts_output_write(const int16_t *pcm,size_t n) {
    assert(pcm && n && n<=240);
    // Constant +16384 fixture, after FIR startup and the 8 ms ramp.
    if (!test_samples && n==240) assert(abs(pcm[239]-2621)<=3);
    if (test_http==-6 && (test_audio_count+=n)==83520) test_starved=true;
    if (test_http==-7) {
        if (expect_ramp) {
            assert(n==240 && abs(pcm[0])<32 && abs(pcm[239]-2621)<=3);
            expect_ramp=false;
        }
        // One speaker underrun every third page, well before its tail.
        unsigned total=(test_audio_count+=n);
        if (total%(3*625*384)==2*625*384+2400) test_starved=true;
    }
    test_samples+=n;
    return TTS_IDLE;
}
tts_state_t tts_output_recover(void) {
    ++test_holds;
    expect_ramp=test_http==-7;
    return TTS_IDLE;
}
bool tts_output_starved(void) { return atomic_exchange(&test_starved,false); }
bool tts_output_close(bool drain) {
    (void)drain;
    assert(atomic_fetch_sub(&test_open,1)==1);
    return true;
}
#ifdef TEST_TTS_ONLY
#define test_mimo_stream epd_http_stream_perform
#endif
bool test_mimo_stream(const epd_http_stream_request_t *q,epd_http_stream_response_t *r) {
    assert(!strcmp(q->host,"api.xiaomimimo.com") && !strcmp(q->path,"/v1/chat/completions"));
    assert(!strcmp(q->method,"POST") && !strcmp(q->headers[0].name,"api-key"));
    assert(!strcmp(q->headers[0].value,"fixture") && strstr(q->body,"mimo-v2.5-tts"));
    if (strstr(q->body,"配置成功，可以开始听书了。")) test_probes++;
    test_requests++;
    int mode=test_http;
    if (mode==-1) { while (!q->cancelled(q->user)) usleep(500); return false; }
    r->status=mode<0?200:mode;
    if (r->status!=200) return false;
    if (!q->on_header(q->user,"Content-Type",mode==-2?"text/plain":"text/event-stream; charset=utf-8")) return false;
    const char *prefix=": heartbeat\r\n\ndata: {\"choices\":[{\"delta\":{\"audio\":{\"data\":\"";
    const char *tail="\"}},\"finish_reason\":\"stop\"}]}\r\n\ndata: [DONE]\r\n";
    char msg[2048];
    strcpy(msg,prefix);
    for (int i=0;i<1536;i+=8) memcpy(msg+strlen(prefix)+i,"AEAAQABA",8);
    strcpy(msg+strlen(prefix)+1536,tail);
    if (mode==-3) msg[strlen(prefix)+40]='?';
    if (mode==-4) *strstr(msg,"data: [DONE]")=0;
    if (mode==-5) memcpy(strstr(msg,"stop"),"fail",4);
    bool valid=false;
    if (mode==-6 || mode==-7) {
        // Keep the request live after the first 250 blocks, with no page marker.
        char packet[2048];
        memcpy(packet,msg,strlen(prefix)+1536);
        strcpy(packet+strlen(prefix)+1536,"\"}}}]}\r\n\r\n");
        for (unsigned i=0;i<(mode==-6?250:624);++i) {
            if (q->on_body(q->user,(const unsigned char *)packet,strlen(packet),&valid)!=EPD_HTTP_STREAM_CONTINUE)
                return false;
        }
        while (mode==-6 && !test_continue && !q->cancelled(q->user)) usleep(500);
        if (q->cancelled(q->user)) return false;
    }
    for (size_t i=0;msg[i];i++) {
        epd_http_stream_action_t a=q->on_body(q->user,(const unsigned char *)msg+i,1,&valid);
        if (a!=EPD_HTTP_STREAM_CONTINUE) return a==EPD_HTTP_STREAM_COMPLETE && valid;
    }
    return true;
}
