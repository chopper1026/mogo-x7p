#pragma once
#include <stdbool.h>
#include <stdint.h>

// At most one second of queued speech. Never hold a page marker or the final tail.
static inline bool tts_recovery_low(unsigned blocks,unsigned speed) {
    return blocks && blocks*24u*100u<=1000u*speed;
}

// After an underrun, wait for 3 s of real PCM and sustained refill at >=1.5x.
// A single burst cannot prove throughput. Keep the normal threshold on slow paths.
typedef struct {
    int64_t first_us;
    unsigned first_samples;
} tts_recovery_t;

static inline bool tts_recovery_ready(tts_recovery_t *r, unsigned samples,
                                      unsigned speed, int64_t now_us) {
    if (!samples || !speed) return false;
    if (!r->first_samples) {
        r->first_samples=samples;
        r->first_us=now_us;
        return false;
    }
    if (samples<480u*speed || samples<=r->first_samples || now_us<r->first_us) return false;
    // 16 kHz * (speed / 100) * 1.5 = 240 * speed samples/s.
    return (int64_t)(samples-r->first_samples)*1000000 >=
           (now_us-r->first_us)*240*speed;
}

// Speaker TX holds ~1085 ms on this board. Do not boost at startup or on
// ordinary 15 ms writes. Bound each rescue burst so the mixer can run.
static inline bool tts_rescue_needed(bool active,unsigned gap_ms,unsigned cache_ms) {
    return active ? cache_ms<960u : gap_ms>=100u && cache_ms<720u;
}

// After real TX starvation, keep the pending frame until scheduling settles.
// A single delayed wake cannot count as an entire stable interval.
static inline bool tts_wake_stable(unsigned *stable_ms,unsigned gap_ms) {
    *stable_ms=gap_ms>20u ? 0 : *stable_ms+gap_ms;
    return *stable_ms>=48u;
}
