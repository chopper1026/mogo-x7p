/* SPDX-License-Identifier: Apache-2.0 */
#include "frontlight.h"
#include "epd_panel_pm.h"
#include "frontlight_store.h"
#include "storage_internal.h"
#include "system_reset_guard.h"
#include "board_service.h"
#include <rtdevice.h>
#include <rtm.h>
#include "drv_lcd.h"
#include <string.h>

#define FRONTLIGHT_DEFAULT_PERCENT 0u

static frontlight_snapshot_t state;
static frontlight_mode_t preview_mode;
static bool transient_preview;
static bool baseline_lost, rollback_pending, process_scheduled;
static rt_tick_t last_access;
static bool light_window, light_start_pending;
static rt_tick_t light_started;
static uint32_t applied_load;
static bool admission_failed;

#define FRONTLIGHT_WINDOW_MS 3000
#define FRONTLIGHT_RETRY_MS 100

static void cancel_window(void)
{
    light_window = light_start_pending = false;
}

static bool window_expired(void)
{
    return light_window && !light_start_pending &&
        (rt_tick_t)(rt_tick_get() - light_started) >=
        (rt_tick_t)rt_tick_from_millisecond(FRONTLIGHT_WINDOW_MS);
}

static uint8_t quantize(uint8_t percent)
{
    if (percent > 100) percent = 100;
    return percent;
}

static void update_target(void)
{
    if (!state.preference_valid || !state.committed_percent || state.suspended || window_expired())
        cancel_window();
    state.desired_percent = state.suspended ? 0 : state.locked ?
        (light_window ? state.committed_percent : 0) :
        (state.previewing ? state.preview_percent : state.committed_percent);
}

static bool device_read_q8(rt_device_t device, uint16_t *q8)
{
    return rt_device_control(device, FRONTLIGHT_CTRL_GET_Q8, q8) == RT_EOK &&
           *q8 <= FRONTLIGHT_Q8_MAX && (!*q8 || *q8 >= FRONTLIGHT_Q8_ONE / 2u);
}

/* Advance by successful samples, never by wall time since the tap. A busy
 * panel or a late first dispatch must not consume the entire transition.
 * The board already maps the perceptual percentage through its gamma LUT. */
enum { FADE_STEPS = 32, FADE_DURATION_MS = 300 };

/* Critically damped step response f(t) = 1 - (1+t)exp(-t). Sample
 * round(32768*f(3*i/32)/f(3)) so the existing 300 ms power deadlines
 * are exact. Restart from the last applied Q8 sample with zero velocity
 * on reversal. No floating point or residual motion after a retarget. */
static uint16_t fade_sample(uint16_t from, uint8_t to, unsigned step)
{
    static const uint16_t response[FADE_STEPS + 1] = {
        0,169,635,1345,2249,3309,4489,5759,7093,8470,9872,
        11282,12689,14081,15450,16789,18092,19355,20575,21750,22877,
        23955,24985,25967,26901,27787,28627,29421,30172,30881,31548,32177,32768
    };
    uint32_t target = to * FRONTLIGHT_Q8_ONE;
    if (!step || from == target) return from;
    if (step >= FADE_STEPS) return (uint16_t)target;
    uint32_t weight = response[step];
    uint32_t q8 = (from * (32768u - weight) + target * weight + 16384u) >> 15;
    /* The smallest live DAC value is 1. Only the final step may cut HWEN. */
    return (uint16_t)(q8 < FRONTLIGHT_Q8_ONE / 2u ? FRONTLIGHT_Q8_ONE / 2u : q8);
}

/* First sample is immediate. Distribute rounding across the 31 gaps so
 * both the worker and UI fallback spend exactly 300 ms between samples. */
static unsigned fade_delay_ms(unsigned completed)
{
    if (!completed || completed >= FADE_STEPS) return 0;
    return completed * FADE_DURATION_MS / (FADE_STEPS - 1) -
           (completed - 1) * FADE_DURATION_MS / (FADE_STEPS - 1);
}

static struct {
    rt_device_t device;
    bool active;
    uint16_t from_q8, last_q8;
    uint8_t to, step;
} fade;

#ifndef MOGO_HOST
static struct rt_mutex output_lock;
static struct rt_semaphore fade_request;
static struct rt_thread fade_thread;
static uint8_t fade_stack[3072] __attribute__((aligned(8)));
static bool threaded;
static void take_output(void) { if (threaded) rt_mutex_take(&output_lock, RT_WAITING_FOREVER); }
static void give_output(void) { if (threaded) rt_mutex_release(&output_lock); }
#else
static bool threaded = true;
static void take_output(void) {}
static void give_output(void) {}
#endif

static unsigned fade_step(void)
{
    take_output();
    if (fade.active) {
        uint16_t value = fade_sample(fade.from_q8, fade.to, ++fade.step);
        if (value != fade.last_q8 &&
            rt_device_control(fade.device, FRONTLIGHT_CTRL_SET_Q8, &value) != RT_EOK)
            fade.active = false; /* The UI re-reads the driver and retries. */
        else {
            fade.last_q8 = value;
            fade.active = value != fade.to * FRONTLIGHT_Q8_ONE;
        }
    }
    unsigned delay = fade.active ? fade_delay_ms(fade.step) : 0;
    give_output();
    return delay;
}

#ifndef MOGO_HOST
static void fade_worker(void *arg)
{
    (void)arg;
    for (;;) {
        rt_sem_take(&fade_request, RT_WAITING_FOREVER);
        unsigned delay;
        while ((delay = fade_step()) != 0) rt_thread_mdelay(delay);
    }
}

static void start_worker(void)
{
    /* Outrank the UI (10) during short I2C writes. No on-demand allocation
     * under book/image memory pressure. If startup fails, the UI steps it. */
    if (rt_mutex_init(&output_lock, "flout", RT_IPC_FLAG_PRIO) != RT_EOK ||
        rt_sem_init(&fade_request, "flreq", 0, RT_IPC_FLAG_PRIO) != RT_EOK ||
        rt_thread_init(&fade_thread, "flfade", fade_worker, RT_NULL, fade_stack,
                       sizeof fade_stack, 8, 10) != RT_EOK) return;
    threaded = rt_thread_startup(&fade_thread) == RT_EOK;
}
#endif

static bool ramp_pending(rt_device_t device, uint16_t actual_q8, uint8_t target)
{
    if (actual_q8 == target * FRONTLIGHT_Q8_ONE || (!target && board_power_shutdown_low_battery())) {
        fade.active = false;
        return false;
    }
    if (fade.active && fade.to == target && fade.last_q8 == actual_q8) return true;
    /* Normal slider motion while already lit remains direct. A slider that
     * crosses zero, including a transient preview, uses the same ramp. */
    if (actual_q8 && target && (!fade.active || (state.previewing && transient_preview))) {
        fade.active = false;
        return false;
    }
    bool start = !fade.active;
    fade.from_q8 = fade.last_q8 = actual_q8;
    fade.to = target;
    fade.step = 0;
    fade.device = device;
    fade.active = true;
#ifndef MOGO_HOST
    if (start && threaded) rt_sem_release(&fade_request);
#else
    (void)start;
#endif
    return true;
}

/* Retain the standalone device across the ramp. This also excludes the
 * SDK's display-on callback replaying a stale brightness mid-transition.
 * Release it on the next UI sample before syncing the final LCD record. */
static bool access_locked(bool apply)
{
    last_access = rt_tick_get();
    process_scheduled = true;
    rt_device_t device = fade.device ? fade.device : rt_device_find("lcdlight");
    state.available = device != RT_NULL;
    state.output_valid = false;
    state.output_pending = true;
    state.hardware_status = FRONTLIGHT_HW_NO_DEVICE;
    if (!device) return false;
    state.hardware_status = FRONTLIGHT_HW_OPEN_ERROR;
    if (!fade.device && rt_device_open(device, RT_DEVICE_OFLAG_RDWR) != RT_EOK) return false;

    uint16_t actual_q8 = 0;
    bool read_ok = device_read_q8(device, &actual_q8);
    state.hardware_status = read_ok ? FRONTLIGHT_HW_READY : FRONTLIGHT_HW_READ_ERROR;
    bool mode_ok = true;
    frontlight_mode_t actual_mode = FRONTLIGHT_MIXED;
    mode_ok = rt_device_control(device, FRONTLIGHT_CTRL_GET_MODE, &actual_mode) == RT_EOK &&
              (unsigned)actual_mode < FRONTLIGHT_MODE_COUNT;
    state.mode_available = mode_ok;
    frontlight_mode_t target_mode = state.previewing ? preview_mode : state.mode;
    if (apply && mode_ok && actual_mode != target_mode)
        mode_ok = rt_device_control(device, FRONTLIGHT_CTRL_SET_MODE, &target_mode) == RT_EOK;
    bool ramp = apply && mode_ok && read_ok && ramp_pending(device, actual_q8, state.desired_percent);
    if (apply && (!read_ok || !mode_ok)) fade.active = false;
    uint16_t target_q8 = state.desired_percent * FRONTLIGHT_Q8_ONE;
    if (apply && mode_ok && !ramp && (read_ok ? actual_q8 != target_q8 : state.suspended))
    {
        uint8_t command = state.desired_percent;
        if (rt_device_write(device, 0, &command, 1) != 1)
            state.hardware_status = FRONTLIGHT_HW_WRITE_ERROR;
        else if (!device_read_q8(device, &actual_q8))
            state.hardware_status = FRONTLIGHT_HW_READ_ERROR;
        else
            state.hardware_status = actual_q8 == target_q8 ?
                FRONTLIGHT_HW_READY : FRONTLIGHT_HW_MISMATCH;
    }
    if (!mode_ok) state.hardware_status = FRONTLIGHT_HW_WRITE_ERROR;
    if (!fade.active) {
        fade.device = RT_NULL;
        if (rt_device_close(device) != RT_EOK)
            state.hardware_status = FRONTLIGHT_HW_CLOSE_ERROR;
    }
    if (state.hardware_status != FRONTLIGHT_HW_READY) return false;
    uint8_t actual = frontlight_percent_from_q8(actual_q8);
    /* The SDK SET_BRIGHTNESS message reopens lcdlight and wakes the LCD.
     * Do not queue stale intensities behind the finger or race a direct
     * panel scan (invisible to SDK GET_BUSY). Retry via frontlight_process. */
    bool pending = apply && (ramp || (state.previewing && transient_preview) || !epd_panel_idle());
    if (apply && !pending)
    {
        rt_device_t lcd = rt_device_find("lcd");
        uint8_t recorded = 0;
        bool busy = true;
        /* The LCD callback opens the standalone lcdlight device itself.
         * Synchronize only after closing it. During a scan, keep the verified
         * output and its light deadline; process() retries the LCD record at
         * the normal cadence. Pending synchronization still prevents sleep. */
        if (!lcd ||
            rt_device_control(lcd, RTGRAPHIC_CTRL_GET_BUSY, &busy) != RT_EOK ||
            (!busy &&
             (rt_device_control(lcd, RTGRAPHIC_CTRL_GET_BRIGHTNESS, &recorded) != RT_EOK ||
              (recorded != actual &&
               rt_device_control(lcd, RTGRAPHIC_CTRL_SET_BRIGHTNESS, &actual) != RT_EOK))))
        {
            state.hardware_status = FRONTLIGHT_HW_WRITE_ERROR;
            return false;
        }
        pending = busy;
    }
    state.output_percent = actual;
    state.output_valid = true;
    state.output_pending = pending;
    if (apply && light_window && light_start_pending && actual)
    {
        light_started = rt_tick_get();
        light_start_pending = false;
    }
    return true;
}

static bool access_output(bool apply)
{
    take_output();
    bool ok = access_locked(apply);
    give_output();
    return ok;
}

static void adopt_output(void)
{
    state.committed_percent = state.output_percent;
    state.preview_percent = state.output_percent;
    state.preference_valid = true;
    update_target();
}

static void adopt_startup_output(void)
{
    /* Cold boot holds the frontlight off while its preference is unknown.
     * A later missing record must still select the first-use default. */
    if (state.output_percent == 0)
    {
        baseline_lost = true;
        return;
    }
    adopt_output();
}

void frontlight_init(void)
{
    if (state.initialized) return;
#ifndef MOGO_HOST
    start_worker();
#endif
    state.initialized = true;
    frontlight_reload();
}

frontlight_store_status_t frontlight_reload(void)
{
    if (!state.initialized) return FRONTLIGHT_STORE_UNINITIALIZED;
    if (frontlight_store_load()) return FRONTLIGHT_STORE_PENDING;
    frontlight_store_snapshot_t saved;
    frontlight_store_get(&saved);
    return saved.pending ? FRONTLIGHT_STORE_PENDING : saved.failed ? FRONTLIGHT_STORE_SAVE_ERROR : FRONTLIGHT_STORE_IO_ERROR;
}

static void process_storage(void)
{
    frontlight_store_snapshot_t saved;
    frontlight_store_get(&saved);
    state.store_status = admission_failed || saved.failed ? FRONTLIGHT_STORE_SAVE_ERROR : saved.status;
    if (!saved.load_revision || saved.load_revision == applied_load) return;
    applied_load = saved.load_revision;
    if (saved.load_revision != saved.revision) return;
    state.previewing = false;
    if (saved.status == FRONTLIGHT_STORE_READY) {
        state.committed_percent = saved.percent;
        state.mode = saved.mode;
        state.preference_valid = true;
    } else if (saved.status == FRONTLIGHT_STORE_MISSING && !state.preference_valid) {
        state.committed_percent = FRONTLIGHT_DEFAULT_PERCENT;
        state.mode = FRONTLIGHT_MIXED;
        state.preference_valid = true;
    }
    state.preview_percent = state.committed_percent;
    update_target();
    bool output_ok = false;
    if (!state.preference_valid && !baseline_lost) {
        output_ok = access_output(false);
        if (output_ok) adopt_startup_output();
    }
    if (state.preference_valid || state.locked || state.suspended) {
        if (!state.preference_valid) baseline_lost = true;
        output_ok = access_output(true);
    }
    if (saved.status == FRONTLIGHT_STORE_MISSING && state.preference_valid && output_ok)
        admission_failed = !frontlight_store_save(state.committed_percent, state.mode);
}

frontlight_save_status_t frontlight_save_status(void)
{
    frontlight_store_snapshot_t saved;
    frontlight_store_get(&saved);
    if (saved.pending) return FRONTLIGHT_SAVE_PENDING;
    return admission_failed || saved.failed ? FRONTLIGHT_SAVE_FAILED : FRONTLIGHT_SAVE_OK;
}
RTM_EXPORT(frontlight_save_status);

void frontlight_get(frontlight_snapshot_t *out)
{
    if (!out) return;
    *out = state;
    frontlight_store_snapshot_t saved;
    frontlight_store_get(&saved);
    out->store_status = admission_failed || saved.failed ? FRONTLIGHT_STORE_SAVE_ERROR : saved.status;
}

static bool preview(uint8_t percent, frontlight_mode_t mode, bool transient)
{
    if (!state.initialized || !state.preference_valid || state.locked || state.suspended) return false;
    preview_mode = mode;
    transient_preview = transient;
    state.previewing = true;
    state.preview_percent = quantize(percent);
    update_target();
    if (access_output(true)) return true;
    frontlight_hardware_status_t failure = state.hardware_status;
    frontlight_cancel_preview();
    /* Keep the failed operation visible even when rollback succeeded. */
    if (state.output_valid) state.hardware_status = failure;
    return false;
}

bool frontlight_preview(uint8_t percent)
{
    return preview(percent, state.mode, true);
}

bool frontlight_preview_mode(frontlight_mode_t mode)
{
    if (!state.mode_available || (unsigned)mode >= FRONTLIGHT_MODE_COUNT) return false;
    return preview(state.committed_percent, mode, true);
}

void frontlight_cancel_preview(void)
{
    state.previewing = false;
    state.preview_percent = state.committed_percent;
    update_target();
    if (state.initialized && (state.preference_valid || state.locked || state.suspended || rollback_pending))
        if (access_output(true) && !state.locked) rollback_pending = false;
}

bool frontlight_commit(uint8_t percent)
{
    if (!state.initialized || state.suspended || board_power_pending() || system_reset_blocks_apps() ||
        storage_changing() || storage_release_requested()) return false;
    bool known_preference = state.preference_valid;
    if (!known_preference)
    {
        /* An explicit choice can recover from a lost startup baseline. The
         * current readable output is a rollback value for this transaction,
         * and becomes a preference when the new choice is accepted. */
        if (!access_output(false)) return false;
        adopt_output();
    }
    uint8_t candidate = quantize(percent);
    if (state.locked)
    {
        state.previewing = false;
        state.preview_percent = candidate;
        update_target();
        /* A saved preference does not open or renew the temporary light
         * window. A dark lock screen verifies zero while saving its choice. */
        if (light_window) state.desired_percent = candidate;
        if (!access_output(true))
        {
            frontlight_hardware_status_t failure = state.hardware_status;
            frontlight_cancel_preview();
            if (state.output_valid) state.hardware_status = failure;
            goto failed;
        }
    }
    else
    {
        if (!preview(percent, state.mode, false)) goto failed;
        /* Persist the requested endpoint, never an intermediate step. */
    }
    admission_failed = !frontlight_store_save(candidate, state.mode);
    if (admission_failed) {
        frontlight_cancel_preview();
        goto failed;
    }
    state.committed_percent = candidate;
    state.preview_percent = candidate;
    state.previewing = false;
    baseline_lost = false;
    rollback_pending = false;
    update_target();
    return true;
failed:
    if (!known_preference)
    {
        state.preference_valid = false;
        baseline_lost = true;
        rollback_pending = state.output_pending;
    }
    return false;
}

bool frontlight_set_mode(frontlight_mode_t mode)
{
    if (!state.initialized || !state.preference_valid || !state.mode_available ||
        state.suspended || (unsigned)mode >= FRONTLIGHT_MODE_COUNT) return false;
    if (mode == state.mode) return frontlight_commit(state.committed_percent);
    frontlight_mode_t previous = state.mode;
    state.mode = mode;
    if (frontlight_commit(state.committed_percent)) return true;
    frontlight_hardware_status_t failure = state.hardware_status;
    state.mode = previous;
    frontlight_cancel_preview();
    if (state.output_valid) state.hardware_status = failure;
    return false;
}

void frontlight_set_locked(bool locked)
{
    if (state.locked == locked) return;
    if (locked && state.initialized && !state.suspended && !state.preference_valid && !baseline_lost)
    {
        if (access_output(false)) adopt_startup_output();
        else baseline_lost = true;
    }
    /* Start dimming with the lock frame. The three-second light window
     * belongs only to a wake that leaves the device on the lock screen. */
    cancel_window();
    state.locked = locked;
    frontlight_cancel_preview();
}

void frontlight_set_suspended(bool suspended)
{
    if (state.suspended == suspended) return;
    state.suspended = suspended;
    cancel_window();
    frontlight_cancel_preview();
}

void frontlight_wake(void)
{
    if (!state.initialized || !state.locked || state.suspended ||
        !state.preference_valid || !state.committed_percent) return;
    state.previewing = false;
    state.preview_percent = state.committed_percent;
    light_window = light_start_pending = true;
    update_target();
    access_output(true);
}

static uint32_t remaining_ms(rt_tick_t started, int interval_ms)
{
    rt_tick_t interval = rt_tick_from_millisecond(interval_ms);
    rt_tick_t elapsed = rt_tick_get() - started;
    if (elapsed >= interval) return 0;
    return (uint32_t)(((uint64_t)(interval - elapsed) * 1000u + RT_TICK_PER_SECOND - 1u) /
                      RT_TICK_PER_SECOND);
}

uint32_t frontlight_next_delay(uint32_t default_ms)
{
    if (!state.initialized) return default_ms;
    if (light_window && !light_start_pending)
    {
        uint32_t delay = remaining_ms(light_started, FRONTLIGHT_WINDOW_MS);
        if (delay < default_ms) default_ms = delay;
    }
    if (state.output_pending || light_start_pending)
    {
        int retry = !threaded && fade.active ? fade_delay_ms(fade.step) : FRONTLIGHT_RETRY_MS;
        uint32_t delay = process_scheduled ? remaining_ms(last_access, retry) : 0;
        if (delay < default_ms) default_ms = delay;
    }
    return default_ms;
}

void frontlight_process(void)
{
    if (!state.initialized) return;
    process_storage();
    bool fallback = !threaded && fade.active;
    if (!window_expired() && process_scheduled &&
        remaining_ms(last_access, fallback ? fade_delay_ms(fade.step) : FRONTLIGHT_RETRY_MS)) return;
    if (fallback) fade_step();
    update_target();
    if (state.preference_valid || state.locked || state.suspended || rollback_pending)
    {
        if (!state.preference_valid) baseline_lost = true;
        if (access_output(true) && !state.locked) rollback_pending = false;
    }
    else if (!baseline_lost && access_output(false))
        adopt_startup_output();
}
