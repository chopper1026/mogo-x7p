#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef bool (*tts_sink_t)(const int16_t *samples, size_t count, void *context);
/// 16 kHz 输出采样数，非法长度返回零。/ Output samples at 16 kHz, zero for invalid lengths.
size_t tts_sample_count(size_t bytes);
enum { TTS_PHRASE_CHARS=120, TTS_PHRASE_BYTES=TTS_PHRASE_CHARS*4 };
enum { TTS_FRAME=576, TTS_HISTORY=60, TTS_OUTPUT=TTS_FRAME*2/3 };
typedef struct {
    int16_t input[TTS_HISTORY+TTS_FRAME];
    bool headroom; // Streaming playback carries one extra peak bit through time scaling.
} tts_decoder_t;
typedef struct { int32_t start,target; unsigned remaining; } tts_gain_t;
// Apply to half-scale streaming PCM after time scaling. One state per output session.
void tts_render_pcm(tts_gain_t *gain,int16_t *pcm,size_t count,unsigned volume);
/// 保留滤波历史，非末帧必须含完整的三采样组。/ Preserve history across complete triples until the last frame.
bool tts_decode_part(tts_decoder_t *decoder,const uint8_t *data,size_t size,tts_sink_t sink,void *context);
/// 将小米 24 kHz 单声道 PCM16LE 转为 16 kHz。/ Convert MiMo mono PCM16LE from 24 to 16 kHz.
bool tts_decode(const uint8_t *data, size_t size, tts_sink_t sink, void *context);
/// 返回语句的 UTF-8 字节数，拒绝非法编码。/ Return the UTF-8 byte count for a phrase, rejecting malformed text.
size_t tts_phrase(const char *text, size_t size);

/// 跨页只补齐本句，返回下一页所需字节数。/ Take only the continuation through the next sentence end.
size_t tts_continuation(const char *tail,size_t bytes,const char *next,size_t available);
/// 已通过 UTF-8 校验的片段是否以断句符结尾。/ Test a validated phrase for a final pause.
bool tts_sentence_complete(const char *text,size_t bytes);
