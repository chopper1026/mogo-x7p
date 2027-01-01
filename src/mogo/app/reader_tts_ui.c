/*
 * 中文：听书独立播放器页（方案 A 极简留白 + 真实书籍封面）、听书防误触待机页与正文侧边悬浮球的纯绘制与命中实现。
 * English: Paint-only rendering and hit-testing for the minimalist TTS player with book cover, standby lock and floating tab.
 */
#include "reader_tts_ui.h"

#include <stdio.h>
#include <string.h>

#include "chart_paint.h"
#include "home_header.h"
#include "reader_input.h"
#include "../../../assets/mogo/tts_icons.inc"
#include "../../thirdparty/qrcodegen/qrcodegen.h"

enum { UI_GRAY_BLACK=0,UI_GRAY_WHITE=255,UI_GRAY_LIGHT=0x90 };
static bool ui_rect_hit(mogo_rect_t r,int x,int y) {
    return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}
static void tts_icon(mogo_canvas_t *fb,int x,int y,int px,ui_icon_t id,uint8_t color) {
    for (unsigned k=0;k<sizeof sizes/sizeof *sizes;k++) {
        if (sizes[k].id!=id || sizes[k].px!=px) continue;
        const uint8_t *mask=mogo_tts_icons+sizes[k].offset;
        for (int i=0;i<(px*px&~1);i++) {
            int a=mask[i/2]>>(i%2?0:4)&15;
            if (a==15) continue;
            int u=x-px/2+i%px,v=y-px/2+i/px;
            int bg=mogo_gray(fb,u,v);
            mogo_pixel(fb,u,v,(bg*a+(color+8)/17*(15-a)+7)/15);
        }
        return;
    }
}
static void ui_text_box(mogo_canvas_t *fb,mogo_rect_t r,int px,const char *s,enum chart_align align,bool inverse) {
    int x=align==ALIGN_CENTER?r.x+r.w/2:align==ALIGN_RIGHT?r.x+r.w:r.x;
    ui_line(fb,x,r.y+r.h/2,r.w,r.h,px,s,align,inverse?15:0,inverse?0:15);
}
static void ui_hairline(mogo_canvas_t *fb,int y,int x,int width,int color) {
    ui_fill_rect_fast((mogo_rect_t){x,y,width,1},color,fb);
}
static void epd_fill_circle(int x,int y,int r,int color,mogo_canvas_t *fb) {
    ui_fill_round_rect_raw(fb,(mogo_rect_t){x-r,y-r,2*r,2*r},r,color);
}
static void epd_draw_circle(int x,int y,int r,int color,mogo_canvas_t *fb) {
    ui_draw_round_rect_raw(fb,(mogo_rect_t){x-r,y-r,2*r,2*r},r,color);
}

const char *reader_tts_status_text(tts_state_t state, bool paused) {
    if (paused && state != TTS_PLAYING && state != TTS_LOADING && state != TTS_WAIT_WIFI)
        return "已暂停";
    switch (state) {
        case TTS_IDLE: return "准备就绪";
        case TTS_WAIT_WIFI: return "正在连接 Wi-Fi…";
        case TTS_LOADING: return "正在合成语音…";
        case TTS_PLAYING: return "正在朗读";
        case TTS_STOPPING: return "正在停止…";
        case TTS_DONE: return "已读到书末";
        case TTS_PAUSED: return "已暂停";
        case TTS_BAD_TEXT: return "本页没有可朗读的文字";
        case TTS_WIFI_ERROR: return "请检查 Wi-Fi 连接和系统时间";
        case TTS_SOURCE_ERROR: return "小米语音服务暂不可用";
        case TTS_AUDIO_ERROR: return "音频播放失败";
        case TTS_NO_MEMORY: return "可用内存不足";
        case TTS_KEY_ERROR: return "小米密钥无效，请点下方「密钥」";
        case TTS_LIMIT_ERROR: return "小米限流或账户额度不足";
        case TTS_TIMEOUT: return "小米响应超时，请稍后重试";
        case TTS_AMP_ERROR: return "外放功放控制失败";
        case TTS_UART_ERROR: return "外放控制串口异常";
        case TTS_MODE_TIMEOUT: return "外放芯片响应超时";
        case TTS_I2S_ERROR: return "音频通道初始化失败";
        case TTS_WRITE_TIMEOUT: return "音频写入超时";
        case TTS_WRITE_ERROR: return "音频写入失败";
        case TTS_AUDIO_NO_MEMORY: return "外放驱动内存不足";
        default: return "听书状态异常";
    }
}

const char *reader_tts_timer_label(reader_tts_timer_t mode) {
    switch (mode) {
        case READER_TTS_TIMER_15M: return "15 分钟";
        case READER_TTS_TIMER_30M: return "30 分钟";
        case READER_TTS_TIMER_60M: return "60 分钟";
        case READER_TTS_TIMER_CHAPTER: return "读完本章";
        default: return "关闭";
    }
}

/* ---- 方案 A 几何定义（684x1216 绝对居中对称） / Plan A layout geometry ---- */

static mogo_rect_t r_back(void) { return (mogo_rect_t){20, 74, 88, 74}; }
static mogo_rect_t r_cover(void) { return (mogo_rect_t){186, 174, 312, 426}; }

static mogo_rect_t r_prev(void) { return (mogo_rect_t){116, 844, 108, 108}; }
static mogo_rect_t r_play(void) { return (mogo_rect_t){282, 838, 120, 120}; }
static mogo_rect_t r_next(void) { return (mogo_rect_t){460, 844, 108, 108}; }
mogo_rect_t reader_tts_player_status_rect(void) { return (mogo_rect_t){104, 82, 476, 58}; }
mogo_rect_t reader_tts_player_play_rect(void) { return (mogo_rect_t){280, 836, 124, 124}; }

// 音量区完全水平居中对称（去掉右侧百分比数字）：
// 左图标区 [48..116]，中滑条 [126..558]（距左右屏边均为 126px），右图标区 [568..636]。
// Perfectly centered volume bar without percentage readout:
// Left icon [48..116], track [126..558] (126px inset on both sides), right icon [568..636].
static mogo_rect_t r_vol_down(void) { return (mogo_rect_t){48, 984, 68, 68}; }
static mogo_rect_t r_vol_track(void) { return (mogo_rect_t){126, 1012, 432, 12}; }
static mogo_rect_t r_vol_track_hit(void) { return (mogo_rect_t){120, 984, 444, 68}; }
static mogo_rect_t r_vol_up(void) { return (mogo_rect_t){568, 984, 68, 68}; }
mogo_rect_t reader_tts_player_volume_rect(void) { return (mogo_rect_t){36, 980, 612, 76}; }

static mogo_rect_t r_bottom_tab(int idx) {
    // 底部 5 项极简无框图标行：音色 / 倍速 / 定时 / 密钥 / 关闭。
    // Five borderless bottom utility items: Voice / Speed / Timer / Key / Close.
    const int x0 = 32, w = 620 / 5;
    return (mogo_rect_t){x0 + idx * w, 1080, w, 106};
}

enum { VOICE_SHEET_TOP = 548, SPEED_SHEET_TOP = 708, TIMER_SHEET_TOP = 604 };
static int subsheet_top(reader_tts_sheet_t sheet) {
    if (sheet == READER_TTS_SHEET_VOICE) return VOICE_SHEET_TOP;
    if (sheet == READER_TTS_SHEET_SPEED) return SPEED_SHEET_TOP;
    return TIMER_SHEET_TOP;
}
static mogo_rect_t r_sheet_close(int top) { return (mogo_rect_t){584, top + 34, 60, 60}; }
static mogo_rect_t r_voice_cell(unsigned idx) {
    if (idx < 4) return (mogo_rect_t){44 + (int)idx * 152, VOICE_SHEET_TOP + 168, 140, 76};
    if (idx < 8) return (mogo_rect_t){44 + (int)(idx - 4) * 152, VOICE_SHEET_TOP + 306, 140, 76};
    return (mogo_rect_t){44, VOICE_SHEET_TOP + 444, 596, 76};
}
static mogo_rect_t r_speed_cell(unsigned idx) {
    const int col = (int)(idx % 3u);
    const int row = (int)(idx / 3u);
    return (mogo_rect_t){44 + col * 204, SPEED_SHEET_TOP + 132 + row * 108, 188, 84};
}
static mogo_rect_t r_timer_row(int idx) {
    return (mogo_rect_t){44, TIMER_SHEET_TOP + 112 + idx * 94, 596, 94};
}

/* ---- 真实书籍封面绘制 / Real book cover painting ---- */

static void draw_book_cover(mogo_canvas_t *fb, mogo_rect_t box, const reader_tts_view_t *v) {
    // 柔和纸张双层投影。/ Subtle drop shadow for physical book feel.
    ui_fill_round_rect_raw(fb, (mogo_rect_t){box.x + 10, box.y + 12, box.w, box.h}, 14, 0xd8);
    ui_fill_round_rect_raw(fb, (mogo_rect_t){box.x + 5, box.y + 6, box.w, box.h}, 14, 0xc0);
    ui_fill_rect_fast(box, UI_GRAY_WHITE, fb);

    if (v && v->cover_gray && v->cover_w > 0 && v->cover_h > 0) {
        static const uint8_t dither[16]={0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
        for (int y=0;y<box.h;y++) for (int x=0;x<box.w;x++) {
            int gray=v->cover_gray[(y*v->cover_h/box.h)*v->cover_w+x*v->cover_w/box.w];
            gray=128+(gray-128)*(v->contrast?v->contrast:100)/100;
            if (gray<0) gray=0;
            if (gray>255) gray=255;
            mogo_pixel(fb,box.x+x,box.y+y,(gray+dither[(y&3)*4+(x&3)])/17);
        }
        // 细边描框让浅色封面边缘仍然利落。/ Crisp 1px border keeps bright covers well-defined.
        ui_draw_round_rect_raw(fb, box, 2, 0x60);
        return;
    }

    // 无封面时的极简书刊排印回落（不再画旧的声波占位图）。
    // Minimal typographic fallback when no cover bitmap is available.
    ui_fill_round_rect_raw(fb, box, 12, 0xf0);
    ui_draw_round_rect_raw(fb, box, 12, UI_GRAY_BLACK);
    ui_fill_rect_fast((mogo_rect_t){box.x + 24, box.y + 16, 2, box.h - 32}, 0xa0, fb);
    ui_text_box(fb, (mogo_rect_t){box.x + 36, box.y + box.h / 2 - 64, box.w - 54, 128}, 28,
                v && v->book_title && v->book_title[0] ? v->book_title : "当前图书",
                ALIGN_CENTER, false);
    ui_fill_rect_fast((mogo_rect_t){box.x + box.w / 2 - 24, box.y + box.h - 76, 48, 2}, UI_GRAY_BLACK, fb);
}

/* ---- 局部可刷组件：状态文字、中央圆钮与居中音量条 / Partial-refreshable player parts ---- */

void reader_tts_draw_player_status(mogo_canvas_t *fb, const reader_tts_view_t *v) {
    if (!v) return;
    ui_fill_rect_fast(reader_tts_player_status_rect(), UI_GRAY_WHITE, fb);
    const char *st = reader_tts_status_text(v->state, v->paused);
    ui_text_box(fb, (mogo_rect_t){108, 86, 468, 52}, 22, st, ALIGN_CENTER, false);
}

void reader_tts_draw_player_play_btn(mogo_canvas_t *fb, bool playing_visual) {
    mogo_rect_t rpl = r_play();
    const int cx = rpl.x + rpl.w / 2;
    const int cy = rpl.y + rpl.h / 2;
    ui_fill_rect_fast(reader_tts_player_play_rect(), UI_GRAY_WHITE, fb);
    // 用整圆与奇数尺寸 4bpp 抗锯齿掩模严格同心对齐，消除任何像素偏心。
    // Exact concentric alignment with epd_fill_circle + odd-sized 4bpp icon mask avoids off-center drift.
    epd_fill_circle(cx, cy, 58, UI_GRAY_BLACK, fb);
    tts_icon(fb, cx, cy, 61, playing_visual ? UI_ICON_MOGO_PAUSE : UI_ICON_MOGO_PLAY, UI_GRAY_WHITE);
}

void reader_tts_draw_player_volume(mogo_canvas_t *fb, unsigned volume_pct) {
    if (volume_pct > 100) volume_pct = 100;
    mogo_rect_t area = reader_tts_player_volume_rect();
    ui_fill_rect_fast(area, UI_GRAY_WHITE, fb);

    mogo_rect_t dl = r_vol_down();
    mogo_rect_t dr = r_vol_up();
    tts_icon(fb, dl.x + dl.w / 2, dl.y + dl.h / 2, 36, UI_ICON_MOGO_VOLUME_LOW,
                 volume_pct == 0 ? UI_GRAY_LIGHT : UI_GRAY_BLACK);
    tts_icon(fb, dr.x + dr.w / 2, dr.y + dr.h / 2, 36, UI_ICON_MOGO_VOLUME_HIGH,
                 volume_pct >= 100 ? UI_GRAY_LIGHT : UI_GRAY_BLACK);

    mogo_rect_t bar = r_vol_track();
    ui_fill_round_rect_raw(fb, bar, 6, UI_GRAY_LIGHT);
    int fw = (int)(volume_pct * (unsigned)bar.w / 100u);
    if (fw > bar.w) fw = bar.w;
    if (fw > 0) {
        int draw_w = fw < 10 ? 10 : fw;
        ui_fill_round_rect_raw(fb, (mogo_rect_t){bar.x, bar.y, draw_w, bar.h}, 6, UI_GRAY_BLACK);
    }
    // 滑块圆点：直观指示音量档位，且整体左右严格居中。
    // Circular thumb gives clear level feedback while keeping the bar centered.
    int kx = bar.x + fw;
    if (kx < bar.x + 10) kx = bar.x + 10;
    if (kx > bar.x + bar.w - 10) kx = bar.x + bar.w - 10;
    const int ky = bar.y + bar.h / 2;
    epd_fill_circle(kx, ky, 11, UI_GRAY_BLACK, fb);
    epd_fill_circle(kx, ky, 4, UI_GRAY_WHITE, fb);
}

static void draw_subsheet(mogo_canvas_t *fb, const reader_tts_view_t *v) {
    if (v->subsheet == READER_TTS_SHEET_NONE) return;
    const int top = subsheet_top(v->subsheet);
    // 底部弹出圆角白卡 + 顶部极简拖动条 + 右上圆形关闭钮。
    // Rounded bottom sheet with top grabber handle and circular close button.
    ui_fill_round_rect_raw(fb, (mogo_rect_t){0, top, MOGO_WIDTH, MOGO_HEIGHT - top + 28}, 28, UI_GRAY_WHITE);
    ui_draw_round_rect_raw(fb, (mogo_rect_t){0, top, MOGO_WIDTH, MOGO_HEIGHT - top + 28}, 28, 0x70);
    ui_fill_round_rect_raw(fb, (mogo_rect_t){(MOGO_WIDTH - 76) / 2, top + 16, 76, 6}, 3, 0xc0);

    const char *title = v->subsheet == READER_TTS_SHEET_VOICE ? "选择音色" :
                        v->subsheet == READER_TTS_SHEET_SPEED ? "朗读倍速" : "定时关闭";
    ui_text_box(fb, (mogo_rect_t){44, top + 36, 480, 56}, 30, title, ALIGN_LEFT, false);
    mogo_rect_t close_r = r_sheet_close(top);
    const int ccx = close_r.x + close_r.w / 2;
    const int ccy = close_r.y + close_r.h / 2;
    epd_fill_circle(ccx, ccy, 27, 0xe4, fb);
    tts_icon(fb, ccx, ccy, 31, UI_ICON_MOGO_CLOSE, UI_GRAY_BLACK);

    if (v->subsheet == READER_TTS_SHEET_VOICE) {
        ui_text_box(fb, (mogo_rect_t){44, top + 124, 596, 34}, 20, "中文人声", ALIGN_LEFT, false);
        ui_text_box(fb, (mogo_rect_t){44, top + 262, 596, 34}, 20, "英文人声", ALIGN_LEFT, false);
        ui_text_box(fb, (mogo_rect_t){44, top + 400, 596, 34}, 20, "系统默认", ALIGN_LEFT, false);
        const size_t n = tts_voice_count();
        for (unsigned i = 0; i < n; ++i) {
            mogo_rect_t box = r_voice_cell(i);
            const bool selected = v->voice_index == i;
            ui_fill_round_rect_raw(fb, box, 18, selected ? UI_GRAY_BLACK : 0xee);
            if (i == 8) {
                ui_text_box(fb, (mogo_rect_t){box.x + 26, box.y + 8, 280, box.h - 16},
                            25, "默认音色", ALIGN_LEFT, selected);
                ui_text_box(fb, (mogo_rect_t){box.x + box.w - 250, box.y + 8, 224, box.h - 16},
                            20, "mimo_default", ALIGN_RIGHT, selected);
            } else {
                ui_text_box(fb, box, 25, tts_voice_label(i), ALIGN_CENTER, selected);
            }
        }
        ui_text_box(fb, (mogo_rect_t){44, top + 544, 596, 36}, 19,
                    "切换后将从当前句无缝续播", ALIGN_CENTER, false);
    } else if (v->subsheet == READER_TTS_SHEET_SPEED) {
        const size_t n = tts_speed_count();
        const unsigned cur_speed = v->speed_pct ? v->speed_pct : 100u;
        for (unsigned i = 0; i < n; ++i) {
            mogo_rect_t box = r_speed_cell(i);
            const bool selected = cur_speed == tts_speed_value(i);
            ui_fill_round_rect_raw(fb, box, 18, selected ? UI_GRAY_BLACK : 0xee);
            ui_text_box(fb, box, 28, tts_speed_label(i), ALIGN_CENTER, selected);
        }
        ui_text_box(fb, (mogo_rect_t){44, top + 368, 596, 36}, 19,
                    "切换后实时生效，不中断当前朗读", ALIGN_CENTER, false);
    } else if (v->subsheet == READER_TTS_SHEET_TIMER) {
        for (int i = 0; i < READER_TTS_TIMER_COUNT; ++i) {
            mogo_rect_t row = r_timer_row(i);
            const bool selected = (int)v->timer_mode == i;
            if (i > 0) ui_hairline(fb, row.y, row.x, row.w, 0xd8);
            char sub[48] = {0};
            if (selected && i >= READER_TTS_TIMER_15M && i <= READER_TTS_TIMER_60M && v->timer_remaining_min > 0)
                snprintf(sub, sizeof(sub), ("约剩 %d 分钟"), v->timer_remaining_min);
            else if (selected && i == READER_TTS_TIMER_CHAPTER)
                snprintf(sub, sizeof(sub), "%s", ("当前章节结束后暂停"));
            if (sub[0]) {
                ui_text_box(fb, (mogo_rect_t){row.x + 4, row.y + 12, row.w - 80, 42},
                            27, reader_tts_timer_label((reader_tts_timer_t)i), ALIGN_LEFT, false);
                ui_text_box(fb, (mogo_rect_t){row.x + 4, row.y + 52, row.w - 80, 30},
                            19, sub, ALIGN_LEFT, false);
            } else {
                ui_text_box(fb, (mogo_rect_t){row.x + 4, row.y + 16, row.w - 80, row.h - 32},
                            27, reader_tts_timer_label((reader_tts_timer_t)i), ALIGN_LEFT, false);
            }
            if (selected) tts_icon(fb, row.x + row.w - 26, row.y + row.h / 2, 36, UI_ICON_CHECK, UI_GRAY_BLACK);
        }
    }
}

/* ---- 方案 A 独立听书播放器页 / Plan A minimalist player ---- */

void reader_tts_draw_player(mogo_canvas_t *fb, const reader_tts_view_t *v) {
    if (!v) return;
    mogo_fill(fb,(mogo_rect_t){0,0,MOGO_WIDTH,MOGO_HEIGHT},15);


    // 极简顶栏：仅左上返回箭头 + 居中状态细字，右上完全留白。
    page_back_icon(fb);
    reader_tts_draw_player_status(fb, v);

    // 居中大尺寸真实书籍封面。
    draw_book_cover(fb, r_cover(), v);

    // 书名与章节副标。
    ui_text_box(fb, (mogo_rect_t){48, 632, 588, 48}, 30,
                v->book_title && v->book_title[0] ? v->book_title : "正在阅读", ALIGN_CENTER, false);
    char sub[160];
    const char *voice_name = v->voice_label ? v->voice_label : "茉莉";
    if (v->chapter_title && v->chapter_title[0])
        snprintf(sub, sizeof(sub), "%s · %s", v->chapter_title, voice_name);
    else
        snprintf(sub, sizeof(sub), "%s", voice_name);
    ui_text_box(fb, (mogo_rect_t){48, 684, 588, 36}, 21, sub, ALIGN_CENTER, false);

    // 极细进度条与左右页码/百分比。
    mogo_rect_t pbar = {56, 754, 572, 6};
    ui_fill_round_rect_raw(fb, pbar, 3, 0xd4);
    if (v->progress_pct > 0) {
        int pw = (int)(v->progress_pct * (unsigned)pbar.w / 100u);
        if (pw > pbar.w) pw = pbar.w;
        if (pw < 8) pw = 8;
        ui_fill_round_rect_raw(fb, (mogo_rect_t){pbar.x, pbar.y, pw, pbar.h}, 3, UI_GRAY_BLACK);
    }
    char left_pg[48], right_info[64];
    if (v->page_count)
        snprintf(left_pg, sizeof(left_pg), ("第 %u / %u 页"), v->page_num ? v->page_num : 1u, v->page_count);
    else snprintf(left_pg, sizeof(left_pg), "%u/--", v->page_num ? v->page_num : 1u);
    if (v->timer_mode == READER_TTS_TIMER_CHAPTER)
        snprintf(right_info, sizeof(right_info), ("本章末停 · %u%%"), v->progress_pct);
    else if (v->timer_mode != READER_TTS_TIMER_OFF && v->timer_remaining_min > 0)
        snprintf(right_info, sizeof(right_info), ("%d分后停 · %u%%"), v->timer_remaining_min, v->progress_pct);
    else
        snprintf(right_info, sizeof(right_info), "%u%%", v->progress_pct);
    ui_text_box(fb, (mogo_rect_t){56, 770, 286, 32}, 19, left_pg, ALIGN_LEFT, false);
    ui_text_box(fb, (mogo_rect_t){342, 770, 286, 32}, 19, right_info, ALIGN_RIGHT, false);

    // 居中三键主控（统一 72x72 4bpp 抗锯齿图标，中央纯黑整圆严格同心对齐）。
    mogo_rect_t rp = r_prev(), rn = r_next();
    tts_icon(fb, rp.x + rp.w / 2, rp.y + rp.h / 2, 48, UI_ICON_MOGO_SKIP_BACK, UI_GRAY_BLACK);
    const bool playing_visual = !v->paused && v->busy && v->state != TTS_STOPPING;
    reader_tts_draw_player_play_btn(fb, playing_visual);
    tts_icon(fb, rn.x + rn.w / 2, rn.y + rn.h / 2, 48, UI_ICON_MOGO_SKIP_FORWARD, UI_GRAY_BLACK);

    // 居中对称音量条（无百分比数字）。
    reader_tts_draw_player_volume(fb, v->volume_pct);

    // 底部极简去边框 5 图标工具行：音色 / 倍速 / 定时 / 密钥 / 关闭。
    ui_hairline(fb, 1072, 48, 588, 0xd0);
    char timer_lbl[24];
    if (v->timer_mode == READER_TTS_TIMER_CHAPTER) snprintf(timer_lbl, sizeof(timer_lbl), "%s", ("本章末"));
    else if (v->timer_mode != READER_TTS_TIMER_OFF && v->timer_remaining_min > 0)
        snprintf(timer_lbl, sizeof(timer_lbl), ("%d分"), v->timer_remaining_min);
    else snprintf(timer_lbl, sizeof(timer_lbl), "%s", ("定时"));
    const char *speed_text = v->speed_label && v->speed_label[0] ? v->speed_label : "1.0×";

    const char *labels[5] = {
        voice_name,
        "倍速",
        timer_lbl,
        v->key_configured ? "密钥" : "配置密钥",
        "关闭",
    };
    const ui_icon_t tab_icons[5] = {
        UI_ICON_MOGO_MIC,
        UI_ICON_MOGO_MIC,
        UI_ICON_TIMER,
        UI_ICON_MOGO_KEY,
        UI_ICON_POWER,
    };
    const bool key_alert = !v->key_configured || v->state == TTS_KEY_ERROR || v->state == TTS_LIMIT_ERROR;
    for (int i = 0; i < 5; ++i) {
        mogo_rect_t cell = r_bottom_tab(i);
        const int icx = cell.x + cell.w / 2;
        const int icy = cell.y + 32;
        if (i == 1) {
            ui_text_box(fb, (mogo_rect_t){cell.x + 2, cell.y + 12, cell.w - 4, 42},
                        26, speed_text, ALIGN_CENTER, false);
        } else {
            tts_icon(fb, icx, icy, 40, tab_icons[i], UI_GRAY_BLACK);
            if (i == 3 && key_alert) epd_fill_circle(icx + 20, icy - 14, 5, UI_GRAY_BLACK, fb);
        }
        ui_text_box(fb, (mogo_rect_t){cell.x + 2, cell.y + 62, cell.w - 4, 34}, 20, labels[i], ALIGN_CENTER, false);
    }

    draw_subsheet(fb, v);
}

reader_tts_hit_t reader_tts_player_hit(const reader_tts_view_t *v, int x, int y, int *arg) {
    if (arg) *arg = 0;
    if (!v) return READER_TTS_HIT_NONE;
    if (v->subsheet != READER_TTS_SHEET_NONE) {
        const int top = subsheet_top(v->subsheet);
        if (y < top || ui_rect_hit(r_sheet_close(top), x, y)) return READER_TTS_HIT_CLOSE_SHEET;
        if (v->subsheet == READER_TTS_SHEET_VOICE) {
            for (unsigned i = 0; i < tts_voice_count(); ++i) {
                if (ui_rect_hit(r_voice_cell(i), x, y)) {
                    if (arg) *arg = (int)i;
                    return READER_TTS_HIT_SELECT_VOICE;
                }
            }
        } else if (v->subsheet == READER_TTS_SHEET_SPEED) {
            for (unsigned i = 0; i < tts_speed_count(); ++i) {
                if (ui_rect_hit(r_speed_cell(i), x, y)) {
                    if (arg) *arg = (int)tts_speed_value(i);
                    return READER_TTS_HIT_SELECT_SPEED;
                }
            }
        } else if (v->subsheet == READER_TTS_SHEET_TIMER) {
            for (int i = 0; i < READER_TTS_TIMER_COUNT; ++i) {
                if (ui_rect_hit(r_timer_row(i), x, y)) {
                    if (arg) *arg = i;
                    return READER_TTS_HIT_SELECT_TIMER;
                }
            }
        }
        return READER_TTS_HIT_NONE;
    }
    if (ui_rect_hit(r_back(), x, y)) return READER_TTS_HIT_BACK;
    if (ui_rect_hit(r_prev(), x, y)) return READER_TTS_HIT_PREV_PAGE;
    if (ui_rect_hit(r_play(), x, y)) return READER_TTS_HIT_PLAY_PAUSE;
    if (ui_rect_hit(r_next(), x, y)) return READER_TTS_HIT_NEXT_PAGE;
    if (ui_rect_hit(r_vol_down(), x, y)) return READER_TTS_HIT_VOL_DOWN;
    if (ui_rect_hit(r_vol_up(), x, y)) return READER_TTS_HIT_VOL_UP;
    if (ui_rect_hit(r_vol_track_hit(), x, y)) {
        mogo_rect_t bar = r_vol_track();
        int rel = x - bar.x;
        if (rel < 0) rel = 0;
        if (rel > bar.w) rel = bar.w;
        int pct = ((rel * 10 + bar.w / 2) / bar.w) * 10;
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        if (arg) *arg = pct;
        return READER_TTS_HIT_VOL_SET;
    }
    if (ui_rect_hit(r_bottom_tab(0), x, y)) return READER_TTS_HIT_OPEN_VOICE;
    if (ui_rect_hit(r_bottom_tab(1), x, y)) return READER_TTS_HIT_OPEN_SPEED;
    if (ui_rect_hit(r_bottom_tab(2), x, y)) return READER_TTS_HIT_OPEN_TIMER;
    if (ui_rect_hit(r_bottom_tab(3), x, y)) return READER_TTS_HIT_OPEN_KEY;
    if (ui_rect_hit(r_bottom_tab(4), x, y)) return READER_TTS_HIT_CLOSE_TTS;
    return READER_TTS_HIT_NONE;
}

/* ---- 听书防误触待机画面 / Touch-locked TTS standby screen ---- */

void reader_tts_draw_standby(mogo_canvas_t *fb, const reader_tts_view_t *v) {
    mogo_fill(fb,(mogo_rect_t){0,0,MOGO_WIDTH,MOGO_HEIGHT},15);

    tts_icon(fb, MOGO_WIDTH / 2, 162, 44, UI_ICON_LOCK, UI_GRAY_BLACK);
    ui_text_box(fb, (mogo_rect_t){36, 200, 612, 46}, 28, "听书防误触待机中", ALIGN_CENTER, false);
    ui_text_box(fb, (mogo_rect_t){36, 248, 612, 34}, 20, "前光已关闭，触摸已锁定，听书继续播放", ALIGN_CENTER, false);

    draw_book_cover(fb, (mogo_rect_t){216, 316, 252, 344}, v);
    ui_text_box(fb, (mogo_rect_t){48, 686, 588, 44}, 28,
                v && v->book_title && v->book_title[0] ? v->book_title : "当前图书", ALIGN_CENTER, false);
    ui_text_box(fb, (mogo_rect_t){48, 734, 588, 36}, 20,
                v && v->chapter_title && v->chapter_title[0] ? v->chapter_title : "正在连续朗读", ALIGN_CENTER, false);

    ui_hairline(fb, 856, 84, 516, 0xc8);
    ui_text_box(fb, (mogo_rect_t){48, 886, 588, 38}, 21, "短按电源键：恢复屏幕操作", ALIGN_CENTER, false);
    ui_text_box(fb, (mogo_rect_t){48, 934, 588, 38}, 20, "侧边音量键：调节外放音量", ALIGN_CENTER, false);
    ui_text_box(fb, (mogo_rect_t){48, 980, 588, 38}, 20, "中键：暂停 / 继续 · 左 / 右键：上一页 / 下一页", ALIGN_CENTER, false);
}

/* ---- 正文跟读侧边悬浮球（贴边真半圆 + 纯图标紧凑胶囊） / Docked semicircle tab & pure-icon capsule ---- */

enum {
    FLOAT_TAB_RADIUS = 44,
    FLOAT_CAP_HEIGHT = 84,
    FLOAT_CAP_WIDTH = 252,
    FLOAT_CAP_MARGIN = 14,
};

static int float_center_y(int screen_h) {
    int cy = (screen_h * 58) / 100;
    const int min_cy = 110 + FLOAT_TAB_RADIUS;
    const int max_cy = screen_h - 110 - FLOAT_TAB_RADIUS;
    if (cy < min_cy) cy = min_cy;
    if (cy > max_cy) cy = max_cy;
    return cy;
}

mogo_rect_t reader_tts_float_tab_rect(int screen_w, int screen_h) {
    const int cy = float_center_y(screen_h);
    return (mogo_rect_t){screen_w - FLOAT_TAB_RADIUS, cy - FLOAT_TAB_RADIUS,
                     FLOAT_TAB_RADIUS, FLOAT_TAB_RADIUS * 2 + 1};
}

mogo_rect_t reader_tts_float_capsule_rect(int screen_w, int screen_h) {
    const int cy = float_center_y(screen_h);
    int x = screen_w - FLOAT_CAP_WIDTH - FLOAT_CAP_MARGIN;
    if (x < 12) x = 12;
    return (mogo_rect_t){x, cy - FLOAT_CAP_HEIGHT / 2, FLOAT_CAP_WIDTH, FLOAT_CAP_HEIGHT};
}

void reader_tts_draw_float(mogo_canvas_t *fb, int screen_w, int screen_h,
                           bool expanded, bool night, tts_state_t state, bool busy, bool paused) {
    const uint8_t bg = night ? UI_GRAY_BLACK : UI_GRAY_WHITE;
    const uint8_t fg = night ? UI_GRAY_WHITE : UI_GRAY_BLACK;
    const uint8_t sep = night ? 0x50 : 0xc8;
    const bool is_error = !busy && state >= TTS_BAD_TEXT;
    const bool is_loading = !paused && busy && (state == TTS_WAIT_WIFI || state == TTS_LOADING);
    const bool playing_visual = !paused && busy && state != TTS_STOPPING;
    const int cy = float_center_y(screen_h);

    if (!expanded) {
        // 严格以右屏边 (screen_w, cy) 为圆心的真半圆耳标，无多出折角。
        // Exact semicircle centered on the right screen edge (screen_w, cy).
        epd_fill_circle(screen_w, cy, FLOAT_TAB_RADIUS, bg, fb);
        epd_draw_circle(screen_w, cy, FLOAT_TAB_RADIUS, fg, fb);
        epd_draw_circle(screen_w, cy, FLOAT_TAB_RADIUS - 1, fg, fb);
        const int icx = screen_w - 20;
        if (is_error) {
            ui_fill_rect_fast((mogo_rect_t){icx - 2, cy - 13, 4, 16}, fg, fb);
            ui_fill_rect_fast((mogo_rect_t){icx - 2, cy + 7, 4, 5}, fg, fb);
        } else if (is_loading) {
            epd_fill_circle(icx - 9, cy, 3, fg, fb);
            epd_fill_circle(icx, cy, 3, fg, fb);
            epd_fill_circle(icx + 9, cy, 3, fg, fb);
        } else {
            tts_icon(fb, icx, cy, 29, playing_visual ? UI_ICON_MOGO_PAUSE : UI_ICON_MOGO_PLAY, fg);
        }
        return;
    }

    // 展开态纯图标极简圆角胶囊：去掉易糊小字，仅留三枚高精 4bpp 抗锯齿图标（暂停/继续、播放器、关闭）。
    // Pure-icon expanded pill: crisp 4bpp icons only (play/pause, player, close) with no tiny text.
    mogo_rect_t cap = reader_tts_float_capsule_rect(screen_w, screen_h);
    const int rad = cap.h / 2;
    ui_fill_round_rect_raw(fb, cap, rad, bg);
    ui_draw_round_rect_raw(fb, cap, rad, fg);
    ui_draw_round_rect_raw(fb, (mogo_rect_t){cap.x + 1, cap.y + 1, cap.w - 2, cap.h - 2}, rad - 1, fg);

    const int seg_w = cap.w / 3;
    for (int i = 0; i < 3; ++i) {
        const int sx = cap.x + i * seg_w;
        const int icx = sx + seg_w / 2;
        if (i > 0) ui_fill_rect_fast((mogo_rect_t){sx, cap.y + 22, 2, cap.h - 44}, sep, fb);
        if (i == 0) {
            if (is_error) {
                ui_fill_rect_fast((mogo_rect_t){icx - 2, cy - 12, 4, 15}, fg, fb);
                ui_fill_rect_fast((mogo_rect_t){icx - 2, cy + 7, 4, 5}, fg, fb);
            } else {
                tts_icon(fb, icx, cy, 35, playing_visual ? UI_ICON_MOGO_PAUSE : UI_ICON_MOGO_PLAY, fg);
            }
        } else if (i == 1) {
            tts_icon(fb, icx, cy, 36, UI_ICON_MOGO_HEADPHONES, fg);
        } else {
            tts_icon(fb, icx, cy, 35, UI_ICON_POWER, fg);
        }
    }
}

reader_tts_float_hit_t reader_tts_float_hit(int screen_w, int screen_h, bool expanded, int x, int y) {
    if (!expanded) {
        mogo_rect_t tab = reader_tts_float_tab_rect(screen_w, screen_h);
        mogo_rect_t hit = {tab.x - 12, tab.y - 8, tab.w + 12, tab.h + 16};
        return ui_rect_hit(hit, x, y) ? READER_TTS_FLOAT_TOGGLE : READER_TTS_FLOAT_MISS;
    }
    mogo_rect_t cap = reader_tts_float_capsule_rect(screen_w, screen_h);
    if (!ui_rect_hit(cap, x, y)) return READER_TTS_FLOAT_OUTSIDE;
    const int idx = (x - cap.x) * 3 / cap.w;
    if (idx <= 0) return READER_TTS_FLOAT_PLAY_PAUSE;
    if (idx == 1) return READER_TTS_FLOAT_PLAYER;
    return READER_TTS_FLOAT_CLOSE;
}

static mogo_rect_t tts_setup_btn(int id) {
    // 0: 底部纯黑圆角主按钮；1: 下方左文字链（切换 Wi-Fi）；2: 下方右文字链（清除密钥，仅已配置时有效）。
    // 0: primary black rounded CTA; 1: left text link (switch Wi-Fi); 2: right text link (clear key).
    if (id == 0) return (mogo_rect_t){56, 984, 572, 82};
    if (id == 1) return (mogo_rect_t){96, 1084, 240, 68};
    if (id == 2) return (mogo_rect_t){348, 1084, 240, 68};
    return (mogo_rect_t){0};
}

const char *tts_verify_result_text(int code) {
    switch (code) {
        case 1:
        case 2: return "正在连接小米并试播验证…";
        case 3: return "验证通过！密钥已保存，可以开始听书";
        case 4: return "密钥认证失败（401/403），请核对后重填";
        case 5: return "小米返回限流或余额不足（402/429）";
        case 6: return "连接小米超时，请检查外网与系统时间";
        case 7: return "外放试播失败，但密钥已保存到 TF 卡";
        case 8: return "验证未通过，请检查网络后重试";
        default: return "";
    }
}

static void draw_tts_step_badge(mogo_canvas_t *fb, int x, int y, const char *num, const char *text) {
    epd_fill_circle(x + 15, y + 18, 15, UI_GRAY_BLACK, fb);
    ui_text_box(fb, (mogo_rect_t){x, y + 3, 30, 30}, 18, num, ALIGN_CENTER, true);
    ui_text_box(fb, (mogo_rect_t){x + 44, y, 528, 38}, 21, text, ALIGN_LEFT, false);
}

void tts_setup_draw(mogo_canvas_t *fb,const tts_setup_view_t *v) {
    mogo_fill(fb,(mogo_rect_t){0,0,MOGO_WIDTH,MOGO_HEIGHT},15);
    page_back_icon(fb);
    ui_text_box(fb,(mogo_rect_t){108,72,468,70},34,"小米听书密钥",ALIGN_CENTER,false);
    const bool sd_ok = v->sd;
    const bool wifi_saved = v->wifi;

    // 免费安心浅灰药丸。/ Soft gray free-tier assurance pill.
    mogo_rect_t badge = {92, 166, 500, 48};
    ui_fill_round_rect_raw(fb, badge, 24, 0xec);
    ui_text_box(fb, badge, 19, "小米 MiMo 语音限时免费 · 无需充值与实名", ALIGN_CENTER, false);

    // 居中白底轻阴影二维码区。/ Centered white QR card with soft shadow.
    mogo_rect_t qr_card = {192, 244, 300, 300};
    ui_fill_round_rect_raw(fb, (mogo_rect_t){qr_card.x + 6, qr_card.y + 8, qr_card.w, qr_card.h}, 28, 0xdc);
    ui_fill_round_rect_raw(fb, qr_card, 28, UI_GRAY_WHITE);
    ui_draw_round_rect_raw(fb, qr_card, 28, 0xb0);
    char address[112];
    snprintf(address,sizeof address,"%s/tts",v->url);
    uint8_t work[qrcodegen_BUFFER_LEN_FOR_VERSION(6)],qr[sizeof work];
    if (sd_ok && v->ready && qrcodegen_encodeText(address,work,qr,qrcodegen_Ecc_MEDIUM,1,6,qrcodegen_Mask_AUTO,true)) {
        int n=qrcodegen_getSize(qr),scale=248/(n+8);
        for (int y=0;y<n;y++) for (int x=0;x<n;x++) if (qrcodegen_getModule(qr,x,y))
            mogo_fill(fb,(mogo_rect_t){342-n*scale/2+x*scale,394-n*scale/2+y*scale,scale,scale},0);
    } else {
        if (!wifi_saved && sd_ok) status_radio_icon(fb,342,360,false);
        const char *qmsg = !sd_ok ? "请先插入 TF 卡" : !wifi_saved ? "尚未连接 Wi-Fi" :
                           v->failed ? "Wi-Fi 连接失败" : "正在生成二维码…";
        ui_text_box(fb, (mogo_rect_t){qr_card.x + 24, qr_card.y + 152, qr_card.w - 48, 76}, 23, qmsg, ALIGN_CENTER, false);
    }

    // 网址与 Wi-Fi 名称。/ URL and Wi-Fi SSID subtitle.
    char url_line[96], net_line[72];
    if (sd_ok && v->ready && v->url[0]) {
        snprintf(url_line, sizeof(url_line), "%s/tts", v->url);
        snprintf(net_line, sizeof(net_line), ("已连 Wi-Fi：%s"), v->ssid[0] ? v->ssid : "Wi-Fi");
    } else if (!sd_ok) {
        snprintf(url_line, sizeof(url_line), "%s", ("未检测到 TF 卡"));
        snprintf(net_line, sizeof(net_line), "%s", ("插入 TF 卡后点击下方「重试检测」"));
    } else if (!wifi_saved) {
        snprintf(url_line, sizeof(url_line), "%s", ("请先连接 Wi-Fi"));
        snprintf(net_line, sizeof(net_line), "%s", ("连网后自动生成手机扫码配置页"));
    } else {
        snprintf(url_line, sizeof(url_line), "%s", ("正在开启扫码配置网页…"));
        snprintf(net_line, sizeof(net_line), "%s", v->ssid[0] ? v->ssid : ("正在连接已保存网络"));
    }
    ui_text_box(fb, (mogo_rect_t){48, 566, 588, 42}, 25, url_line, ALIGN_CENTER, false);
    ui_text_box(fb, (mogo_rect_t){48, 610, 588, 34}, 20, net_line, ALIGN_CENTER, false);

    // 极简三步编号引导（无外框）。/ Borderless numbered 3-step guide.
    draw_tts_step_badge(fb, 56, 672, "1", "手机与墨水屏连同一 Wi-Fi 并扫码打开");
    draw_tts_step_badge(fb, 56, 722, "2", "按网页三步指引新建小米 API Key");
    draw_tts_step_badge(fb, 56, 772, "3", "粘贴提交，密钥自动存入 TF 卡");

    // 异步状态提示条（仅在有状态反馈时展示）。/ Inline notice pill when active.
    if (v->notice[0]) {
        mogo_rect_t notice = {56, 830, 572, 54};
        ui_fill_round_rect_raw(fb, notice, 18, 0xee);
        ui_text_box(fb, (mogo_rect_t){notice.x + 16, notice.y + 8, notice.w - 32, 38},
                    20, v->notice, ALIGN_CENTER, false);
    }

    // 底部极简控制区：分割线 + 状态行 + 单枚纯黑主按钮 + 纯文字辅助操作链。
    ui_hairline(fb, 906, 56, 572, 0xd0);
    ui_text_box(fb, (mogo_rect_t){56, 922, 180, 40}, 21, "当前状态", ALIGN_LEFT, false);
    char state_val[72];
    if (!sd_ok) snprintf(state_val, sizeof(state_val), "%s", ("TF 卡未挂载"));
    else if (v->configured) snprintf(state_val, sizeof(state_val), ("已配置 · %s"), v->masked);
    else if (!wifi_saved) snprintf(state_val, sizeof(state_val), "%s", ("等待连接 Wi-Fi"));
    else snprintf(state_val, sizeof(state_val), "%s", ("未配置 · 等待提交"));
    ui_text_box(fb, (mogo_rect_t){240, 922, 388, 40}, 21, state_val, ALIGN_RIGHT, false);

    const char *primary = !sd_ok ? "重试检测" : !wifi_saved ? "去连接 Wi-Fi" :
                          v->configured ? "试播验证密钥" : "重新连接 Wi-Fi";
    mogo_rect_t r0 = tts_setup_btn(0);
    ui_fill_round_rect_raw(fb, r0, 20, UI_GRAY_BLACK);
    ui_text_box(fb, r0, 26, primary, ALIGN_CENTER, true);

    // 底部纯文字双链。/ Minimal bottom text links.
    if (v->configured) {
        ui_text_box(fb, tts_setup_btn(1), 21, "切换 Wi-Fi", ALIGN_CENTER, false);
        ui_text_box(fb, (mogo_rect_t){332, 1084, 20, 68}, 21, "·", ALIGN_CENTER, false);
        ui_text_box(fb, tts_setup_btn(2), 21, "清除密钥", ALIGN_CENTER, false);
    } else {
        ui_text_box(fb, (mogo_rect_t){180, 1084, 324, 68}, 21, "切换 Wi-Fi", ALIGN_CENTER, false);
    }
}

int tts_setup_hit(int x,int y,bool configured) {
    if (ui_rect_hit((mogo_rect_t){0,62,120,98},x,y)) return 3;
    if (!configured && ui_rect_hit((mogo_rect_t){180,1084,324,68},x,y)) return 1;
    for (int i=0;i<(configured?3:1);i++) if (ui_rect_hit(tts_setup_btn(i),x,y)) return i;
    return -1;
}
