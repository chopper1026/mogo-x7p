// X7pro platform bindings for the single MiMo session.
#include "services/tts_runtime.h"
#include "services/tts_recovery.h"
#include "epd_memory.h"
#include "storage.h"

uint32_t tts_card_session(void) { return storage_card_session(); }
#include "wlan_service.h"
#include "epd_pcm_output.h"

static struct rt_event signals;
static wlan_lease_t lease;
static bool latency;
static epd_pcm_output_t *output;
static uint32_t last_empty;
static rt_tick_t last_write;
static bool wrote,rescue,priming;
static unsigned burst;
_Static_assert(RT_TICK_PER_SECOND==1000,"PCM pacing requires millisecond ticks");

// Called only by tts_pcm, outside audio and memory guards. A short rescue
// can preempt main/TCP (10). Restore the thread's own priority on exit.
static void set_rescue(bool enable) {
    if (enable==rescue) return;
    rt_thread_t self=rt_thread_self();
    rt_uint8_t priority=enable ? 9 : self->init_priority;
    if (rt_thread_control(self,RT_THREAD_CTRL_CHANGE_PRIORITY,&priority)==RT_EOK) {
        rescue=enable;
        burst=0;
    }
}
static bool (*cancelled)(void);

bool tts_thread(const char *name,void (*entry)(void *),void *arg,unsigned bytes,unsigned priority) {
    rt_thread_t thread=epd_thread_create_psram(name,entry,arg,bytes,priority,10);
    if (!thread) return false;
    if (rt_thread_startup(thread)==RT_EOK) return true;
    rt_thread_delete(thread);
    return false;
}
bool tts_signals_init(unsigned count) {
    static bool initialized;
    if (count>32) return false;
    if (!initialized) initialized=rt_event_init(&signals,"tts",RT_IPC_FLAG_FIFO)==RT_EOK;
    return initialized;
}
void tts_signal(unsigned id) { rt_event_send(&signals,1u<<id); }
void tts_wait(unsigned id) {
    rt_uint32_t bits;
    rt_event_recv(&signals,1u<<id,RT_EVENT_FLAG_OR|RT_EVENT_FLAG_CLEAR,RT_WAITING_FOREVER,&bits);
}
int64_t tts_clock_us(void) { return (int64_t)rt_tick_get()*1000000/RT_TICK_PER_SECOND; }

bool tts_network_acquire(void) {
    lease=(wlan_lease_t){0};
    return wlan_service_lease_acquire(&lease)==RT_EOK;
}
static bool stop(void *arg) { return (*(bool (**)(void))arg)(); }
bool tts_network_ready(bool (*cancel)(void)) {
    if (!wlan_service_lease_wait_ready(&lease,16000,stop,&cancel)) return false;
    wlan_service_low_latency_acquire();
    latency=true;
    return true;
}
void tts_network_release(void) {
    if (latency) wlan_service_low_latency_release();
    latency=false;
    wlan_service_lease_release(&lease);
}

tts_state_t tts_output_open(bool (*cancel)(void)) {
    cancelled=cancel;
    wrote=rescue=priming=false;
    burst=0;
    output=epd_pcm_output_open_controlled(AUDIO_TYPE_LOCAL_MUSIC,16000,NULL,NULL);
    last_empty=audio_server_get_speaker_tx_empty_total();
    return output ? TTS_IDLE : TTS_I2S_ERROR;
}
bool tts_output_starved(void) {
    uint32_t total=audio_server_get_speaker_tx_empty_total();
    bool changed=total!=last_empty;
    last_empty=total;
    return changed && !priming && get_server_current_device()==AUDIO_DEVICE_SPEAKER &&
           !epd_pcm_output_route_changed(output);
}
tts_state_t tts_output_recover(void) {
    rt_tick_t start=rt_tick_get(),prev=start;
    unsigned stable=0;
    while (true) {
        if (cancelled()) return TTS_WRITE_ERROR;
        if (epd_pcm_output_route_changed(output)) return TTS_PAUSED;
        rt_thread_mdelay(6);
        rt_tick_t now=rt_tick_get();
        if (now-start>=12000u) return TTS_WRITE_TIMEOUT;
        if (tts_wake_stable(&stable,now-prev)) {
            // The mixer can still report silence before its first new frame.
            // Do not treat those final zeros as another distinct underrun.
            priming=true;
            last_empty=audio_server_get_speaker_tx_empty_total();
            return TTS_IDLE;
        }
        prev=now;
    }
}
tts_state_t tts_output_write(const int16_t *data,size_t samples) {
    if (!data || !samples || samples>240) return TTS_WRITE_ERROR;
    const uint8_t *p=(const uint8_t *)data;
    size_t left=samples*2;
    rt_tick_t progress=rt_tick_get();
    while (left) {
        if (cancelled()) return TTS_WRITE_ERROR;
        int n=epd_pcm_output_write(output,p,left);
        unsigned cached=n>0 ? epd_pcm_output_cached_ms(output) : 0;
        if (n==-1 || n==-3 || n==-4) return TTS_PAUSED;
        if (n<0 || (size_t)n>left || n%2) return TTS_WRITE_ERROR;
        if (n) {
            p+=n;
            left-=n;
            progress=rt_tick_get();
            unsigned gap=wrote ? progress-last_write : 0;
            last_write=progress;
            wrote=true;
            if (priming && cached>=60u) {
                last_empty=audio_server_get_speaker_tx_empty_total();
                priming=false;
            }
            set_rescue(get_server_current_device()==AUDIO_DEVICE_SPEAKER &&
                       tts_rescue_needed(rescue,gap,cached));
            if (rescue && ++burst>=4) {
                burst=0;
                rt_thread_mdelay(1);
            }
            continue;
        }
        priming=false;
        set_rescue(false);
        if (rt_tick_get()-progress>3*RT_TICK_PER_SECOND) return TTS_WRITE_TIMEOUT;
        rt_thread_mdelay(4);
    }
    return TTS_IDLE;
}
bool tts_output_close(bool drain) {
    set_rescue(false);
    int result=1;
    rt_tick_t begin=rt_tick_get();
    while (drain && !cancelled()) {
        result=epd_pcm_output_drain_step(output,(uint32_t)(tts_clock_us()/1000));
        if (result || rt_tick_get()-begin>4*RT_TICK_PER_SECOND) break;
        rt_thread_mdelay(5);
    }
    epd_pcm_output_close(output);
    output=NULL;
    return result>0;
}
