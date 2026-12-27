// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "display/canvas.h"

enum { WIDTH=MOGO_WIDTH, HEIGHT=MOGO_HEIGHT };
typedef enum { N_HOME_VIEW, N_INTRO, N_SETTINGS, N_LIGHT, N_USB, N_WIFI, N_TRANSFER, N_PASSWORD, N_LOCK, N_POWER, N_RESET, N_SHELF_STYLE, N_WALLPAPER, N_USAGE, N_LOG_VIEW, N_UPGRADE, N_QUICK, N_PREF_DETAIL, N_WIFI_TRANSFER, N_HOTSPOT } native_page_t;
typedef enum { N_DOWN, N_MOVE, N_HOLD, N_UP, N_CANCEL } touch_event_t;
typedef struct { int x,y; } point_t;

int mogo_devices_init(void);
int mogo_main(void);
uint32_t native_ms(void);
bool native_font_init(void);
int glyph(mogo_canvas_t *,int,int,uint32_t,unsigned,int,int);
bool native_present(mogo_canvas_t *);
bool native_present_partial(mogo_canvas_t *);
bool native_present_button(mogo_canvas_t *);
/* UI thread only. Use the swipe direction for one destination frame.
 * Pass zero at the end of the input iteration, even if no frame was drawn. */
void native_gesture_swipe(int dx);
void edge_feedback_show(mogo_canvas_t *,bool right,int origin_y);
bool edge_feedback_pending(void);
bool edge_feedback_step(void);
uint32_t edge_feedback_delay(uint32_t limit);
void edge_feedback_stop(void);
void edge_feedback_merge(mogo_canvas_t *);
bool native_present_settings_tab(mogo_canvas_t *);
bool native_present_settings_swipe(mogo_canvas_t *,bool toward_left);
bool native_present_reader_turn(mogo_canvas_t *,bool forward);
bool native_present_night_turn(mogo_canvas_t *);
bool native_present_night_clean(mogo_canvas_t *);
uint32_t native_full_refresh_count(void);
bool settings_home_ripple(void);
bool settings_gestures(void);
unsigned settings_gesture_width(void);
int settings_gesture_edge_px(void);
bool settings_set_gestures(bool enabled,unsigned width);
/* UI thread only. Borrow the idle GRAY4 transfer window as a row-major L8
 * strip, then publish immediately. The panel driver consumes it inline. */
uint8_t *native_slider_buffer(mogo_rect_t area);
bool native_slider_send(mogo_rect_t area);
void native_slider_stop(void);
void native_open(native_page_t);
void native_notice(const char *);
void native_capture(void);
bool native_light_toggle(void);
unsigned native_refresh_count(void);
bool native_refresh_cycle(void);
bool native_wifi_connected(void);
bool native_bluetooth_enabled(void);
void home_trim_cache(void);
bool native_reader_clear(void);
bool home_reader_active(void);
bool home_reader_night_body(void);
bool epd_lock_active(void);
bool home_warm_reader(void);
bool native_wallpaper_warming(void);
bool home_reader_scan_begin(mogo_canvas_t *canvas);
void home_reader_scan_end(void);
bool home_reader_locked(void);
bool home_reader_hold(int key);
bool home_reader_gesture(int key,unsigned gesture);
void home_reader_interrupt(void);
bool home_reader_timing(void);
unsigned home_nav_style(void);
void home_nav_draw(mogo_canvas_t *,unsigned tab);
bool home_customize(void);
bool home_open_components(void);
bool home_apply_preset(unsigned preset);
bool home_returning_settings(void);
unsigned home_paper(void);
bool home_set_paper(unsigned paper);
struct pref_paper_bg;
const char *home_paper_bg_name(void);
void home_paper_bg_open(void);
void home_paper_bg_close(void);
bool home_paper_bg_toggle_scope(void);
bool home_paper_bg_page(int delta);
int home_paper_bg_warm(void);
bool home_paper_bg_select(unsigned slot,bool english);
void home_paper_bg_view(struct pref_paper_bg *out);
void home_settings_art(mogo_canvas_t *);
void home_select_tab(int tab);
void home_fonts_changed(void);
void home_pause(void);
/* Only lock entry splits the synchronous pause around its first frame. */
bool home_pause_begin(void);
void home_pause_finish(void);
void home_resume(void);
void home_process(void);
bool home_frame_ready(void);
void home_touch(touch_event_t,point_t);
bool home_gesture_capture(point_t);
typedef enum { HOME_ZONE_LOCAL, HOME_ZONE_ROOT, HOME_ZONE_BLOCK } home_zone_t;
home_zone_t home_horizontal_zone(point_t);
bool home_edge_back(void);
void home_key(bool previous,bool back);
mogo_canvas_t *home_create(void);
bool native_busy(void);
void native_redraw(void);
typedef enum { FACE_STANDBY, FACE_SHUTDOWN, FACE_LOW_BATTERY } native_face_t;
bool native_cover(native_face_t face);
bool native_lock_frame_ready(void);
bool native_wallpaper_render(mogo_canvas_t *canvas,native_face_t face,bool english);
bool native_wallpaper_preview(mogo_canvas_t *canvas,mogo_rect_t area,uint8_t mode);
bool native_wallpaper_preview_ex(mogo_canvas_t *canvas,mogo_rect_t area,uint8_t mode,
                                 bool off,uint8_t ticket_style);
typedef struct {
    uint32_t layer,detail,session,layout;
    int tab,keys_top;
    bool capture,blocked;
} touch_scope_t;
touch_scope_t home_touch_scope(void);
touch_scope_t native_touch_scope(void);
void native_input_frame(bool success,bool whole);
void native_input_barrier(void);
void native_input_continue_pull(void);
void native_select_tab(int tab);
bool native_replay_settings_swipe(point_t first,point_t last);
typedef enum { TURN_BATCH, TURN_SINGLE_TAP, TURN_TAPS } turn_window_t;
void native_turn_window(int direction,uint32_t start_ms,uint32_t finish_ms,turn_window_t mode);
int home_turn_intent(point_t first,point_t last,bool moved);
bool home_replay_turn(int direction);
void native_input_clear(void);
static inline uint32_t native_elapsed(uint32_t t) { return native_ms()-t; }
bool native_input_init(void);
void native_poll(void);
uint32_t native_input_delay(uint32_t);
void native_key(int key,unsigned gesture,uint32_t released);
bool native_input_pending(void);
bool native_background_busy(void);
void native_touch(touch_event_t event,point_t p);
void native_pages_process(void);
void native_start(mogo_canvas_t *canvas);
void native_unlock(void);
void native_input_lock(bool locked);
void native_power_confirm_wake(void);
