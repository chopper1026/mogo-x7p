/*
 * 中文：听书独立播放器页、听书防误触待机页与正文侧边悬浮球的纯绘制与命中几何。
 * English: Paint-only rendering and hit-testing geometry for the TTS player, standby lock and reader floating tab.
 *
 * 冻结：本模块只做纯绘制和坐标命中，不访问存储、网络、电源或修改设置。
 * Frozen: Paint and geometry only; never access storage, networking, power or settings.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "display/canvas.h"
#include "services/tts.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    READER_TTS_TIMER_OFF = 0,
    READER_TTS_TIMER_15M,
    READER_TTS_TIMER_30M,
    READER_TTS_TIMER_60M,
    READER_TTS_TIMER_CHAPTER,
    READER_TTS_TIMER_COUNT
} reader_tts_timer_t;

typedef enum {
    READER_TTS_SHEET_NONE = 0,
    READER_TTS_SHEET_VOICE,
    READER_TTS_SHEET_SPEED,
    READER_TTS_SHEET_TIMER,
} reader_tts_sheet_t;

typedef struct {
    const char *book_title;
    const char *chapter_title;
    const uint8_t *cover_gray;  ///< 8-bit 灰阶书籍封面像素，可为空 / Optional 8-bit grayscale cover buffer
    int cover_w;
    int cover_h;
    uint8_t contrast;           ///< 系统对比度（用于封面渲染） / System contrast for cover rendering
    unsigned page_num;          ///< 1-based 当前页码 / 1-based current page
    unsigned page_count;        ///< 当前章总页数，续排中为零 / Total pages, zero while pending
    unsigned progress_pct;      ///< 全书进度百分比 0..100 / Book progress percent
    tts_state_t state;
    bool busy;
    bool paused;
    unsigned voice_index;
    unsigned volume_pct;
    unsigned speed_pct;
    const char *voice_label;
    const char *speed_label;
    reader_tts_timer_t timer_mode;
    int timer_remaining_min;    ///< 定时剩余分钟，无倒计时为 0 / Remaining minutes when timed
    reader_tts_sheet_t subsheet;
    bool key_configured;
    const char *key_masked;
} reader_tts_view_t;

typedef enum {
    READER_TTS_HIT_NONE = 0,
    READER_TTS_HIT_BACK,
    READER_TTS_HIT_PREV_PAGE,
    READER_TTS_HIT_PLAY_PAUSE,
    READER_TTS_HIT_NEXT_PAGE,
    READER_TTS_HIT_VOL_DOWN,
    READER_TTS_HIT_VOL_UP,
    READER_TTS_HIT_VOL_SET,
    READER_TTS_HIT_OPEN_VOICE,
    READER_TTS_HIT_OPEN_SPEED,
    READER_TTS_HIT_OPEN_TIMER,
    READER_TTS_HIT_OPEN_KEY,
    READER_TTS_HIT_CLOSE_TTS,
    READER_TTS_HIT_SELECT_VOICE,
    READER_TTS_HIT_SELECT_SPEED,
    READER_TTS_HIT_SELECT_TIMER,
    READER_TTS_HIT_CLOSE_SHEET,
} reader_tts_hit_t;

typedef enum {
    READER_TTS_FLOAT_MISS = 0,
    READER_TTS_FLOAT_TOGGLE,
    READER_TTS_FLOAT_PLAY_PAUSE,
    READER_TTS_FLOAT_PLAYER,
    READER_TTS_FLOAT_CLOSE,
    READER_TTS_FLOAT_OUTSIDE,
} reader_tts_float_hit_t;

/// 状态中文文案。/ Localized human-readable TTS status string.
const char *reader_tts_status_text(tts_state_t state, bool paused);
/// 定时档位短标签。/ Short label for a sleep-timer option.
const char *reader_tts_timer_label(reader_tts_timer_t mode);

/// 绘制独立听书播放器页（684x1216 固定竖屏，方案 A 极简留白）。/ Render the portrait TTS player.
void reader_tts_draw_player(mogo_canvas_t *fb, const reader_tts_view_t *v);
/// 仅重绘播放器顶部状态文字（供无闪烁 GL16 局刷）。/ Repaint only the top status text for flash-free GL16 partial refresh.
void reader_tts_draw_player_status(mogo_canvas_t *fb, const reader_tts_view_t *v);
/// 播放器顶部状态文字局刷矩形。/ Bounding rect for local refresh of the top status text.
mogo_rect_t reader_tts_player_status_rect(void);
/// 仅重绘播放器中央播放/暂停圆钮（供无闪烁 GL16 局刷）。/ Repaint only the center play/pause button for flash-free GL16 partial refresh.
void reader_tts_draw_player_play_btn(mogo_canvas_t *fb, bool playing_visual);
/// 播放器中央播放/暂停圆钮局刷矩形。/ Bounding rect for local refresh of the center play/pause button.
mogo_rect_t reader_tts_player_play_rect(void);
/// 仅重绘播放器居中音量条（供 GL16 局部刷新）。/ Repaint only the centered volume bar for GL16 local refresh.
void reader_tts_draw_player_volume(mogo_canvas_t *fb, unsigned volume_pct);
/// 播放器音量行局刷矩形。/ Bounding rect for local refresh of the volume strip.
mogo_rect_t reader_tts_player_volume_rect(void);
/// 播放器点击命中测试。/ Hit-test a tap on the TTS player page.
reader_tts_hit_t reader_tts_player_hit(const reader_tts_view_t *v, int x, int y, int *arg);

/// 绘制听书防误触待机页（684x1216 固定竖屏）。/ Render the minimalist touch-locked TTS standby screen.
void reader_tts_draw_standby(mogo_canvas_t *fb, const reader_tts_view_t *v);

/// 侧边贴边小浮标矩形（适配四方向旋转后的 screen_w x screen_h）。
/// Docked edge tab rect for the rotated reader dimensions.
mogo_rect_t reader_tts_float_tab_rect(int screen_w, int screen_h);
/// 展开态紧凑操作胶囊矩形。/ Expanded compact action capsule rect.
mogo_rect_t reader_tts_float_capsule_rect(int screen_w, int screen_h);
/// 在正文帧缓冲上叠加绘制侧边悬浮球或展开胶囊（兼容日间/夜间反色）。
/// Composite the docked tab or expanded capsule over the reader body (day/night aware).
void reader_tts_draw_float(mogo_canvas_t *fb, int screen_w, int screen_h,
                           bool expanded, bool night, tts_state_t state, bool busy, bool paused);
/// 侧边悬浮球点击命中测试。/ Hit-test a tap against the floating tab or expanded capsule.
reader_tts_float_hit_t reader_tts_float_hit(int screen_w, int screen_h, bool expanded, int x, int y);

typedef struct {
    bool sd,wifi,failed,ready,configured;
    const char *url,*ssid,*masked,*notice;
} tts_setup_view_t;
void tts_setup_draw(mogo_canvas_t *fb,const tts_setup_view_t *view);
int tts_setup_hit(int x,int y,bool configured);
const char *tts_verify_result_text(int code);

#ifdef __cplusplus
}
#endif
