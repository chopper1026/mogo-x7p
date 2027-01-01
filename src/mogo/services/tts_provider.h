#pragma once
#include "tts_audio.h"

// 行首留一帧存放未解码尾部。解析后 cJSON 持有独立字符串，PCM 可复用整片空间。
// Keep one frame before the line for carry. cJSON owns the parsed strings so PCM can reuse the array.
enum { TTS_CARRY_BYTES=2*TTS_FRAME, TTS_LINE_BYTES=128*1024+1 };
typedef struct {
    uint8_t workspace[TTS_CARRY_BYTES+TTS_LINE_BYTES];
    _Alignas(4) char rx[4096];
} tts_stream_buffer_t;

typedef struct {
    uint8_t *data;   ///< 调用方提供的 PCM 缓冲 / Caller-owned PCM buffer
    size_t capacity; ///< 字节上限 / Byte limit
    size_t size;     ///< 成功时写入字节数 / Bytes on success
    tts_stream_buffer_t *stream;
    tts_sink_t sink;  ///< 流式送样，留空时保留完整音频 / Emit PCM incrementally or retain the full clip if unset.
    void *context;
} tts_clip_t;

typedef enum {
    TTS_FETCH_OK,     ///< 完整音频 / Complete clip
    TTS_FETCH_KEY,    ///< 未配置或凭据无效 / Missing or invalid credential
    TTS_FETCH_LIMIT,  ///< 余额或限流 / Balance or rate limit
    TTS_FETCH_TIMEOUT, ///< 响应超时 / Response timeout
    TTS_FETCH_WIFI, TTS_FETCH_MEMORY,
    TTS_FETCH_FAILED  ///< 网络或响应错误 / Transport or response error
} tts_fetch_result_t;

enum { TTS_CLIP_BYTES = 1920*1024, TTS_KEY_BYTES = 256, TTS_KEY_MASK_BYTES = 32 };
/// 清洗并校验原始密钥输入（去除首尾空白及可选 Bearer 前缀）。/ Sanitize and validate a raw key input.
bool tts_key_sanitize(const char *raw, size_t raw_len, char out[TTS_KEY_BYTES]);
/// 生成脱敏密钥显示（如 sk-****abcd）。/ Format a masked key label (e.g. sk-****abcd).
bool tts_key_mask(const char *key, char out[TTS_KEY_MASK_BYTES]);
/// 检查卡上是否存在有效密钥，可选返回脱敏文本；不留明文。/ Check stored key validity and optionally return masked text.
bool tts_key_configured(char masked_out[TTS_KEY_MASK_BYTES]);
/// 删除 TF 卡上的个人密钥文件。/ Delete the stored personal key file from the SD card.
bool tts_key_delete(void);
/// 从插入的卡上读取个人密钥。/ Read the personal credential from the inserted card.
bool tts_load_key(char key[TTS_KEY_BYTES]);
/// 清理本次会话的凭据。/ Clear the session credential.
void tts_clear_key(char key[TTS_KEY_BYTES]);
/// 按用户选择合成一句。只访问小米，不重发。/ Synthesize one phrase via MiMo without replay.
tts_fetch_result_t tts_fetch(const char *key, unsigned voice, const char *text, size_t length,
                             tts_clip_t *out, bool (*cancelled)(void));
