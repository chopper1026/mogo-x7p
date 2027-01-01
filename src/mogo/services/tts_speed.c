// 16 kHz 单声道定点变速不变调（Sonic 风格基音周期重叠相加），无浮点、无堆分配。
// Fixed-point 16 kHz mono pitch-preserving time-scale modification (Sonic-style PSOLA); integer-only, zero heap.
#include "tts_speed.h"
#include <string.h>

static const uint8_t k_presets[] = {80, 100, 125, 150, 175, 200};
static const char *const k_labels[] = {"0.8×", "1.0×", "1.25×", "1.5×", "1.75×", "2.0×"};

size_t tts_speed_preset_count(void) { return sizeof(k_presets) / sizeof(*k_presets); }

unsigned tts_speed_preset_value(size_t index) {
    return index < tts_speed_preset_count() ? k_presets[index] : 100u;
}

const char *tts_speed_preset_label(size_t index) {
    return index < tts_speed_preset_count() ? k_labels[index] : NULL;
}

unsigned tts_speed_snap(unsigned speed_pct) {
    unsigned best = k_presets[1];
    unsigned best_diff = speed_pct > best ? speed_pct - best : best - speed_pct;
    for (size_t i = 0; i < tts_speed_preset_count(); ++i) {
        unsigned v = k_presets[i];
        unsigned d = speed_pct > v ? speed_pct - v : v - speed_pct;
        if (d < best_diff) {
            best = v;
            best_diff = d;
        }
    }
    return best;
}

const char *tts_speed_label_for(unsigned speed_pct) {
    unsigned snapped = tts_speed_snap(speed_pct);
    for (size_t i = 0; i < tts_speed_preset_count(); ++i) {
        if (k_presets[i] == snapped) return k_labels[i];
    }
    return "1.0×";
}

void tts_speed_init(tts_speed_t *s) {
    if (!s) return;
    memset(s, 0, sizeof(*s));
    s->speed_pct = 100;
}

static inline uint32_t abs_diff(int16_t a, int16_t b) {
    int32_t d = (int32_t)a - (int32_t)b;
    return (uint32_t)(d < 0 ? -d : d);
}

// 在给定范围用归一化 AMDF 搜索最佳基音周期。/ Find best pitch period in [min_p, max_p] via normalized AMDF.
static int find_amdf_period(const int16_t *samples, int min_p, int max_p,
                            uint32_t *out_min_diff, uint32_t *out_max_diff) {
    int best_p = min_p;
    int worst_p = min_p;
    uint32_t best_diff = UINT32_MAX;
    uint32_t worst_diff = 0;
    for (int p = min_p; p <= max_p; ++p) {
        uint32_t diff = 0;
        for (int i = 0; i < p; ++i) diff += abs_diff(samples[i], samples[i + p]);
        if (best_diff == UINT32_MAX || (uint64_t)diff * (uint64_t)best_p < (uint64_t)best_diff * (uint64_t)p) {
            best_diff = diff;
            best_p = p;
        }
        if (worst_diff == 0 || (uint64_t)diff * (uint64_t)worst_p > (uint64_t)worst_diff * (uint64_t)p) {
            worst_diff = diff;
            worst_p = p;
        }
    }
    *out_min_diff = best_p ? best_diff / (uint32_t)best_p : 0;
    *out_max_diff = worst_p ? worst_diff / (uint32_t)worst_p : 0;
    return best_p;
}

static int find_pitch_period(tts_speed_t *s) {
    int16_t down[TTS_SPEED_MAX_PERIOD];
    for (int i = 0; i < TTS_SPEED_MAX_PERIOD; ++i) {
        down[i] = (int16_t)(((int32_t)s->in_buf[2 * i] + (int32_t)s->in_buf[2 * i + 1]) >> 1);
    }
    uint32_t min_d = 0, max_d = 0;
    int coarse = find_amdf_period(down, TTS_SPEED_MIN_PERIOD / 2, TTS_SPEED_MAX_PERIOD / 2, &min_d, &max_d);
    // 静音或极低能量段用固定中周期平滑过渡，避免噪声触发抖动。
    // Use a steady mid-length period across near-silence to prevent noisy pitch jumps.
    if (max_d < 16u) {
        s->prev_period = 0;
        s->prev_min_diff = 0;
        return 120;
    }
    int lo = coarse * 2 - 2;
    int hi = coarse * 2 + 2;
    if (lo < TTS_SPEED_MIN_PERIOD) lo = TTS_SPEED_MIN_PERIOD;
    if (hi > TTS_SPEED_MAX_PERIOD) hi = TTS_SPEED_MAX_PERIOD;
    int period = find_amdf_period(s->in_buf, lo, hi, &min_d, &max_d);

    // 弱周期清音段沿用上一有效周期以抑制半频/倍频跳变。
    // Keep the prior period on weakly periodic/unvoiced frames to damp octave jumps.
    bool prefer_prev = s->prev_period >= TTS_SPEED_MIN_PERIOD &&
                       s->prev_period <= TTS_SPEED_MAX_PERIOD &&
                       min_d > 0 &&
                       (max_d <= min_d * 2u || (s->prev_min_diff > 0 && min_d * 2u > s->prev_min_diff * 3u));
    int chosen = prefer_prev ? s->prev_period : period;
    s->prev_period = period;
    s->prev_min_diff = min_d;
    return chosen;
}

static bool copy_remaining(tts_speed_t *s, tts_sink_t sink, void *ctx) {
    if (!s->remaining_copy || !s->in_len) return true;
    size_t take = s->in_len < s->remaining_copy ? s->in_len : (size_t)s->remaining_copy;
    if (!sink(s->in_buf, take, ctx)) return false;
    s->in_len -= take;
    if (s->in_len) memmove(s->in_buf, s->in_buf + take, s->in_len * sizeof(int16_t));
    s->remaining_copy -= (uint32_t)take;
    return true;
}

bool tts_speed_flush(tts_speed_t *s, tts_sink_t sink, void *ctx) {
    if (!s || !sink) return false;
    if (s->in_len) {
        size_t n = s->in_len;
        s->in_len = 0;
        if (!sink(s->in_buf, n, ctx)) return false;
    }
    s->remaining_copy = 0;
    s->err = 0;
    s->prev_period = 0;
    s->prev_min_diff = 0;
    return true;
}

bool tts_speed_process(tts_speed_t *s, unsigned speed_pct, const int16_t *in, size_t count,
                       tts_sink_t sink, void *ctx) {
    if (!s || !sink) return false;
    if (!count) return true;
    if (!in) return false;
    speed_pct = tts_speed_snap(speed_pct);
    if (speed_pct != s->speed_pct) {
        s->speed_pct = speed_pct;
        s->remaining_copy = 0;
        s->err = 0;
    }
    // 1.0× 原速直通，排空残留后零拷贝送样。/ Pass through at 1.0x after draining any buffered tail.
    if (speed_pct == 100u) {
        if (s->in_len && !tts_speed_flush(s, sink, ctx)) return false;
        return sink(in, count, ctx);
    }

    int16_t out[TTS_SPEED_MAX_PERIOD];
    while (count) {
        size_t room = TTS_SPEED_BUF_CAP - s->in_len;
        size_t add = count < room ? count : room;
        memcpy(s->in_buf + s->in_len, in, add * sizeof(int16_t));
        s->in_len += add;
        in += add;
        count -= add;

        if (!copy_remaining(s, sink, ctx)) return false;

        while (!s->remaining_copy && s->in_len >= TTS_SPEED_WINDOW) {
            int p = find_pitch_period(s);
            if (speed_pct > 100u) {
                // 加速：把相邻两个周期线性淡入淡出合并为一个周期，消费 2P 输出 P。
                // Speed up: cross-fade two pitch periods into one (consume 2P, emit P).
                for (int i = 0; i < p; ++i) {
                    int32_t acc = (int32_t)s->in_buf[i] * (p - i) + (int32_t)s->in_buf[p + i] * i;
                    out[i] = (int16_t)(acc / p);
                }
                if (!sink(out, (size_t)p, ctx)) return false;
                size_t consume = (size_t)(2 * p);
                s->in_len -= consume;
                if (s->in_len) memmove(s->in_buf, s->in_buf + consume, s->in_len * sizeof(int16_t));
                uint32_t num = (uint32_t)p * (200u - speed_pct) + s->err;
                uint32_t den = speed_pct - 100u;
                s->remaining_copy = num / den;
                s->err = num % den;
            } else {
                // 减速：先原样输出首周期 P，再把第 2 周期淡出到第 1 周期，消费 P 输出 2P。
                // Slow down: emit first period P, then cross-fade period 2 into period 1 (consume P, emit 2P).
                if (!sink(s->in_buf, (size_t)p, ctx)) return false;
                for (int i = 0; i < p; ++i) {
                    int32_t acc = (int32_t)s->in_buf[p + i] * (p - i) + (int32_t)s->in_buf[i] * i;
                    out[i] = (int16_t)(acc / p);
                }
                if (!sink(out, (size_t)p, ctx)) return false;
                size_t consume = (size_t)p;
                s->in_len -= consume;
                if (s->in_len) memmove(s->in_buf, s->in_buf + consume, s->in_len * sizeof(int16_t));
                uint32_t num = (uint32_t)p * (2u * speed_pct - 100u) + s->err;
                uint32_t den = 100u - speed_pct;
                s->remaining_copy = num / den;
                s->err = num % den;
            }
            if (!copy_remaining(s, sink, ctx)) return false;
        }
    }
    return true;
}
