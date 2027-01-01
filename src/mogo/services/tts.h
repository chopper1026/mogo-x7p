#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef enum {
    TTS_IDLE, TTS_WAIT_WIFI, TTS_LOADING, TTS_PLAYING, TTS_STOPPING, TTS_DONE, TTS_PAUSED,
    TTS_BAD_TEXT, TTS_WIFI_ERROR, TTS_SOURCE_ERROR, TTS_AUDIO_ERROR, TTS_NO_MEMORY,
    TTS_KEY_ERROR, TTS_LIMIT_ERROR, TTS_TIMEOUT,
    TTS_AMP_ERROR, TTS_UART_ERROR, TTS_MODE_TIMEOUT, TTS_I2S_ERROR,
    TTS_WRITE_TIMEOUT, TTS_WRITE_ERROR, TTS_AUDIO_NO_MEMORY
} tts_state_t;

/// 初始化已保存的音色与音量偏好。/ Seed persisted voice and volume defaults.
void tts_set_defaults(unsigned voice_index, unsigned volume_pct);
/// 选择的音色在下一次朗读时生效。/ Voice selection applies to the next reading.
size_t tts_voice_count(void);
const char *tts_voice_label(size_t index);
unsigned tts_voice(void);
void tts_select_voice(unsigned index);
/// 每次增减 10 个百分点，播放中也可调节。/ Adjust in ten-point steps, including during playback.
void tts_adjust_volume(bool increase);
/// 直接设置外放音量（0..100，按 10 步进对齐）。/ Set speaker volume directly (0..100, snapped to 10-point steps).
void tts_set_volume(unsigned volume_pct);
unsigned tts_volume(void);
/// 朗读倍速档位（0.8×..2.0×），播放中可实时切换且不变调。/ Playback speed presets (0.8x..2.0x), adjustable live without pitch shift.
size_t tts_speed_count(void);
unsigned tts_speed_value(size_t index);
const char *tts_speed_label(size_t index);
const char *tts_speed_current_label(void);
unsigned tts_speed(void);
void tts_set_speed(unsigned speed_pct);
/// 判断页面或片段经净化后是否含可朗读文字。/ Return whether a page or slice retains speakable text after sanitization.
bool tts_text_speakable(const char *text, size_t length);
tts_state_t tts_state(void);
bool tts_busy(void);
/// 从可见页开头开始，排版对象只在主任务访问。/ Start at the visible page. Layout stays on the UI task.
void tts_start(const char *text, size_t length);
/// 从可见页内指定字节偏移处续播（句级断点）。/ Resume at a byte offset within the visible page.
void tts_start_at(const char *text, size_t length, size_t offset);
/// 单路轻量试播验证（固定短句），用于配置密钥后检验可用性。/ Single-lane probe clip to verify a saved key.
void tts_start_verify(void);
/// 返回当前可见页正在朗读或刚暂停句的页内字节偏移。/ Byte offset of the current/paused phrase on the visible page.
size_t tts_resume_offset(void);
/// 开始及翻页后各调用一次，无可预读页传 NULL,0。/ Offer once after start and each turn, NULL,0 if unavailable.
void tts_prefetch_page(const char *text,size_t length);
/// Offer the next chapter separately, even when the current page ends mid-sentence.
bool tts_prefetch_chapter(const char *text,size_t length);
/// 在主任务重排后核对已交付的正文与预读页。/ Validate supplied text after UI-thread reflow.
bool tts_pages_match(const char *text,size_t length,const char *next,size_t next_length);
bool tts_turn_due(void);
// Validate the destination preview before the display finishes. Does not
// move the visible cursor or release the previous text slot.
bool tts_confirm_preview(const char *text,size_t length);
void tts_page_advanced(const char *text,size_t length);
void tts_finish_book(void);
/// 暂停并释放无线与外放资源，保留当前句偏移供继续。/ Pause playback, release radio/speaker and retain the phrase offset.
void tts_pause(void);
/// 立即请求静音和取消后续请求，结束为 IDLE。/ Request mute and cancellation of subsequent requests, ending in IDLE.
void tts_stop(void);
/// 在空闲态清除历史完成/暂停/错误状态回到 IDLE。/ Reset a non-busy terminal state back to IDLE.
void tts_clear_state(void);
