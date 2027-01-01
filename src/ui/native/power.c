// SPDX-License-Identifier: Apache-2.0
// Adapted from platform/epd_power.c for synchronous GRAY4 and fixed pages.
#include "bf0_hal.h"
#include "app_service_internal.h"
#include "storage_internal.h"
#include "platform/epd_lock_internal.h"
#include "ui_settings_internal.h"
#include "epd_power.h"
#include "mogo_native.h"
#include "services/device_log.h"
#include "services/power_history.h"
#include "epd_power_policy.h"
#include "epd_lock.h"
#include "ui_settings.h"
#include "boards/board_pm.h"
#include "boards/board_service.h"
#include "app_service.h"
#include "sleep_guard.h"
#include "epd_compute.h"
#include "frontlight.h"
#include "reading_font.h"
#include "storage.h"
#include "system_reset_guard.h"
#include "portal/portal.h"
#include "net/network_time.h"
#include "net/bt_pan.h"
#include "net/bt_hid_internal.h"
#include "power_samples.h"
#ifdef RT_USING_PM
#include "bf0_pm.h"
#if defined(SF32LB57X) && defined(SOC_BF0_HCPU) && defined(BSP_USING_NOR_FLASH2)
#include "drv_flash.h"
#endif
#endif
#include "services/tts.h"
#ifdef AUDIO_USING_MANAGER
#include "platform/epd_pcm_output.h"
#else
static inline bool epd_audio_is_active(void) { return false; }
#endif
#if defined(RT_USING_WIFI) && defined(RT_WLAN_DEVICE_STA_NAME)
#include "net/wlan_service.h"
#endif
#include <rthw.h>
#if defined(EPD_BOARD_SF32LB57_EPD) && defined(BSP_USING_TOUCHD) && defined(PM_DEEP_ENABLE)
#include "bsp_touch_pm.h"
#include "bsp_touch_ft5446.h"
#define EPD_FOREGROUND_STANDBY 1
#endif
#if defined(RT_USING_FINSH) && defined(EPD_DEBUG_CONSOLE)
#include <finsh.h>
#endif

typedef enum { POWER_ACTIVE, POWER_PREPARING, POWER_DRAINING, POWER_ASLEEP, POWER_RESUMING } power_state_t;
static struct rt_event wake_event;
static bool initialized;
static volatile power_state_t state;
static volatile bool key_wakeup, key_line_irq;
static volatile bool sleep_requested;
static bool manual_sleep;
static bool input_changed;
static bool time_suspending, time_parked;
static bool battery_suspending, bt_hid_suspending, bt_suspending;
#if defined(RT_USING_WIFI) && defined(RT_WLAN_DEVICE_STA_NAME)
static bool wlan_suspending;
#endif
static bool resume_user_wakeup;
static bool board_resumed;
static power_diagnostic_t diagnostic;
static board_pm_stats_t sleep_entry, reading_entry;
static uint32_t locked_at, reading_at;
static unsigned reading_mv;
static int reading_pct;
static bool reading, sleep_committed;
static epd_power_policy_t policy;
static epd_standby_t standby = {.mode=STANDBY_SLEEP};

const power_diagnostic_t *native_power_diagnostic(void) { return &diagnostic; }

void native_power_reading(uint32_t now, const battery_snapshot_t *b, int level)
{
    if (!home_reader_active() || b->usb_present) { reading = false; return; }
    if (reading || level < 0) return;
    reading = true;
    reading_at = now;
    reading_mv = b->voltage_mv;
    reading_pct = level;
    board_pm_get_stats(&reading_entry);
}

bool native_power_lock_changed(bool locked)
{
    if (!locked)
    {
        epd_standby_cancel(&standby);
        diagnostic.lock_s = native_elapsed(locked_at) / 1000u;
        diagnostic.ready = true;
        return false;
    }
    policy = (epd_power_policy_t){.immediate=true};
    standby = (epd_standby_t){.mode=ui_settings_index(UI_SETTING_SYSTEM_SLEEP)};
    locked_at = native_ms();
    diagnostic = (power_diagnostic_t){.read_pct=-1, .light=-1,
        .standby_mode=standby.mode,
        .wifi=ui_settings_enabled(UI_SETTING_WIFI), .bluetooth=native_bluetooth_enabled()};
    battery_snapshot_t b;
    battery_get_snapshot(&b);
    diagnostic.usb = b.usb_present;
    diagnostic.lock_pct = history_level(&b, rt_tick_get());
    if (diagnostic.lock_pct >= 0) diagnostic.lock_mv = b.voltage_mv;
    frontlight_snapshot_t light;
    frontlight_get(&light);
    if (light.available && light.output_valid) diagnostic.light = light.output_percent;
    if (reading && home_reader_active())
    {
        board_pm_stats_t end;
        board_pm_get_stats(&end);
        diagnostic.read_s = (locked_at - reading_at) / 1000u;
        diagnostic.read_mv = reading_mv;
        diagnostic.read_pct = reading_pct;
        diagnostic.read_idle_s = (uint32_t)((end.deep_sleep_ms - reading_entry.deep_sleep_ms) / 1000u);
        diagnostic.read_returns = (end.foreground_returns - reading_entry.foreground_returns) +
                                   (end.touch_poll_returns - reading_entry.touch_poll_returns);
    }
    reading = false;
    return epd_standby_take_shutdown(&standby, locked_at);
}

void native_power_lock_release(uint32_t released)
{
    diagnostic.lock_key = true;
    diagnostic.lock_queue_ms = locked_at - released;
}

void native_power_lock_frame(uint32_t painted, bool success)
{
    diagnostic.lock_paint_ms = painted - locked_at;
    diagnostic.lock_present_ms = native_elapsed(painted);
    diagnostic.lock_frame_ok = success;
}

static uint32_t prepare_started, last_activity, standby_quiet_since;
extern bool epd_compute_idle(void);
extern bool epd_compute_arm_idle_notify(void (*cb)(void));
#define WAKE_EVENT_WORK 1u
#define WAKE_EVENT_IDLE 2u
#define POWER_PREPARE_TIMEOUT_MS 60000u
#define FOREGROUND_STANDBY_IDLE_MS 80u
#define FOREGROUND_STANDBY_MAX_WAIT_MS 10000u
#define FOREGROUND_STANDBY_MIN_WAIT_MS 30u
#define TOUCH_STANDBY_IDLE_MS 300u
#define FAST_UI_STANDBY_IDLE_MS 1800u
#define TOUCH_STANDBY_QUIET_MS 60u
#define TOUCH_STANDBY_BUSY_BACKOFF_MS 500u
#define TOUCH_STANDBY_MIN_DELAY_MS 200u
#ifdef EPD_FOREGROUND_STANDBY
static bool standby_backed_off;
static uint32_t standby_backoff_since;

static bool standby_backoff_active(uint32_t *remaining_out)
{
    if (!standby_backed_off) return false;
    uint32_t elapsed = native_elapsed(standby_backoff_since);
    if (elapsed >= TOUCH_STANDBY_BUSY_BACKOFF_MS)
    {
        standby_backed_off = false;
        return false;
    }
    if (remaining_out) *remaining_out = TOUCH_STANDBY_BUSY_BACKOFF_MS - elapsed;
    return true;
}
#endif
static bool wallpaper;
typedef enum { SHUTDOWN_IDLE, SHUTDOWN_WAIT, SHUTDOWN_DRAIN,
               SHUTDOWN_PERIPHERALS, SHUTDOWN_RETRY, SHUTDOWN_READY } shutdown_state_t;
static shutdown_state_t shutdown_state;
static uint32_t shutdown_started, shutdown_reported;
typedef enum {
    PERIPHERAL_TIME, PERIPHERAL_BATTERY, PERIPHERAL_BLUETOOTH, PERIPHERAL_WLAN
} power_peripheral_t;
static const power_block_t peripheral_block[] = {PD_CLOCK, PD_BATTERY, PD_BT, PD_WIFI};
static const char *const peripheral_names[] = {"network time", "battery", "Bluetooth", "Wi-Fi"};
static power_peripheral_t shutdown_retry_peripheral;
#define SHUTDOWN_WALLPAPER_TIMEOUT_MS 4000u

/* The UI thread owns the SDK scene bit. Ordinary event waits keep it held;
 * only the completed display-to-sleep handoff releases the run requirement. */
static void ui_run_active(bool active)
{
#ifdef RT_USING_PM
    static bool held;
    if (active)
    {
        if (held && (rt_pm_run_mode_get() == PM_RUN_MODE_HIGH_SPEED || board_pm_panel_clock_owned()))
            return;
#if defined(SF32LB57X) && defined(SOC_BF0_HCPU) && defined(BSP_USING_NOR_FLASH2)
        rt_flash_lock(FLASH2_BASE_ADDR);
#endif
        pm_scenario_start(PM_SCENARIO_UI);
#if defined(SF32LB57X) && defined(SOC_BF0_HCPU) && defined(BSP_USING_NOR_FLASH2)
        rt_flash_unlock(FLASH2_BASE_ADDR);
#endif
        held = true;
    }
    else if (held)
    {
        pm_scenario_stop(PM_SCENARIO_UI);
        held = false;
    }
#else
    (void)active;
#endif
}

rt_err_t epd_power_init(void)
{
    if (initialized) return RT_EOK;
    rt_err_t result = rt_event_init(&wake_event, "ui_wake", RT_IPC_FLAG_FIFO);
    if (result == RT_EOK)
    {
        ui_run_active(true);
        initialized = true;
    }
    return result;
}

void epd_power_notify(void)
{
    if (!initialized) return;
    (void)rt_event_send(&wake_event, WAKE_EVENT_WORK);
}

void epd_power_notify_idle(void)
{
    if (!initialized) return;
    (void)rt_event_send(&wake_event, WAKE_EVENT_IDLE);
}

#ifdef EPD_FOREGROUND_STANDBY
static void standby_idle_notify(void)
{
    if (!initialized) return;
    (void)rt_event_send(&wake_event, WAKE_EVENT_IDLE);
}
#endif

bool epd_power_key_wakeup(void)
{
    rt_base_t level = rt_hw_interrupt_disable();
    bool consume = state != POWER_ACTIVE;
    /* PA34 and the PM wake status are shared by all three keys. Remember
     * an interrupted board handoff, but never infer a power press here. */
    if (consume) key_line_irq = true;
    rt_hw_interrupt_enable(level);
    if (consume) epd_power_notify();
    return consume;
}

/* Called with interrupts masked by the decoded KEY1 press callback. */
void native_power_confirm_wake(void)
{
    if (state != POWER_ACTIVE) key_wakeup = true;
}

void epd_power_activity(void)
{
    if (state == POWER_ASLEEP) return;
    ui_run_active(true);
    input_changed = true;
    last_activity = native_ms();
    standby_quiet_since = last_activity;
    epd_power_policy_activity(&policy, last_activity);
    epd_power_notify();
}

bool epd_power_sleeping(void) { return state == POWER_ASLEEP; }

bool epd_power_display_parked(void)
{
    return epd_power_sleeping() || shutdown_state >= SHUTDOWN_PERIPHERALS;
}
bool epd_power_transitioning(void)
{
    return state != POWER_ACTIVE || shutdown_state != SHUTDOWN_IDLE;
}

static bool peripheral_resume(power_peripheral_t peripheral)
{
    switch (peripheral)
    {
    case PERIPHERAL_TIME:
        if (time_suspending || time_parked) network_time_resume();
        time_suspending = time_parked = false;
        return true;
    case PERIPHERAL_BATTERY:
        if (battery_suspending) battery_resume();
        battery_suspending = false;
        return true;
    case PERIPHERAL_BLUETOOTH:
        if (bt_suspending && btpan_resume() != RT_EOK) return false;
        bt_suspending = false;
        if (bt_hid_suspending) bt_hid_platform_resume();
        bt_hid_suspending = false;
        return true;
    case PERIPHERAL_WLAN:
#if defined(RT_USING_WIFI) && defined(RT_WLAN_DEVICE_STA_NAME)
        if (wlan_suspending) wlan_service_resume();
        wlan_suspending = false;
#endif
        return true;
    }
    return false;
}

static bool peripherals_resume(void)
{
    peripheral_resume(PERIPHERAL_WLAN);
    bool complete = peripheral_resume(PERIPHERAL_BLUETOOTH);
    peripheral_resume(PERIPHERAL_BATTERY);
    peripheral_resume(PERIPHERAL_TIME);
    return complete;
}

static rt_err_t peripherals_prepare(power_peripheral_t *waiting, bool shutdown)
{
    rt_err_t result;
    if (!time_suspending)
    {
        *waiting = PERIPHERAL_TIME;
        result = network_time_suspend();
        if (result != RT_EOK) return !shutdown && result == -RT_EBUSY ? -RT_ERROR : result;
        time_suspending = true;
    }
    if (!battery_suspending)
    {
        *waiting = PERIPHERAL_BATTERY;
        result = battery_suspend();
        if (result != RT_EOK) return !shutdown && result == -RT_EBUSY ? -RT_ERROR : result;
        battery_suspending = true;
    }
    /* Finish DNS/UDP work before taking either network interface down. */
    *waiting = PERIPHERAL_TIME;
    result = network_time_suspend_result();
    if (result != RT_EOK) return result;
    *waiting = PERIPHERAL_BATTERY;
    result = battery_suspend_result();
    if (result != RT_EOK) return result;
    if (!bt_hid_suspending)
    {
        *waiting = PERIPHERAL_BLUETOOTH;
        result = bt_hid_platform_suspend();
        if (result != RT_EOK) return result;
        bt_hid_suspending = true;
    }
    *waiting = PERIPHERAL_BLUETOOTH;
    result = bt_hid_platform_suspend_result();
    if (result != RT_EOK) return result;
    if (!bt_suspending)
    {
        *waiting = PERIPHERAL_BLUETOOTH;
        result = btpan_suspend();
        if (result != RT_EOK) return result;
        bt_suspending = true;
    }
#if defined(RT_USING_WIFI) && defined(RT_WLAN_DEVICE_STA_NAME)
    if (!wlan_suspending)
    {
        *waiting = PERIPHERAL_WLAN;
        result = wlan_service_suspend();
        if (result != RT_EOK) return result;
        wlan_suspending = true;
    }
#endif
    *waiting = PERIPHERAL_BLUETOOTH;
    result = btpan_suspend_result();
    if (result != RT_EOK && result != -RT_EBUSY) return result;
#if defined(RT_USING_WIFI) && defined(RT_WLAN_DEVICE_STA_NAME)
    rt_err_t wlan_result = wlan_service_suspend_result();
    if (wlan_result != RT_EOK && (wlan_result != -RT_EBUSY || result == RT_EOK))
    {
        *waiting = PERIPHERAL_WLAN;
        return wlan_result;
    }
#endif
    return result;
}

static void resume_locked(bool user_wakeup)
{
    if (sleep_committed) epd_standby_cancel(&standby);
    resume_user_wakeup = resume_user_wakeup || user_wakeup;
    if (manual_sleep)
    {
        rt_kprintf("sys_sleep: cancelled\n");
        manual_sleep = false;
    }
    /* Critical low-battery wake (< 3.40 V, unplugged): exit DEEP sleep policy
     * and wake storage just enough for board_service to flush/unmount cleanly,
     * keeping the panel, touch controller, frontlight, and radios dark. */
    if (board_power_shutdown_skip_display())
    {
        sleep_committed = false;
        ui_run_active(true);
        if (!board_resumed && !board_pm_exit_sleep_for_shutdown())
        {
            state = POWER_RESUMING;
            return;
        }
        board_resumed = true;
        if (!storage_set_sleep(false))
        {
            state = POWER_RESUMING;
            return;
        }
        sleep_guard_cancel();
        rt_base_t level = rt_hw_interrupt_disable();
        resume_user_wakeup = false;
        key_wakeup = false;
        state = POWER_ACTIVE;
        last_activity = native_ms();
        board_resumed = false;
        rt_hw_interrupt_enable(level);
        frontlight_set_suspended(true);
        return;
    }
    /* SDK scene activation may wait for SDIO before raising the clocks.
     * Keep IRQs enabled and restore it before touching display resources. */
    ui_run_active(true);
    if (!board_resumed && !board_pm_set_system_sleep(false))
    {
        state = POWER_RESUMING;
        return;
    }
    board_resumed = true;
    if (!storage_set_sleep(false))
    {
        state = POWER_RESUMING;
        return;
    }
    sleep_guard_cancel();
    epd_compute_resume_dispatch();
    if (!peripherals_resume())
    {
        state = POWER_RESUMING;
        return;
    }
    /* Keep ordinary drawing suppressed until the retained wallpaper is gone. */
    wallpaper = false;
    native_redraw();
    rt_base_t level = rt_hw_interrupt_disable();
    user_wakeup = resume_user_wakeup || key_wakeup;
    resume_user_wakeup = false;
    key_wakeup = false;
    state = POWER_ACTIVE;
    last_activity = native_ms();
    board_resumed = false;
    rt_hw_interrupt_enable(level);
    device_log_resume(native_ms(), user_wakeup);
    if (sleep_committed)
    {
        board_pm_stats_t stats;
        board_pm_get_stats(&stats);
        power_record_sleep(&diagnostic, &sleep_entry, &stats);
        device_log_event(LOG_SLEEP_REPORT, diagnostic.sleep_s, diagnostic.deep_returns, diagnostic.timer_wakes);
        device_log_event(LOG_SLEEP_VOLTAGE, diagnostic.before_mv ? (int)diagnostic.before_mv : -1,
                         diagnostic.wake_mv ? (int)diagnostic.wake_mv : -1, 0);
        sleep_committed = false;
    }
    portal_resume();
    app_service_resume();
    policy.timing = false;
    frontlight_set_suspended(board_power_shutdown_pending());
    if (user_wakeup)
    {
        epd_power_policy_activity(&policy, native_ms());
        if (!board_power_shutdown_pending() && epd_lock_active())
            native_unlock();
        else
            frontlight_wake();
    }
    if (board_pm_touch_resume_result() != RT_EOK)
        epd_power_policy_fail(&policy, ui_settings_sleep_timeout_ms());
}

static void prepare_failed(power_block_t reason, const char *stage, rt_err_t result)
{
    diagnostic.block = reason;
    diagnostic.error = result;
    epd_power_policy_fail(&policy, ui_settings_sleep_timeout_ms());
    rt_kprintf("sleep: %s failed (%d), automatic retry paused\n", stage, result);
    resume_locked(false);
}

static power_block_t prepare_block(const sleep_guard_snapshot_t *guard)
{
    if (!board_pm_available()) return PD_BOARD;
    if (board_pm_touch_resume_result() != RT_EOK) return PD_TOUCH;
    if (guard->held_count != guard->draining_count) return PD_GUARD;
    if (board_power_pending() || system_reset_blocks_apps()) return PD_POWER;
    if (storage_changing() || storage_release_requested()) return PD_STORAGE;
    if (app_service_stopping()) return PD_SERVICE;
    if (native_busy()) return PD_INPUT;
    return board_pm_key_pressed() ? PD_KEY : PD_NONE;
}

static bool can_prepare(const sleep_guard_snapshot_t *guard)
{
    return prepare_block(guard) == PD_NONE;
}

rt_err_t epd_power_shutdown_prepare(void)
{
    if (!initialized) return -RT_ERROR;
    if (shutdown_state == SHUTDOWN_IDLE)
    {
        if (state != POWER_ACTIVE) resume_locked(false);
        if (state != POWER_ACTIVE) return -RT_EBUSY;
        shutdown_started = native_ms();
        shutdown_state = SHUTDOWN_WAIT;
    }
    if (shutdown_state == SHUTDOWN_READY) return RT_EOK;
    if (shutdown_state == SHUTDOWN_RETRY)
    {
        if (native_elapsed(shutdown_started) < 200 ||
            !peripheral_resume(shutdown_retry_peripheral)) return -RT_EBUSY;
        shutdown_state = SHUTDOWN_PERIPHERALS;
    }
    if (shutdown_state == SHUTDOWN_PERIPHERALS)
    {
        power_peripheral_t peripheral;
        rt_err_t result = peripherals_prepare(&peripheral, true);
        if (result != RT_EOK)
        {
            if (native_elapsed(shutdown_reported) >= 2000)
            {
                rt_kprintf("poweroff: waiting for %s (%d)\n", peripheral_names[peripheral], result);
                shutdown_reported = native_ms();
            }
            if (result != -RT_EBUSY)
            {
                shutdown_started = native_ms();
                shutdown_retry_peripheral = peripheral;
                shutdown_state = SHUTDOWN_RETRY;
            }
            return result;
        }
        shutdown_state = SHUTDOWN_READY;
        return RT_EOK;
    }
    if (!reading_font_release_storage()) return -RT_EBUSY;
    if (shutdown_state != SHUTDOWN_DRAIN &&
        native_elapsed(shutdown_started) >= SHUTDOWN_WALLPAPER_TIMEOUT_MS)
    {
        rt_kprintf("poweroff: keeping the last display frame\n");
        shutdown_state = SHUTDOWN_DRAIN;
    }
    if (shutdown_state == SHUTDOWN_DRAIN)
    {
        if (!board_pm_display_idle()) return -RT_EBUSY;
        if (!board_power_shutdown_skip_display() && wallpaper && !board_pm_display_succeeded())
            rt_kprintf("poweroff: shutdown wallpaper refresh failed\n");
        native_input_clear();
        ui_run_active(false);
        shutdown_reported = native_ms();
        shutdown_state = SHUTDOWN_PERIPHERALS;
        return -RT_EBUSY;
    }
    if (shutdown_state == SHUTDOWN_WAIT)
    {
        if (board_power_shutdown_skip_display())
        {
            shutdown_state = SHUTDOWN_DRAIN;
            return -RT_EBUSY;
        }
        if (!board_pm_display_idle()) return -RT_EBUSY;
        wallpaper = native_cover(board_power_shutdown_low_battery()?FACE_LOW_BATTERY:FACE_SHUTDOWN);
        shutdown_state = SHUTDOWN_DRAIN;
    }
    return -RT_EBUSY;
}

bool epd_power_shutdown_cancel(void)
{
    if (shutdown_state == SHUTDOWN_IDLE) return true;
    if (!peripherals_resume()) return false;
    wallpaper = false;
    native_redraw();
    shutdown_state = SHUTDOWN_IDLE;
    ui_run_active(true);
    reading_font_storage_changed();
    policy.timing = false;
    return true;
}

void epd_power_process(void)
{
    if (!initialized) return;
    rt_base_t level = rt_hw_interrupt_disable();
    bool key = key_wakeup;
    bool requested = sleep_requested;
    key_wakeup = false;
    sleep_requested = false;
    rt_hw_interrupt_enable(level);
    bool activity = input_changed;
    input_changed = false;
    if (state == POWER_RESUMING)
    {
        resume_locked(key);
        return;
    }
    if (state != POWER_ACTIVE && board_power_shutdown_pending())
    {
        resume_locked(false);
        return;
    }
    if (shutdown_state != SHUTDOWN_IDLE) return;
    bool expired = state == POWER_ASLEEP && epd_standby_delay(&standby, native_ms()) == 0;
    if ((key || expired) && state == POWER_ASLEEP)
    {
        uint32_t mv = 0;
        bool usb = false;
        bool critical = battery_probe_critical_low(&mv, &usb);
        if (sleep_committed && !usb && mv) diagnostic.wake_mv = mv;
        if (critical)
        {
            rt_kprintf("wake: critical low battery (%lu mV, unplugged); entering Hibernate without panel boost\n",
                       (unsigned long)mv);
            if (board_power_request_low_battery(true))
            {
                resume_locked(false);
                return;
            }
        }
    }
    if (expired && !key)
    {
        /* Only a confirmed power key during the probe preempts shutdown. */
        if (key_wakeup) return;
        if (epd_standby_take_shutdown(&standby, native_ms()) && board_power_request(false))
            resume_locked(false);
        return;
    }
    if (key && state != POWER_ACTIVE)
    {
        resume_locked(true);
        return;
    }
    if (state != POWER_ASLEEP && !board_power_pending() && battery_low_shutdown_requested())
    {
        if (board_power_request_low_battery(false))
        {
            if (state != POWER_ACTIVE) resume_locked(false);
            return;
        }
    }
    if (requested && state != POWER_ACTIVE)
    {
        rt_kprintf("sys_sleep: %s\n", state == POWER_ASLEEP ? "already asleep" : "in progress");
        requested = false;
    }
    if (state == POWER_ASLEEP)
    {
        if (!board_pm_available()) resume_locked(false);
        return;
    }
    sleep_guard_snapshot_t guard;
    sleep_guard_snapshot(&guard);
    if (requested)
    {
        epd_power_policy_activity(&policy, native_ms());
        if (!can_prepare(&guard))
        {
            rt_kprintf("sys_sleep: unavailable or busy\n");
            return;
        }
        if (!epd_lock_enter())
        {
            rt_kprintf("sys_sleep: cannot enter lock screen\n");
            return;
        }
        sleep_guard_snapshot(&guard);
    }
    bool locked = epd_lock_active();
    power_block_t block = locked ? prepare_block(&guard) : PD_NONE;
    bool eligible = locked && block == PD_NONE;
    if (locked && state == POWER_ACTIVE && !policy.failed)
    {
        bool changed = policy.timing && policy.revision != guard.revision;
        if (policy.timing && (block || changed || activity)) ++diagnostic.resets;
        if (block || changed) diagnostic.block = block ? block : PD_GUARD;
        else if (activity && policy.timing) diagnostic.block = PD_ACTIVITY;
    }
    if (state != POWER_ACTIVE)
    {
        /* Let ADC debounce finish without resuming peripherals for a side key. */
        if (block == PD_KEY && !activity && guard.state == SLEEP_GUARD_PREPARING &&
            native_elapsed(prepare_started) < POWER_PREPARE_TIMEOUT_MS) return;
        if (!eligible || activity || guard.state != SLEEP_GUARD_PREPARING)
        {
            diagnostic.block = block ? block : PD_INTERRUPTED;
            resume_locked(false);
            return;
        }
        if (native_elapsed(prepare_started) >= POWER_PREPARE_TIMEOUT_MS)
        {
            prepare_failed(PD_TIMEOUT, "preparation", -RT_ETIMEOUT);
            return;
        }
    }
    else
    {
        if (requested)
        {
            if (!eligible)
            {
                rt_kprintf("sys_sleep: unavailable or busy\n");
                return;
            }
        }
        else if (!epd_power_policy_update(&policy, native_ms(), eligible,
                                         guard.revision, ui_settings_sleep_timeout_ms())) return;
        if (!sleep_guard_prepare())
        {
            if (requested) rt_kprintf("sys_sleep: busy\n");
            return;
        }
        /* A decoded press can race the guard acquisition. Let the UI handle
         * it before clearing the queue, or consume it as a wake after this point. */
        level = rt_hw_interrupt_disable();
        bool pending = native_input_pending();
        if (!pending) state = POWER_PREPARING;
        rt_hw_interrupt_enable(level);
        if (pending)
        {
            sleep_guard_cancel();
            return;
        }
        manual_sleep = requested;
        ++diagnostic.attempts;
        {
            battery_snapshot_t b;
            battery_get_snapshot(&b);
            diagnostic.before_mv = !b.usb_present && history_level(&b, rt_tick_get()) >= 0 ?
                                  b.voltage_mv : 0;
            diagnostic.wake_mv = 0;
        }
        device_log_event(LOG_SLEEP_START,0,0,0);
        device_log_flush();
        power_history_break();
        prepare_started = native_ms();
        time_parked = true;
        frontlight_set_suspended(true);
        native_input_clear();
        /* Finish the old frame before allowing the system wallpaper frame. */
    }

    if (state == POWER_PREPARING)
    {
        /* Close idle LAN sockets before suspending the network beneath them.
         * Accepted requests hold the sleep guard until their response drains. */
        if (!portal_prepare_sleep()) return;
        power_peripheral_t peripheral;
        rt_err_t result = peripherals_prepare(&peripheral, false);
        if (result == -RT_EBUSY)
        {
            /* A radio may defer the handoff while its current owner is busy.
             * Release the prepare hold and rearm the normal inactivity timer. */
            if ((peripheral == PERIPHERAL_BLUETOOTH && !bt_suspending)
#if defined(RT_USING_WIFI) && defined(RT_WLAN_DEVICE_STA_NAME)
                || (peripheral == PERIPHERAL_WLAN && !wlan_suspending)
#endif
            )
            {
                diagnostic.block = peripheral_block[peripheral];
                epd_power_policy_activity(&policy, native_ms());
                resume_locked(false);
                return;
            }
        }
        else if (result != RT_EOK)
        {
            prepare_failed(peripheral_block[peripheral], peripheral_names[peripheral], result);
            return;
        }
        if (!board_pm_display_idle()) return;
        /* Keep the confirmed lock frame instead of flashing it again. */
        wallpaper = (native_lock_frame_ready() && board_pm_display_succeeded()) ||
                    native_cover(FACE_STANDBY);
        if (!wallpaper) {
            prepare_failed(PD_WALLPAPER, "wallpaper", -RT_ERROR);
            return;
        }
        state = POWER_DRAINING;
    }
    if (state != POWER_DRAINING || !board_pm_display_idle()) return;
    if (!board_pm_display_succeeded())
    {
        prepare_failed(PD_DISPLAY, "display", -RT_ERROR);
        return;
    }

    power_peripheral_t peripheral;
    rt_err_t peripheral_result = peripherals_prepare(&peripheral, false);
    if (peripheral_result == -RT_EBUSY) return;
    if (peripheral_result != RT_EOK)
    {
        prepare_failed(peripheral_block[peripheral], peripheral_names[peripheral], peripheral_result);
        return;
    }

    frontlight_snapshot_t light;
    frontlight_get(&light);
    if (light.available && (!light.output_valid || light.output_pending || light.output_percent)) return;
    /* commit and acquire share the guard's interrupt-protected boundary. An
     * interrupt after this check leaves a wake event for the following wait. */
    if (board_pm_key_pressed() || key_wakeup) return;
    sleep_guard_snapshot(&guard);
    if (guard.held_count || !storage_set_sleep(true)) return;
    if (!sleep_guard_commit())
    {
        sleep_guard_snapshot(&guard);
        if (guard.state != SLEEP_GUARD_PREPARING) resume_locked(false);
        return;
    }
    key_line_irq = false;
    state = POWER_ASLEEP;
    (void)board_pm_tf_maybe_power_down(true);
    if (!board_pm_set_system_sleep(true))
    {
        if (key_line_irq || key_wakeup || board_pm_key_pressed()) resume_locked(false);
        else prepare_failed(PD_BOARD, "board", -RT_ERROR);
    }
    else
    {
        epd_standby_sleep(&standby, native_ms());
        board_pm_get_stats(&sleep_entry);
        sleep_committed = diagnostic.entered = true;
        diagnostic.delay_s = native_elapsed(locked_at) / 1000u;
        diagnostic.tf_off = board_pm_tf_is_silent_powered_off();
        if (manual_sleep) rt_kprintf("sys_sleep: sleep enabled\n");
        manual_sleep = false;
        ui_run_active(false);
    }
}

#if defined(RT_USING_FINSH) && defined(EPD_DEBUG_CONSOLE)
static void sys_sleep(int argc, char **argv)
{
    (void)argv;
    if (argc != 1)
    {
        rt_kprintf("usage: sys_sleep\n");
        return;
    }
    rt_base_t level = rt_hw_interrupt_disable();
    const char *message = !initialized ? "not ready" :
        state == POWER_ASLEEP ? "already asleep" :
        state != POWER_ACTIVE || sleep_requested ? "in progress" : NULL;
    if (!message) sleep_requested = true;
    rt_hw_interrupt_enable(level);
    rt_kprintf("sys_sleep: %s\n", message ? message : "requested");
    if (!message) epd_power_notify();
}
MSH_CMD_EXPORT(sys_sleep, Show sleep wallpaper and request system sleep);

#endif

uint32_t epd_power_next_delay(uint32_t delay)
{
    if (shutdown_state >= SHUTDOWN_PERIPHERALS)
        return delay < 100u ? delay : 100u;
    if (state == POWER_ASLEEP)
    {
        uint32_t remaining = epd_standby_delay(&standby, native_ms());
        if (remaining < delay) delay = remaining;
    }
    if (state == POWER_ACTIVE && !board_power_pending())
    {
        uint32_t remaining = epd_power_policy_delay(&policy, native_ms());
        if (remaining < delay) delay = remaining;
    }
    if ((board_power_pending() || storage_release_requested() || storage_changing() ||
         (state != POWER_ACTIVE && state != POWER_ASLEEP)) &&
        delay > 20u) delay = 20u;
#ifdef EPD_FOREGROUND_STANDBY
    if (state == POWER_ACTIVE && !native_busy() &&
        !(epd_audio_is_active() || tts_busy()))
    {
        uint32_t wait_ms = 0u;
        if (bsp_touch_disabled() && !epd_lock_active())
        {
            uint32_t idle = native_elapsed(last_activity);
            uint32_t quiet = native_elapsed(standby_quiet_since);
            uint32_t backoff = 0u;
            if (idle < FOREGROUND_STANDBY_IDLE_MS) wait_ms = FOREGROUND_STANDBY_IDLE_MS - idle;
            if (quiet < TOUCH_STANDBY_QUIET_MS && TOUCH_STANDBY_QUIET_MS - quiet > wait_ms)
                wait_ms = TOUCH_STANDBY_QUIET_MS - quiet;
            if (standby_backoff_active(&backoff) && backoff > wait_ms)
                wait_ms = backoff;
            if (!wait_ms && (!app_service_workers_idle() || !epd_compute_idle()))
                wait_ms = TOUCH_STANDBY_BUSY_BACKOFF_MS;
        }
        else if (!bsp_touch_disabled() && board_pm_touch_poll_standby_enabled())
        {
            uint32_t idle = native_elapsed(last_activity);
            uint32_t quiet = native_elapsed(standby_quiet_since);
            uint32_t backoff = 0u;
            uint32_t idle_limit = TOUCH_STANDBY_IDLE_MS;
            if (idle < idle_limit) wait_ms = idle_limit - idle;
            if (quiet < TOUCH_STANDBY_QUIET_MS && TOUCH_STANDBY_QUIET_MS - quiet > wait_ms)
                wait_ms = TOUCH_STANDBY_QUIET_MS - quiet;
            if (standby_backoff_active(&backoff) && backoff > wait_ms)
                wait_ms = backoff;
            if (!wait_ms && (!app_service_workers_idle() || !epd_compute_idle()))
                wait_ms = TOUCH_STANDBY_BUSY_BACKOFF_MS;
        }
        if (wait_ms && wait_ms < delay) delay = wait_ms;
    }
#endif
    delay = frontlight_next_delay(delay);
    return delay;
}

static bool foreground_standby_allowed(uint32_t delay)
{
#ifdef EPD_FOREGROUND_STANDBY
    if (delay < FOREGROUND_STANDBY_MIN_WAIT_MS || !bsp_touch_disabled() ||
        state != POWER_ACTIVE || shutdown_state != SHUTDOWN_IDLE ||
        (epd_audio_is_active() || tts_busy()) ||
        storage_changing() || storage_release_requested() ||
        epd_lock_active() || native_busy() ||
        native_elapsed(last_activity) < FOREGROUND_STANDBY_IDLE_MS ||
        native_elapsed(standby_quiet_since) < TOUCH_STANDBY_QUIET_MS ||
        standby_backoff_active(NULL) ||
        !btpan_is_standby_idle()) return false;

    frontlight_snapshot_t light;
    frontlight_get(&light);
    if (light.available && (!light.output_valid || light.output_pending || light.output_percent))
        return false;

    sleep_guard_snapshot_t guard;
    sleep_guard_snapshot(&guard);
    return !guard.held_count && can_prepare(&guard) && board_pm_display_idle() &&
           app_service_workers_idle() && epd_compute_idle();
#else
    (void)delay;
    return false;
#endif
}

static bool touch_standby_allowed(uint32_t delay)
{
#ifdef EPD_FOREGROUND_STANDBY
    if (!board_pm_touch_poll_standby_enabled() || delay < TOUCH_STANDBY_MIN_DELAY_MS ||
        bsp_touch_disabled() || !bsp_touch_ft5446_active() ||
        state != POWER_ACTIVE || shutdown_state != SHUTDOWN_IDLE ||
        (epd_audio_is_active() || tts_busy()) ||
        storage_changing() || storage_release_requested() ||
        native_busy() ||
        native_elapsed(last_activity) < (TOUCH_STANDBY_IDLE_MS) ||
        native_elapsed(standby_quiet_since) < TOUCH_STANDBY_QUIET_MS ||
        standby_backoff_active(NULL) ||
        !btpan_is_standby_idle() || !app_service_workers_idle() || !epd_compute_idle())
        return false;
#if defined(RT_USING_WIFI) && defined(RT_WLAN_DEVICE_STA_NAME)
    wlan_radio_status_t wifi;
    if (wlan_service_radio_status(&wifi) == RT_EOK && wifi.enabled) return false;
#endif
    frontlight_snapshot_t light;
    frontlight_get(&light);
    if (light.available && (!light.output_valid || light.output_pending || light.output_percent))
        return false;

    sleep_guard_snapshot_t guard;
    sleep_guard_snapshot(&guard);
    return !guard.held_count && can_prepare(&guard) && board_pm_display_idle();
#else
    (void)delay;
    return false;
#endif
}

#ifdef EPD_FOREGROUND_STANDBY
/* True when the system is idle and only waiting out the brief standby settle
 * window (or panel discharge) before entering DEEP standby, so keeping 48 MHz
 * avoids a wasted 240 MHz PLL ramp right before DEEP sleep. */
static bool standby_imminent(uint32_t delay)
{
    if (state != POWER_ACTIVE || shutdown_state != SHUTDOWN_IDLE ||
        (epd_audio_is_active() || tts_busy()) || storage_changing() || storage_release_requested() ||
        native_busy() ||
        standby_backoff_active(NULL) ||
        !btpan_is_standby_idle() || !app_service_workers_idle() || !epd_compute_idle())
        return false;
    bool fg_mode = bsp_touch_disabled() && !epd_lock_active() &&
                   delay >= FOREGROUND_STANDBY_MIN_WAIT_MS;
    bool touch_mode = !bsp_touch_disabled() && board_pm_touch_poll_standby_enabled() &&
                      bsp_touch_ft5446_active() && delay >= TOUCH_STANDBY_MIN_DELAY_MS;
    if (!fg_mode && !touch_mode) return false;
#if defined(RT_USING_WIFI) && defined(RT_WLAN_DEVICE_STA_NAME)
    if (touch_mode)
    {
        wlan_radio_status_t wifi;
        if (wlan_service_radio_status(&wifi) == RT_EOK && wifi.enabled) return false;
    }
#endif
    frontlight_snapshot_t light;
    frontlight_get(&light);
    if (light.available && (!light.output_valid || light.output_pending || light.output_percent))
        return false;
    sleep_guard_snapshot_t guard;
    sleep_guard_snapshot(&guard);
    return !guard.held_count && can_prepare(&guard);
}
#endif

void epd_power_wait(uint32_t delay)
{
    static uint8_t no_wait_streak;
    rt_uint32_t events = 0;
    /* Consume an already-pending wake without paying PM/I2C transition cost. */
    if (rt_event_recv(&wake_event, WAKE_EVENT_WORK | WAKE_EVENT_IDLE,
        RT_EVENT_FLAG_OR | RT_EVENT_FLAG_CLEAR, RT_WAITING_NO, &events) == RT_EOK)
    {
        if ((events & WAKE_EVENT_WORK) && state == POWER_ACTIVE && shutdown_state == SHUTDOWN_IDLE)
            ui_run_active(true);
        if ((events & WAKE_EVENT_WORK) || !board_pm_display_idle() ||
            state != POWER_ACTIVE || shutdown_state != SHUTDOWN_IDLE)
        {
            /* Bound back-to-back non-blocking UI iterations so a busy UI
             * producer cannot permanently starve priority >= 20 workers/shell. */
            if (++no_wait_streak >= 8u)
            {
                no_wait_streak = 0;
                rt_thread_delay(1);
            }
            return;
        }
    }
    no_wait_streak = 0;

    if (delay < TOUCH_STANDBY_MIN_DELAY_MS)
        standby_quiet_since = native_ms();

    /* Drop panel PMIC from hot standby (~150 uA) to cold sleep (~10 uA) once
     * the post-interaction window has elapsed and the display is idle. */
    if (state == POWER_ACTIVE && shutdown_state == SHUTDOWN_IDLE)
    {
        uint32_t panel_idle_ms = TOUCH_STANDBY_IDLE_MS;
#ifdef EPD_FOREGROUND_STANDBY
        if (bsp_touch_disabled()) panel_idle_ms = FOREGROUND_STANDBY_IDLE_MS;
#endif
        if (native_elapsed(last_activity) >= panel_idle_ms &&
            board_pm_display_idle())
        {
            board_pm_panel_sleep();
        }
    }

    if (foreground_standby_allowed(delay))
    {
        bool standby = board_pm_set_foreground_standby(true);
        if (standby)
        {
            ui_run_active(false);
            uint32_t started = native_ms();
            uint32_t non_aon = board_pm_non_aon_snapshot();
            for (;;)
            {
                uint32_t remaining = delay;
                if (delay != UINT32_MAX)
                {
                    uint32_t elapsed = native_elapsed(started);
                    if (elapsed >= delay) break;
                    remaining = delay - elapsed;
                }
                if (remaining < FOREGROUND_STANDBY_MIN_WAIT_MS) break;
                (void)board_pm_tf_maybe_power_down(false);
                uint32_t slice = remaining > FOREGROUND_STANDBY_MAX_WAIT_MS ?
                                 FOREGROUND_STANDBY_MAX_WAIT_MS : remaining;
                uint32_t tf_rem = board_pm_tf_poweroff_remaining_ms();
                if (tf_rem != UINT32_MAX && tf_rem < slice)
                    slice = tf_rem < FOREGROUND_STANDBY_MIN_WAIT_MS ?
                            FOREGROUND_STANDBY_MIN_WAIT_MS : tf_rem;
                rt_err_t wait_err = rt_event_recv(&wake_event, WAKE_EVENT_WORK,
                    RT_EVENT_FLAG_OR | RT_EVENT_FLAG_CLEAR,
                    rt_tick_from_millisecond(slice), &events);
                if (wait_err == RT_EOK) break;
                if (board_pm_key_pressed() || !bsp_touch_disabled() ||
                    (epd_audio_is_active() || tts_busy()) ||
                    board_pm_non_aon_snapshot() != non_aon ||
                    !app_service_workers_idle() || !epd_compute_idle()) break;
            }
            (void)board_pm_set_foreground_standby(false);
            ui_run_active(true);
            standby_quiet_since = native_ms();
            return;
        }
#ifdef EPD_FOREGROUND_STANDBY
        standby_backed_off = true;
        standby_backoff_since = native_ms();
        standby_quiet_since = standby_backoff_since;
        if (delay > TOUCH_STANDBY_BUSY_BACKOFF_MS) delay = TOUCH_STANDBY_BUSY_BACKOFF_MS;
#endif
    }

#ifdef EPD_FOREGROUND_STANDBY
    if (touch_standby_allowed(delay))
    {
        rt_err_t poll_err = bsp_touch_ft5446_set_poll_standby(true, false);
        if (poll_err == -RT_EBUSY)
        {
            /* A finger arrived during transition; stay active and process it. */
            last_activity = native_ms();
            standby_quiet_since = last_activity;
            return;
        }
        if (poll_err == RT_EOK)
        {
            bool touch_woke = false;
            bool deep_on = board_pm_set_touch_poll_standby(true);
            if (deep_on)
            {
                ui_run_active(false);
                uint32_t started = native_ms();
                uint32_t non_aon = board_pm_non_aon_snapshot();
                for (;;)
                {
                    uint32_t remaining = delay;
                    if (delay != UINT32_MAX)
                    {
                        uint32_t elapsed = native_elapsed(started);
                        if (elapsed >= delay) break;
                        remaining = delay - elapsed;
                    }
                    if (remaining < FOREGROUND_STANDBY_MIN_WAIT_MS) break;
                    (void)board_pm_tf_maybe_power_down(false);
                    uint32_t slice = remaining > FOREGROUND_STANDBY_MAX_WAIT_MS ?
                                     FOREGROUND_STANDBY_MAX_WAIT_MS : remaining;
                    uint32_t tf_rem = board_pm_tf_poweroff_remaining_ms();
                    if (tf_rem != UINT32_MAX && tf_rem < slice)
                        slice = tf_rem < FOREGROUND_STANDBY_MIN_WAIT_MS ?
                                FOREGROUND_STANDBY_MIN_WAIT_MS : tf_rem;
                    rt_err_t wait_err = rt_event_recv(&wake_event, WAKE_EVENT_WORK,
                        RT_EVENT_FLAG_OR | RT_EVENT_FLAG_CLEAR,
                        rt_tick_from_millisecond(slice), &events);
                    /* Always sample touch BEFORE exiting on wake_event so a
                     * concurrent background wakeup can never mask a live finger. */
                    if (bsp_touch_ft5446_poll_contact())
                    {
                        touch_woke = true;
                        break;
                    }
                    if (wait_err == RT_EOK || board_pm_key_pressed() ||
                        (epd_audio_is_active() || tts_busy()) ||
                        !board_pm_touch_poll_standby_enabled() ||
                        board_pm_non_aon_snapshot() != non_aon ||
                        !app_service_workers_idle() || !epd_compute_idle())
                        break;
                }
                (void)board_pm_set_touch_poll_standby(false);
                ui_run_active(true);
            }
            else if (bsp_touch_ft5446_poll_contact())
            {
                touch_woke = true;
            }
            (void)bsp_touch_ft5446_set_poll_standby(false, touch_woke);
            standby_quiet_since = native_ms();
            if (touch_woke)
            {
                last_activity = standby_quiet_since;
                return;
            }
            if (deep_on) return;
            standby_backed_off = true;
            standby_backoff_since = standby_quiet_since;
            if (delay > TOUCH_STANDBY_BUSY_BACKOFF_MS) delay = TOUCH_STANDBY_BUSY_BACKOFF_MS;
        }
    }

    bool armed_svc = false, armed_comp = false;
    if (state == POWER_ACTIVE && shutdown_state == SHUTDOWN_IDLE &&
        !native_busy() &&
        delay >= TOUCH_STANDBY_MIN_DELAY_MS)
    {
        if (!app_service_workers_idle())
        {
            armed_svc = app_service_arm_idle_notify(standby_idle_notify);
            if (!armed_svc) return;
        }
        if (!epd_compute_idle())
        {
            armed_comp = epd_compute_arm_idle_notify(standby_idle_notify);
            if (!armed_comp)
            {
                if (armed_svc) (void)app_service_arm_idle_notify(RT_NULL);
                return;
            }
        }
    }
#endif

#ifdef EPD_FOREGROUND_STANDBY
    if (state == POWER_ACTIVE && shutdown_state == SHUTDOWN_IDLE &&
        !board_pm_panel_clock_owned() && !standby_imminent(delay))
    {
        ui_run_active(true);
    }
#else
    if (state == POWER_ACTIVE && shutdown_state == SHUTDOWN_IDLE &&
        !board_pm_panel_clock_owned())
    {
        ui_run_active(true);
    }
#endif

    rt_int32_t timeout = delay == UINT32_MAX ? RT_WAITING_FOREVER :
        delay ? rt_tick_from_millisecond(delay) : 1;
    rt_err_t wait_err = rt_event_recv(&wake_event, WAKE_EVENT_WORK | WAKE_EVENT_IDLE,
        RT_EVENT_FLAG_OR | RT_EVENT_FLAG_CLEAR, timeout, &events);
#ifdef EPD_FOREGROUND_STANDBY
    if (armed_svc) (void)app_service_arm_idle_notify(RT_NULL);
    if (armed_comp) (void)epd_compute_arm_idle_notify(RT_NULL);
#endif
    if (wait_err == RT_EOK && (events & WAKE_EVENT_WORK) &&
        state == POWER_ACTIVE && shutdown_state == SHUTDOWN_IDLE)
    {
        ui_run_active(true);
    }
}
