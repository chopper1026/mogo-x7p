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
#include <string.h>

static rt_device_t lcd;
static uint8_t *window;
static bool drain_required=true;
static uint32_t full_refresh_completed;
enum { KEY_IDLE_MS=340, PIPE_SYNC_MS=16 };
/* During a keyboard session only, reuse the idle SDK transfer window as
 * the last accepted column-major image. An accumulated GRAY4 repair is
 * mandatory even if the final keystroke exactly restores the first image. */
static struct {
    touch_scope_t scope;
    bool valid,live;
    mogo_rect_t repair;
    uint32_t last;
} keys;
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
    if (keys.live || !window || (unsigned)r.x>=WIDTH || (unsigned)r.y>=HEIGHT ||
        r.w<=0 || r.w>WIDTH-r.x || r.h<=0 || r.h>HEIGHT-r.y ||
        r.w*r.h>MOGO_PIXELS/2) return NULL;
    if (!epd_display_pipe_active() && (drain_required || !transfer_ready() || !epd_panel_last_frame_succeeded()))
        return NULL;
    keys.valid=false;
    return window;
}

bool native_slider_send(mogo_rect_t r)
{
    /* Same bipolar drive as the factory control center. */
    if (!epd_display_pipe_active() && !epd_display_pipe_begin(12u,14u,2u)) return false;
    if (!epd_display_pipe_sync(PIPE_SYNC_MS)) return false;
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
    PRESENT_KEY_SETTLE,
} present_kind_t;

static mogo_rect_t include_area(mogo_rect_t a,mogo_rect_t b)
{
    if (!a.w) return b;
    if (!b.w) return a;
    int right=a.x+a.w,bottom=a.y+a.h;
    if (b.x+b.w>right) right=b.x+b.w;
    if (b.y+b.h>bottom) bottom=b.y+b.h;
    if (b.x<a.x) a.x=b.x;
    if (b.y<a.y) a.y=b.y;
    return (mogo_rect_t){a.x,a.y,right-a.x,bottom-a.y};
}

static bool keyboard_cacheable(touch_scope_t s)
{
    return s.keys_top>0 && s.layout && !s.capture && !s.blocked && !s.password_visible;
}

bool native_keyboard_ready(touch_scope_t s)
{
    return keys.valid && keyboard_cacheable(s) && keys.scope.keys_top==s.keys_top &&
        keys.scope.layer==s.layer && keys.scope.detail==s.detail && keys.scope.tab==s.tab &&
        keys.scope.layout==s.layout && keys.scope.session==s.session &&
        !drain_required && !epd_wave_direct_blocked() && epd_wave_get_temperature()>=10;
}

static bool keyboard_delta(mogo_canvas_t *c)
{
    mogo_changed_area(c,window);
    mogo_rect_t r=c->dirty;
    if (!r.w) return true;
    if (keys.live) {
        if (!epd_display_pipe_active()) return false;
    } else {
        if (!transfer_ready() || !epd_panel_last_frame_succeeded() ||
            !epd_display_pipe_begin(12u,12u,0u)) return false;
    }
    if (!epd_display_pipe_sync(PIPE_SYNC_MS) ||
        !epd_display_pipe_gray4_delta(window,c->bits,r.x,r.y,r.x+r.w-1,r.y+r.h-1)) return false;
    epd_display_pipe_commit();
    keys.repair=include_area(keys.repair,r);
    keys.live=true;
    keys.last=native_ms();
    /* The comparison bounds whole byte pairs. A keycap often touches
     * fewer than 4 KiB out of a 406 KiB frame. */
    for (int x=r.x;x<r.x+r.w;x++) {
        size_t offset=x*(HEIGHT/2)+r.y/2;
        memcpy(window+offset,c->bits+offset,r.h/2);
    }
    c->dirty=(mogo_rect_t){0};
    return true;
}

uint32_t native_keyboard_delay(uint32_t limit)
{
    if (!keys.live) return limit;
    uint32_t elapsed=native_elapsed(keys.last);
    if (!epd_display_pipe_active()) return 0;
    /* Give a contact already in flight the next poll. The driver's
     * independent idle timeout still ends a held or abandoned gesture. */
    if (elapsed>=KEY_IDLE_MS) {
        if (!native_background_busy()) return 0;
        return limit<PIPE_SYNC_MS ? limit : PIPE_SYNC_MS;
    }
    return KEY_IDLE_MS-elapsed<limit ? KEY_IDLE_MS-elapsed : limit;
}

static bool present(mogo_canvas_t *c,ripple_request_t ripple,bool settings,present_kind_t kind,bool fast)
{
    if (!c->dirty.w) return true;
    native_slider_stop();
    if (!wait_transfer()) return false;
    /* A failed direct scan may leave epoch codes in the shadow. Resubmit
     * every desired nibble for the driver's INIT/GC16 recovery. */
    if (!drain_required && !epd_panel_last_frame_succeeded()) {
        c->dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
        ripple=(ripple_request_t){0};
        fast=false;
        epd_wave_request_full();
    }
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
    tab_meta((unsigned)(mogo_available()/1024),columns?1u:0u,(unsigned)ripple.direction,
             fonts_source(FONT_SYSTEM)!=NULL,ui_zoom());
#endif
    int right=r.x+r.w-1, bottom=r.y+r.h-1;
    rt_graphix_ops(lcd)->set_window(r.x,r.y,right,bottom);
    epd_home_ripple_stage(ripple);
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
    epd_home_ripple_stage((ripple_request_t){0});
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
    static int shown_tab=-1;
    /* A rejected or empty submission must not animate a later redraw. */
    ripple_direction_t gesture=gesture_direction;
    gesture_direction=RIPPLE_OFF;
    edge_feedback_merge(c);
    if (!c->dirty.w && !keys.live) return true;
    touch_scope_t scope=native_touch_scope();
    bool editing=!gesture && !c->rotation && keyboard_cacheable(scope) &&
                 (kind==PRESENT_SYSTEM || kind==PRESENT_PARTIAL);
    if (editing && native_keyboard_ready(scope) && keyboard_delta(c)) {
        /* A full UI repaint can amount to just one changed glyph. Keep queued
         * contacts in this same layout, with the normal input ordering. */
        native_input_frame(true,false);
        return true;
    }
    if (keys.live) c->dirty=include_area(c->dirty,keys.repair);
    /* Send an explicitly revealed password from the canvas itself. Never
     * retain a second copy in the shared transfer / keyboard buffer. */
    if (scope.password_visible && !c->rotation) c->dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
    keys.valid=keys.live=false;
    keys.repair=(mogo_rect_t){0};
    if (!c->dirty.w) return true;
    bool whole=c->dirty.w==WIDTH && c->dirty.h==HEIGHT;
    int tab=scope.tab;
    if (scope.blocked || scope.capture || c->rotation || (tab==2 && !scope.detail)) tab=-1;
    bool tab_change=shown_tab>=0 && tab>=0 && shown_tab!=tab;
    ripple_direction_t direction=RIPPLE_OFF;
    if (kind==PRESENT_READER_TURN && whole && !c->rotation) direction=swipe;
    else if (kind!=PRESENT_NIGHT_TURN && kind!=PRESENT_NIGHT_CLEAN && settings_home_ripple()) {
        if (gesture && (kind==PRESENT_SYSTEM || kind==PRESENT_PARTIAL)) {
            if (!c->rotation && !scope.blocked && !scope.capture && !scope.keys_top)
                direction=gesture;
        } else if (tab_change) direction=RIPPLE_RTL;
        else if (tab==3 && shown_tab==3) direction=swipe;
    }
    tab_mark(TT_SUBMIT);
    bool button_fast=kind==PRESENT_BUTTON && !whole && !c->rotation;
    /* The file hub and nested file lists share tab 2. Only the hub is a root. */
    bool root_change=tab_change && (tab!=2 || scope.detail==1);
    ripple_request_t ripple={
        .direction=direction,
        .shelf_exit=direction && root_change && shown_tab==1 && !scope.keys_top &&
                    (kind==PRESENT_SYSTEM || kind==PRESENT_PARTIAL)
    };
    bool ok=present(c,ripple,tab==3 && shown_tab==3,kind,button_fast);
    tab_finish(tab,ok);
    shown_tab=ok?tab:-1;
    if (ok && (editing || (kind==PRESENT_KEY_SETTLE && !c->rotation && keyboard_cacheable(scope)))) {
        memcpy(window,c->bits,MOGO_PIXELS/2);
        keys.valid=true;
        keys.scope=scope;
    }
    native_input_frame(ok,whole);
    if (!ok) {
        drain_required=true;
        c->dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
        epd_wave_request_full();
        device_log_event(LOG_PANEL_FAILURE,whole,0,0);
    }
    return ok;
}

bool native_keyboard_settle(mogo_canvas_t *c)
{
    if (!keys.live || native_keyboard_delay(1)) return true;
    return present_page(c,RIPPLE_OFF,PRESENT_KEY_SETTLE);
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
