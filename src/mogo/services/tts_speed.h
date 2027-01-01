// 16 kHz 单声道定点变速不变调（基音周期重叠相加）与倍速档位表。
// Fixed-point 16 kHz mono pitch-preserving time-scale modification (PSOLA) and speed presets.
#pragma once
#include "tts_audio.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    TTS_SPEED_MIN_PERIOD = 40,                        ///< 400 Hz @ 16 kHz / 400 Hz pitch ceiling at 16 kHz
    TTS_SPEED_MAX_PERIOD = 240,                       ///< 66.7 Hz @ 16 kHz / 66.7 Hz pitch floor at 16 kHz
    TTS_SPEED_WINDOW = 2 * TTS_SPEED_MAX_PERIOD,      ///< 单步所需最小样本窗 / Minimum analysis window (30 ms)
    TTS_SPEED_BUF_CAP = TTS_SPEED_WINDOW + TTS_OUTPUT ///< 输入累加缓冲容量 / Input buffer capacity
};

typedef struct {
    int16_t in_buf[TTS_SPEED_BUF_CAP];
    size_t in_len;
    unsigned speed_pct;
    uint32_t remaining_copy;
    uint32_t err;
    int prev_period;
    uint32_t prev_min_diff;
} tts_speed_t;

/// 倍速档位查询与标准化（80 / 100 / 125 / 150 / 175 / 200）。/ Speed preset catalog and snapping.
size_t tts_speed_preset_count(void);
unsigned tts_speed_preset_value(size_t index);
const char *tts_speed_preset_label(size_t index);
const char *tts_speed_label_for(unsigned speed_pct);
unsigned tts_speed_snap(unsigned speed_pct);

/// 重置变速状态。/ Reset time-scale processor state.
void tts_speed_init(tts_speed_t *s);
/// 按当前倍速（百分比，100 为原速直通）实时处理 16 kHz 单声道 PCM16。
/// Process mono 16 kHz PCM16 at speed_pct (100 = zero-overhead pass-through).
bool tts_speed_process(tts_speed_t *s, unsigned speed_pct, const int16_t *in, size_t count,
                       tts_sink_t sink, void *ctx);
/// 输出缓冲内剩余不足一窗的尾部样本。/ Drain buffered tail samples at end of stream.
bool tts_speed_flush(tts_speed_t *s, tts_sink_t sink, void *ctx);
