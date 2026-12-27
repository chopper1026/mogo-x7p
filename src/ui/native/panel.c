// SPDX-License-Identifier: GPL-3.0-only
#include "mogo_native.h"
#include "tab_trace.h"
#ifdef MOGO_TAB_TRACE
#include "font_source.h"
#include "app/ui_text.h"
#endif
#include "display/home_ripple.h"
#include "display/reader_night.h"
#include "services/device_log.h"
#include "mogo_memory.h"
#include "boards/board_pm.h"
#include "epd_waveform.h"
#include <rtdevice.h>
#include "drv_lcd.h"
#include "bf0_hal.h"
#include "epd_display_chunks.h"
#include "epd_panel_pm.h"

static rt_device_t lcd;
static uint8_t *window;
static bool drain_required=true;
static uint32_t full_refresh_completed;
_Static_assert(WIDTH==LCD_HOR_RES_MAX && HEIGHT==LCD_VER_RES_MAX,"panel geometry");

uint32_t native_full_refresh_count(void) { return full_refresh_completed; }

uint32_t native_ms(void)
{
    return (uint32_t)((uint64_t)rt_tick_get()*1000/RT_TICK_PER_SECOND);
}

int mogo_devices_init(void)
{
    lcd=rt_device_find("lcd");
    if (!lcd) return -RT_ENOSYS;
    rt_err_t result=rt_device_open(lcd,RT_DEVICE_OFLAG_RDWR);
    if (result!=RT_EOK) return result;
    struct rt_device_graphic_info info={0};
    if (rt_device_control(lcd,RTGRAPHIC_CTRL_GET_INFO,&info)!=RT_EOK ||
        info.width!=WIDTH || info.height!=HEIGHT) return -RT_ERROR;
    return RT_EOK;
}

/* The native UI is the sole submitter. The SDK serializes draw_rect through
 * scan completion, but GET_BUSY cannot see the direct slider pipeline.
 * INIT and error recovery still require a complete power-down. */
static bool transfer_ready(void)
{
    if (epd_display_pipe_active()) return false;
    if (drain_required) return board_pm_display_idle();
    bool busy=true;
    return lcd && rt_device_control(lcd,RTGRAPHIC_CTRL_GET_BUSY,&busy)==RT_EOK && !busy;
}

static bool wait_transfer(void)
{
    uint32_t started=native_ms();
    while (!transfer_ready()) {
        if (native_elapsed(started)>4000) return false;
        rt_thread_mdelay(2);
    }
    return true;
}

uint8_t *native_slider_buffer(mogo_rect_t r)
{
    if (!window || (unsigned)r.x>=WIDTH || (unsigned)r.y>=HEIGHT ||
        r.w<=0 || r.w>WIDTH-r.x || r.h<=0 || r.h>HEIGHT-r.y ||
        r.w*r.h>MOGO_PIXELS/2) return NULL;
    if (!epd_display_pipe_active() && (drain_required || !transfer_ready() || !epd_panel_last_frame_succeeded()))
        return NULL;
    return window;
}

bool native_slider_send(mogo_rect_t r)
{
    /* Same bipolar drive as the factory control center. */
    if (!epd_display_pipe_active() && !epd_display_pipe_begin(12u,14u,2u)) return false;
    epd_display_pipe_l8_portrait(window,r.w,r.x,r.y,r.x+r.w-1,r.y+r.h-1);
    epd_display_pipe_commit();
    return true;
}

void native_slider_stop(void)
{
    if (epd_display_pipe_active()) epd_display_pipe_request_stop(true);
}

typedef enum {
    PRESENT_SYSTEM,
    PRESENT_PARTIAL,
    PRESENT_BUTTON,
    PRESENT_SETTINGS_TAB,
    PRESENT_READER_TURN,
    PRESENT_NIGHT_TURN,
    PRESENT_NIGHT_CLEAN,
} present_kind_t;

static bool present(mogo_canvas_t *c,ripple_direction_t direction,bool settings,present_kind_t kind,bool fast)
{
    if (!c->dirty.w) return true;
    native_slider_stop();
    if (!wait_transfer()) return false;
    if (!window) {
        /* Factory INIT returns the device to L8. Set GRAY4 after it completes. */
        uint16_t format=RTGRAPHIC_PIXEL_FORMAT_GRAY4;
        if (rt_device_control(lcd,RTGRAPHIC_CTRL_SET_BUF_FORMAT,&format)!=RT_EOK) return false;
        window=mogo_alloc(MOGO_PIXELS/2);
    }
    mogo_rect_t r;
    tab_mark(TT_PACK);
    if (!window || !c->bits) return false;
    mogo_rect_t d=c->dirty;
    /* Use the original canvas base even for a partial transfer. Match the
     * packed path's pair boundaries, and leave odd windows to the packer. */
    bool columns=!c->rotation && ((!d.x && !d.y && d.w==WIDTH && d.h==HEIGHT) ||
                 (settings && (unsigned)d.x<WIDTH && (unsigned)d.y<HEIGHT &&
                  d.w>0 && d.w<=WIDTH-d.x && d.h>0 && d.h<=HEIGHT-d.y && !((d.x|d.w)&1)));
    if (columns) r=c->dirty;
    else if (!mogo_pack_gray4(c,window,MOGO_PIXELS/2,&r)) return false;
#ifdef MOGO_TAB_TRACE
    tab_meta((unsigned)(mogo_available()/1024),columns?1u:0u,(unsigned)direction,
             fonts_source(FONT_SYSTEM)!=NULL,ui_zoom());
#endif
    int right=r.x+r.w-1, bottom=r.y+r.h-1;
    rt_graphix_ops(lcd)->set_window(r.x,r.y,right,bottom);
    epd_home_ripple_stage(direction);
    const uint8_t *source=columns?c->bits:window;
    epd_home_columns_stage(columns?source:NULL);
    bool preparing=home_reader_scan_begin(c);
    uint32_t full_before=0,full_after=0;
    epd_panel_get_stats(&full_before,NULL,NULL);
    tab_mark(TT_SEND);
    /* Only a manual night clean submits FULL directly. Stage after all
     * fallible preparation so another frame cannot inherit the clear. */
    bool clean=kind==PRESENT_NIGHT_CLEAN;
    EpdDrawMode draw_mode=clean?EPD_DRAW_MODE_FULL:
        fast?EPD_DRAW_MODE_FAST:EPD_DRAW_MODE_PARTIAL;
    if (clean) epd_display_stage_frame(NULL,0,EPD_FRAME_CLEAR_FIRST);
    if (kind==PRESENT_NIGHT_TURN) epd_reader_night_stage(true);
    epd_wave_submit_frame(draw_mode);
    rt_graphix_ops(lcd)->draw_rect((const char *)source,r.x,r.y,right,bottom);
    if (kind==PRESENT_NIGHT_TURN) epd_reader_night_stage(false);
    if (clean) epd_display_stage_frame(NULL,0,EPD_FRAME_NORMAL);
    if (preparing) home_reader_scan_end();
    epd_home_columns_stage(NULL);
    epd_home_ripple_stage(RIPPLE_OFF);
    /* finish_request publishes the frame result before the SDK callback.
     * The driver owns warm reuse and serializes power-up with discharge. */
    drain_required=false;
    uint8_t error=1;
    if (!wait_transfer() ||
        rt_device_control(lcd,SF_GRAPHIC_CTRL_GET_DRAW_ERR,&error)!=RT_EOK ||
        error || !epd_panel_last_frame_succeeded()) return false;
    epd_panel_get_stats(&full_after,NULL,NULL);
    if (full_after!=full_before) ++full_refresh_completed;
    tab_frame_rect(r.w,r.h,full_after!=full_before);
    c->dirty=(mogo_rect_t){0};
    return true;
}

static ripple_direction_t gesture_direction;

void native_gesture_swipe(int dx)
{
    gesture_direction=dx<0?RIPPLE_RTL:dx>0?RIPPLE_LTR:RIPPLE_OFF;
}

static bool present_page(mogo_canvas_t *c,ripple_direction_t swipe,present_kind_t kind)
{
    static int shown_tab=-1,last_kb_top;
    static uint32_t last_kb_layer;
    /* A rejected or empty submission must not animate a later redraw. */
    ripple_direction_t gesture=gesture_direction;
    gesture_direction=RIPPLE_OFF;
    edge_feedback_merge(c);
    if (!c->dirty.w) return true;
    bool whole=c->dirty.w==WIDTH && c->dirty.h==HEIGHT;
    touch_scope_t scope=native_touch_scope();
    int tab=scope.tab;
    if (scope.blocked || scope.capture || c->rotation || (tab==2 && !scope.detail)) tab=-1;
    ripple_direction_t direction=RIPPLE_OFF;
    if (kind==PRESENT_READER_TURN && whole && !c->rotation) direction=swipe;
    else if (kind!=PRESENT_NIGHT_TURN && kind!=PRESENT_NIGHT_CLEAN && settings_home_ripple()) {
        if (gesture && (kind==PRESENT_SYSTEM || kind==PRESENT_PARTIAL)) {
            if (!c->rotation && !scope.blocked && !scope.capture && !scope.keys_top)
                direction=gesture;
        } else if (shown_tab>=0 && tab>=0) {
            if (shown_tab!=tab) direction=RIPPLE_RTL;
            else if (tab==3) direction=swipe;
        }
    }
    bool kb_fast=!gesture && !c->rotation && scope.keys_top>0 &&
                 scope.keys_top==last_kb_top && scope.layer==last_kb_layer &&
                 kind!=PRESENT_READER_TURN && kind!=PRESENT_NIGHT_TURN;
    tab_mark(TT_SUBMIT);
    bool button_fast=kind==PRESENT_BUTTON && !whole && !c->rotation;
    bool ok=present(c,direction,tab==3 && shown_tab==3,kind,kb_fast || button_fast);
    tab_finish(tab,ok);
    shown_tab=ok?tab:-1;
    last_kb_top=ok?scope.keys_top:0;
    last_kb_layer=ok?scope.layer:0;
    native_input_frame(ok,whole);
    if (!ok) {
        drain_required=true;
        c->dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
        epd_wave_request_full();
        device_log_event(LOG_PANEL_FAILURE,whole,0,0);
    }
    return ok;
}

bool native_present(mogo_canvas_t *c) { return present_page(c,RIPPLE_OFF,PRESENT_SYSTEM); }
bool native_present_partial(mogo_canvas_t *c) { return present_page(c,RIPPLE_OFF,PRESENT_PARTIAL); }
bool native_present_button(mogo_canvas_t *c) { return present_page(c,RIPPLE_OFF,PRESENT_BUTTON); }
bool native_present_settings_tab(mogo_canvas_t *c) { return present_page(c,RIPPLE_OFF,PRESENT_SETTINGS_TAB); }
bool native_present_settings_swipe(mogo_canvas_t *c,bool toward_left)
{
    return present_page(c,toward_left?RIPPLE_RTL:RIPPLE_LTR,PRESENT_SETTINGS_TAB);
}
bool native_present_reader_turn(mogo_canvas_t *c,bool forward)
{
    return present_page(c,forward?RIPPLE_RTL:RIPPLE_LTR,PRESENT_READER_TURN);
}
bool native_present_night_turn(mogo_canvas_t *c)
{
    return present_page(c,RIPPLE_OFF,PRESENT_NIGHT_TURN);
}
bool native_present_night_clean(mogo_canvas_t *c)
{
    c->dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
    return present_page(c,RIPPLE_OFF,PRESENT_NIGHT_CLEAN);
}
