#include "services/tts.h"
#include "services/tts_recovery.h"
#include "services/tts_runtime.h"
#include <stdatomic.h>
#include <stdio.h>
#include <unistd.h>
#include <assert.h>
#include <string.h>

extern atomic_int test_http;
extern atomic_bool test_continue;
extern atomic_uint test_audio_count,test_holds;
extern atomic_uint test_requests,test_probes,test_samples,test_open,test_leases;
extern atomic_bool test_configured;
extern size_t mogo_host_available;
static void await(bool turn) {
    int64_t start=tts_clock_us();
    while (tts_busy() && (!turn || !tts_turn_due())) {
        assert(tts_clock_us()-start<3000000);
        usleep(500);
    }
    if (turn) assert(tts_turn_due());
    else assert(!test_open && !test_leases);
}
static void recovery_tests(void) {
    assert(!tts_rescue_needed(false,0,15) && !tts_rescue_needed(false,225,880));
    assert(tts_rescue_needed(false,302,365) && tts_rescue_needed(true,4,910));
    assert(!tts_rescue_needed(true,4,960));
    unsigned stable=0;
    unsigned gaps[]={6,6,6,151,6,6,6,6,305,148,6,6,6,6,6,6,6};
    for (unsigned i=0;i<sizeof(gaps)/sizeof(*gaps);++i)
        assert(!tts_wake_stable(&stable,gaps[i]));
    assert(tts_wake_stable(&stable,6));
    assert(tts_recovery_low(32,100) && tts_recovery_low(41,100));
    assert(!tts_recovery_low(42,100) && !tts_recovery_low(845,100));
    assert(tts_recovery_low(83,200) && !tts_recovery_low(84,200));
    // First trace after the two short pages. 50 to 125 blocks in 1083 ms.
    tts_recovery_t r={0};
    assert(!tts_recovery_ready(&r,0,100,163570000));
    assert(!tts_recovery_ready(&r,50*384,100,171167000));
    assert(!tts_recovery_ready(&r,100*384,100,171735000));
    assert(tts_recovery_ready(&r,125*384,100,172250000));
    r=(tts_recovery_t){0};
    assert(!tts_recovery_ready(&r,384,100,0));
    assert(!tts_recovery_ready(&r,48000,100,3000000));
    r=(tts_recovery_t){0};
    assert(!tts_recovery_ready(&r,48000,100,0));
    assert(!tts_recovery_ready(&r,95999,200,100000));
    assert(tts_recovery_ready(&r,96000,200,900000));
}

int main(void) {
    recovery_tests();
    assert(tts_voice_count()==9 && tts_volume()==40 && tts_speed()==100);
    tts_start_verify();
    await(false);
    assert(test_probes==1 && test_requests==1 && tts_state()==TTS_DONE && test_samples==384);
    int errors[]={401,403,402,429,408,504,500,-2,-3,-4,-5};
    tts_state_t expected[]={TTS_KEY_ERROR,TTS_KEY_ERROR,TTS_LIMIT_ERROR,TTS_LIMIT_ERROR,
        TTS_TIMEOUT,TTS_TIMEOUT,TTS_SOURCE_ERROR,TTS_SOURCE_ERROR,TTS_SOURCE_ERROR,TTS_SOURCE_ERROR,TTS_SOURCE_ERROR};
    for (unsigned i=0;i<sizeof errors/sizeof *errors;i++) {
        test_http=errors[i];
        tts_start_verify();
        await(false);
        assert(tts_state()==expected[i]);
    }
    test_configured=false;
    unsigned n=test_requests;
    tts_start_verify();
    await(false);
    assert(tts_state()==TTS_KEY_ERROR && test_requests==n);
    test_configured=true;
    test_http=200;
    // A chapter ending without punctuation must never absorb the next title.
    // Check both immediate and late offers, including a single worker.
    for (int late=0;late<2;late++) {
        mogo_host_available=late?2000000:5000000;
        n=test_requests;
        unsigned samples=test_samples;
        tts_start("Last line",9);
        if (late) {
            tts_prefetch_page(NULL,0);
            await(true);
            assert(test_requests==n+1);
        }
        assert(tts_prefetch_chapter("Title",5));
        assert(!tts_prefetch_chapter("Duplicate",9));
        await(true);
        for (int i=0;i<2000 && test_requests<n+2;i++) usleep(500);
        assert(test_requests==n+2 && test_samples<=samples+384);
        assert(!tts_confirm_preview("Stale",5));
        assert(tts_confirm_preview("Title",5));
        tts_page_advanced("Title",5);
        tts_prefetch_page(NULL,0);
        await(true);
        tts_finish_book();
        await(false);
        assert(test_requests==n+2 && test_samples==samples+768 && tts_state()==TTS_DONE);
    }
    mogo_host_available=5000000;
    for (int j=0;j<20;j++) {
        if (j==10) mogo_host_available=2000000;
        const char *a="First page.",*b="Second page.";
        tts_start(a,strlen(a));
        tts_prefetch_page(b,strlen(b));
        await(true);
        assert(tts_pages_match(a,strlen(a),b,strlen(b)));
        assert(!tts_pages_match(a,strlen(a),"bad",3));
        if (j%2) {
            tts_page_advanced("mismatch",8);
            await(false);
            assert(tts_state()==TTS_IDLE);
        } else {
            // A one-block preview must not overwrite the pending marker.
            assert(tts_confirm_preview(b,strlen(b)));
            usleep(3000);
            assert(tts_turn_due());
            if (j==4 || j==14) {
                tts_pause();
                await(false);
                assert(tts_state()==TTS_PAUSED && !tts_turn_due());
                assert(!tts_confirm_preview(b,strlen(b)));
                continue;
            }
            tts_page_advanced(b,strlen(b));
            tts_prefetch_page(NULL,0);
            await(true);
            tts_finish_book();
            await(false);
            assert(tts_state()==TTS_DONE);
        }
    }
    // Reproduce low reserve + a hardware empty event with 32 blocks remaining.
    for (int pause=0;pause<2;pause++) {
        test_http=-6;
        test_audio_count=0;
        test_continue=false;
        n=test_requests;
        tts_start("Short.",6);
        tts_prefetch_page(NULL,0);
        for (int i=0;i<3000 && (test_audio_count<83520 || tts_state()!=TTS_LOADING);++i) usleep(500);
        assert(test_audio_count==83520 && tts_state()==TTS_LOADING);
        if (pause) {
            tts_pause();
            await(false);
            assert(tts_state()==TTS_PAUSED);
        } else {
            test_continue=true;
            await(true);
            tts_finish_book();
            await(false);
            assert(tts_state()==TTS_DONE && test_audio_count==251*384);
        }
        assert(test_requests==n+1);
    }
    // 16 pages, 240 s of audio at 1x. Keep both workers and the player
    // alive across turns. Inject five underruns and check exact sample counts.
    test_http=-7;
    test_holds=test_audio_count=0;
    mogo_host_available=5000000;
    n=test_requests;
    const char *book[]={"First page.","Second page.","Third page."};
    tts_start(book[0],strlen(book[0]));
    for (unsigned i=0;i<16;++i) {
        const char *next=i==15 ? NULL : book[(i+1)%3];
        tts_prefetch_page(next,next ? strlen(next) : 0);
        await(true);
        if (next && i==2) {
            // A delayed full refresh after the third page. Only already
            // matched next-page PCM may flow. The cursor remains pending.
            assert(!tts_confirm_preview("different",9));
            assert(tts_confirm_preview(next,strlen(next)));
            unsigned prefix=(3*625+200)*384;
            for (int j=0;j<2000 && test_audio_count<prefix;++j) usleep(500);
            assert(test_audio_count==prefix && tts_turn_due());
            usleep(10000);
            assert(test_audio_count==prefix && test_requests==n+4);
        }
        if (next) tts_page_advanced(next,strlen(next));
        else tts_finish_book();
    }
    await(false);
    assert(tts_state()==TTS_DONE && test_requests==n+16);
    assert(test_audio_count==16*625*384 && test_holds==5);
    test_http=-1;
    n=test_requests;
    tts_start_at("End. Resume.",12,5);
    tts_prefetch_page(NULL,0);
    for (int i=0;i<1000 && test_requests==n;i++) usleep(1000);
    assert(test_requests>n && tts_resume_offset()==5);
    tts_pause();
    await(false);
    assert(tts_state()==TTS_PAUSED);
    puts("PASS MiMo worker lifecycle, streaming errors, one/two lanes, page acknowledgement, pause and cleanup");
}
