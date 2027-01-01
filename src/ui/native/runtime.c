// SPDX-License-Identifier: GPL-3.0-only
#include "mogo_native.h"
#include "tts_setup.h"
#include "app/ui_keyboard.h"
#include "tab_trace.h"
#include "touch_trace.h"
#include "services/device_log.h"
#include "services/tts.h"
#include "services/reading_sync.h"
#include "app_service_internal.h"
#include "platform/epd_power.h"
#include "platform/epd_locale_internal.h"
#include "platform/app_catalog.h"
#include "platform/epd_operation_runtime.h"
#include "platform/epd_resource_runtime.h"
#include "platform/app_memory_pressure.h"
#include "boards/board_service.h"
#include "boards/board_pm.h"
#include "power_samples.h"
#include "frontlight.h"
#include "usb_card_reader.h"
#include "storage_internal.h"
#include "storage.h"
#include "reading_font.h"
#include "font_library.h"
#include "font_download.h"
#include "portal/portal.h"
#include "system_info.h"
#include "cloud/epd_ota.h"
#include "services/log_send.h"
extern void network_time_auto_process(void);
#include "services/power_history.h"
#include "system_time.h"
#include "system_reset.h"
#include "ui_settings_internal.h"
#include "ai_settings.h"
#include "speech/speech_internal.h"
#include "speech/speech_settings.h"
#include "oobe_store.h"
#include "reminder_internal.h"
#include <rthw.h>

void ui_app_status_changed(void) { epd_power_notify_idle(); }
void app_ui_signal(uint32_t events) { if (events) epd_power_notify_idle(); }

static bool storage_ready(void)
{
    static uint32_t revision,completed;
    uint32_t request=storage_release_request_id();
    if (request) {
        if (request==completed) return false;
        bool share=storage_release_for_export();
        if (share && storage_release_timed_out()) {
            usb_card_reader_set_enabled(false);
            return false;
        }
        if (font_download_busy()) { font_download_cancel(); return false; }
        fonts_release();
        if (log_send_busy()) log_send_cancel();
        if (reading_sync_busy()) { reading_sync_stop(); return false; }
        if (!epd_ota_release_card() || !board_pm_display_idle() || !reading_font_release_storage()) return false;
        home_pause();
        if (share && !app_service_flush_for_tf_export(request)) return false;
        if (!(share?app_catalog_release_tf_export(request):app_catalog_release_storage())) return false;
        if (storage_release_complete(request)==RT_EOK) completed=request;
        return false;
    }
    if (storage_changing()) return false;
    if (completed || revision!=storage_revision()) {
        completed=0;
        revision=storage_revision();
        reading_font_storage_changed();
        native_redraw();
    }
    return true;
}

// Piggyback on the awake loop. Do not schedule a wakeup or start an ADC conversion.
static void energy_sample(void) {
    static bool sampled;
    static uint32_t last;
    uint32_t now=native_ms();
    if (sampled && now-last<1000) return;
    sampled=true;
    last=now;
    battery_snapshot_t b={0};
    battery_get_snapshot(&b);
    int level=history_level(&b,rt_tick_get());
    native_power_reading(now,&b,level);
    device_log_tick(now,level,b.usb_present && b.charging);
    int64_t utc=system_time_get_utc();
    power_history_sample(now,system_time_utc_valid(utc)?(uint32_t)utc:0,level,
                         b.usb_present && b.charging);
}

// Native main runs at 10 on this board, ahead of both the mixer (11)
// and PCM (12). Yield that precedence only during a live TTS session.
// Change our own priority at an iteration boundary, outside service locks.
static void listen_schedule(void)
{
    static bool lowered;
    static rt_uint8_t saved;
    bool active=tts_busy();
    if (active==lowered) return;
    rt_thread_t self=rt_thread_self();
    if (active) {
        if (self->current_priority!=self->init_priority || self->current_priority>=14) return;
        saved=self->current_priority;
    } else if (self->current_priority!=14) return;
    rt_uint8_t target=active ? 14 : saved;
    if (rt_thread_control(self,RT_THREAD_CTRL_CHANGE_PRIORITY,&target)==RT_EOK)
        lowered=active;
}

int mogo_main(void)
{
    battery_init();
    epd_locale_init();
    if (!system_reset_blocks_apps()) {
        device_log_init();
        device_log_tick(native_ms(),-1,false);
    }
    if (!native_font_init()) {
        device_log_event(LOG_FONT_FAILURE,0,0,0);
        device_log_flush();
        rt_kprintf("mogo: font init failed\n"); return -RT_ERROR; }
    fonts_init();
    mogo_canvas_t *canvas=home_create();
    if (!canvas || !native_input_init()) { rt_kprintf("mogo: canvas/input failed\n"); return -RT_ERROR; }
    native_start(canvas);
    epd_power_activity();
    bool light=false,reminders=false,stopping=false,restart_dim=false;
    uint32_t restart_at=0;
    for (;;) {
        listen_schedule();
        uint32_t svc_t0=tab_stall_start();
        epd_power_process();
        bool warming=false;
        app_service_ui_begin_iteration();
        speech_process();
        ui_settings_process();
        if (light) frontlight_process();
        if (!board_power_pending()) {
            if (restart_dim) frontlight_set_suspended(false);
            stopping=restart_dim=false;
        }
        if (board_power_pending()) {
            if (!stopping && !epd_power_transitioning() && !board_power_shutdown_skip_display() &&
                !system_reset_blocks_apps() && !battery_low_shutdown_requested()) {
                device_log_event(LOG_STOPPING,0,0,0);
                device_log_flush();
                power_history_flush(native_ms());
            }
            stopping=true;
            home_pause();
            app_service_maintenance_process();
            if (storage_release_requested()) storage_ready();
            /* A restart skips the board shutdown wallpaper/light barrier.
             * Give a normal reset the same fade, without delaying low power. */
            bool wait_light=false;
            if (light && !board_power_shutdown_pending()) {
                if (!restart_dim) {
                    restart_at=native_ms();
                    restart_dim=true;
                    frontlight_set_suspended(true);
                }
                frontlight_snapshot_t fl;
                frontlight_get(&fl);
                wait_light=fl.available && (fl.output_pending || fl.output_percent) &&
                           native_elapsed(restart_at)<1000;
            }
            if (!wait_light && board_pm_display_idle()) board_power_process();
            if (!board_power_pending()) native_redraw();
            tab_stall_stop(SERVICES,svc_t0);
        } else if (epd_power_sleeping() || !storage_ready()) {
            app_service_process();
            tab_stall_stop(SERVICES,svc_t0);
        } else {
            system_info_process();
            if (!system_reset_blocks_apps() && !oobe_blocks_apps() && !log_send_busy() && !reading_sync_busy()) {
                epd_ota_auto_process();
                network_time_auto_process();
            }
            system_reset_process();
            if (!system_reset_blocks_apps() && !epd_power_transitioning()) {
                energy_sample();
                ai_settings_process();
                speech_settings_process();
                if (!oobe_blocks_apps()) {
                    if (!reminders) { reminder_start(); reminders=true; }
                    reading_font_init();
                    portal_process();
                }
            }
            tab_stall_stop(SERVICES,svc_t0);
            if (!epd_power_transitioning()) {
                if (fonts_poll()) { home_fonts_changed(); native_redraw(); }
                /* A release already queued the back action. Keep later contacts
                 * in the input FIFO until that action gets its destination frame. */
                if (!edge_feedback_pending()) native_poll();
                if (!edge_feedback_step()) {
                    if (!board_power_pending()) {
                        native_pages_process();
                        if (!board_power_pending() && !epd_power_transitioning() &&
                            !native_keyboard_settle(canvas)) native_redraw();
                        if (edge_feedback_pending() && !native_present_partial(canvas)) native_redraw();
                    }
                    native_gesture_swipe(0);
                }
                tab_check_pending();
                if (!edge_feedback_pending() && !board_power_pending() && !epd_power_transitioning() && !storage_release_requested())
                    warming=home_warm_reader() || native_wallpaper_warming();
                if (!light && !canvas->dirty.w && board_pm_display_succeeded()) {
                    frontlight_init();
                    light=true;
#ifdef MOGO_TOUCH_TRACE
                    rt_kprintf("TOUCH TRACE v1 ready\n");
#endif
#ifdef MOGO_READER_TOUCH_TRACE
                    rt_kprintf("READER TOUCH v1 ready\n");
#endif
#ifdef MOGO_BOOK_TRACE
                    rt_kprintf("BOOK TRACE v1 ready\n");
#endif
#ifdef MOGO_TURN_TRACE
                    rt_kprintf("TURN TRACE v1 ready\n");
#endif
#ifdef MOGO_TAB_TRACE
                    rt_kprintf("TAB TRACE v1 ready\n");
#endif
                    rt_kprintf("mogo: GRAY4 first frame complete\n");
                }
            }
            uint32_t post_t0=tab_stall_start();
            app_memory_pressure_process("Main",false);
            app_service_ui_process_foreground("Main");
            app_service_ui_process_deferred();
            tab_stall_stop(SERVICES,post_t0);
        }
        uint32_t end_t0=tab_stall_start();
        fonts_end_frame();
        touch_trace_flush();
        epd_operation_runtime_ui_pump(8);
        epd_resource_runtime_ui(8);
        epd_power_process();
        tab_stall_stop(SERVICES,end_t0);
        bool parked=epd_power_display_parked();
        uint32_t reader_wait=parked || warming?0:native_reader_wait();
        uint32_t delay=parked?UINT32_MAX:native_input_delay(warming?1:reader_wait?reader_wait:250);
        if (edge_feedback_pending()) {
            if (board_power_pending() || epd_power_transitioning() || epd_power_sleeping() ||
                storage_release_requested() || storage_changing()) {
                edge_feedback_stop();
                native_gesture_swipe(0);
            } else delay=edge_feedback_delay(delay);
        }
        if (!parked) delay=home_tts_wait(delay);
        if (light) delay=frontlight_next_delay(delay);
        if (!parked && !board_power_pending() && !epd_power_transitioning() &&
            !epd_power_sleeping() && !storage_release_requested() && !storage_changing()) {
            delay=ui_keyboard_hint_delay(native_ms(),delay);
            delay=native_keyboard_delay(delay);
        }
        uint32_t wait_t0=tab_stall_start();
        delay=epd_power_next_delay(app_service_ui_delay(delay));
        uint32_t before_wait=reader_wait?native_ms():0;
        uint32_t wait_tts=native_ms();
        epd_power_wait(delay);
        // Pending UI events can return immediately. Give the source and
        // HTTPS workers a time slice even during continuous background work.
        if (tts_busy() && native_elapsed(wait_tts)<2) rt_thread_mdelay(2);
        if (reader_wait) {
            uint32_t slept=native_elapsed(before_wait);
            if (slept<=delay+100u) home_reader_waited(slept);
        }
        tab_stall_stop(WAIT,wait_t0);
    }
}
