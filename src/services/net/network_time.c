/* SPDX-License-Identifier: Apache-2.0 */
#include "system_time_internal.h"
#include "network_time.h"
#include "epd_memory.h"
#include "network.h"
#include "wlan_service.h"
#include "sleep_guard.h"
#include "system_time.h"
#include "battery.h"
#include <lwip/api.h>
#include <lwip/sockets.h>
#include <stdint.h>
#include <string.h>
#include <errno.h>

#define DBG_TAG "net.time"
#define DBG_LVL DBG_INFO
#include <rtdbg.h>

#define NTP_PORT 123
#define NTP_TIMEOUT_MS 5000
#define SYNC_RETRY_MS 30000
#define SYNC_ATTEMPTS 3u
#define NTP_EPOCH_DELTA 2208988800ULL
#define AUTO_SYNC_INTERVAL_SEC (6LL * 3600LL)
#define AUTO_SYNC_BACKWARD_TOLERANCE_SEC (24LL * 3600LL)
#define AUTO_SYNC_RETRY_MS (5u * 60u * 1000u)
#define AUTO_SYNC_BOOT_SETTLE_MS 15000u
#define AUTO_SYNC_BOOT_ATTEMPTS 3u
#define AUTO_SYNC_POLL_MS 10000u

static struct rt_event wakeup;
static rt_thread_t worker;
static bool initializing, event_ready, suspended;
static uint32_t session;
static network_sync_t manual_sync;
static bool auto_dial_pending, auto_attempted;
static unsigned auto_boot_attempts;
static rt_tick_t auto_last_attempt;
static rt_tick_t suspend_started;
static rt_err_t suspend_status = -RT_ERROR;
static sleep_guard_owner_t time_hold = {.id = "network_time"};

/* These short scheduler-locked sections serialize thread-context entry points
 * with the UI's sleep preparation. No DNS, socket or RTC operation runs here. */
static void wake_locked(void)
{
    if (event_ready) rt_event_send(&wakeup, 1);
}

static void suspend_deadline_locked(void)
{
    if (suspend_status == -RT_EBUSY &&
        (rt_tick_t)(rt_tick_get() - suspend_started) >=
        rt_tick_from_millisecond(NETWORK_TIME_SUSPEND_TIMEOUT_MS))
        suspend_status = -RT_ETIMEOUT;
}

static void parked_locked(void)
{
    if (!suspended || initializing) return;
    suspend_deadline_locked();
    if (suspend_status == -RT_EBUSY) suspend_status = RT_EOK;
}

static bool begin_work(uint32_t *current_session)
{
    sleep_guard_snapshot_t guard;
    rt_enter_critical();
    sleep_guard_snapshot(&guard);
    /* Acquiring during PREPARING would cancel the whole sleep attempt. Leave
     * that state untouched; suspend/resume will deliver the next worker event. */
    bool accepted = !initializing && !suspended && guard.state == SLEEP_GUARD_AWAKE &&
                    sleep_guard_acquire(&time_hold);
    *current_session = session;
    if (!accepted) parked_locked();
    rt_exit_critical();
    return accepted;
}

static bool session_current(uint32_t expected)
{
    rt_enter_critical();
    bool current = !suspended && session == expected;
    rt_exit_critical();
    return current;
}

static rt_int32_t finish_work(uint32_t expected, rt_int32_t wait)
{
    rt_enter_critical();
    sleep_guard_release(&time_hold);
    if (suspended)
    {
        parked_locked();
        wait = RT_WAITING_FOREVER;
    }
    else if (session != expected) wait = 0;
    rt_exit_critical();
    return wait;
}

static bool link_snapshot(uint32_t *generation)
{
    network_snapshot_t state;
    network_snapshot(&state);
    *generation = state.generation;
    return state.ready;
}

static bool same_link(uint32_t generation)
{
    uint32_t current;
    return link_snapshot(&current) && current == generation;
}

static bool transaction_current(uint32_t generation, uint32_t token, uint32_t expected)
{
    return session_current(expected) && same_link(generation) &&
           system_time_ntp_current(token) && session_current(expected);
}

/* A private SNTP transaction avoids the SDK client's shared packet/netif state. */
static rt_err_t request_time(uint32_t generation, uint32_t token, uint32_t expected,
                             const ip4_addr_t *local_address, int64_t *utc)
{
    ip_addr_t server_ip;
    struct sockaddr_in address;
    uint32_t request[12] = {0}, response[12];
    rt_err_t result = -RT_ERROR;
    const char *stage = "dns";
    int fd = -1, detail = 0, nonblocking = 1;
    rt_tick_t start;

    if (!transaction_current(generation, token, expected)) goto done;
    /* lwIP retains this call's stack-backed completion state until DNS returns.
     * Keep time_hold throughout; a stop deadline reports failure, not cleanup. */
    detail = netconn_gethostbyname(NETUTILS_NTP_HOSTNAME, &server_ip);
    if (detail != ERR_OK) goto done;
    if (!transaction_current(generation, token, expected)) goto done;

    stage = "socket";
    fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) { detail = errno; goto done; }
    if (!transaction_current(generation, token, expected)) goto done;
    if (ioctlsocket(fd, FIONBIO, &nonblocking) != 0) { detail = errno; goto done; }
    if (!transaction_current(generation, token, expected)) goto done;

    /* Pin the request to the selected address, without retaining a netif pointer. */
    stage = "bind";
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = ip4_addr_get_u32(local_address);
    if (bind(fd, (struct sockaddr *)&address, sizeof(address)) != 0)
    { detail = errno; goto done; }
    if (!transaction_current(generation, token, expected)) goto done;

    stage = "connect";
    address.sin_port = htons(NTP_PORT);
    address.sin_addr.s_addr = ip4_addr_get_u32(ip_2_ip4(&server_ip));
    if (connect(fd, (struct sockaddr *)&address, sizeof(address)) != 0)
    { detail = errno; goto done; }
    if (!transaction_current(generation, token, expected)) goto done;

    /* VN=4, mode=client. The server must echo this transaction's transmit stamp. */
    request[0] = htonl(0x23000000u);
    request[10] = htonl((uint32_t)(NTP_EPOCH_DELTA + SYSTEM_TIME_MIN_UTC + generation));
    request[11] = htonl(rt_tick_get());
    stage = "send";
    if (send(fd, request, sizeof(request), 0) != (int)sizeof(request))
    { detail = errno; goto done; }

    stage = "receive";
    result = -RT_ETIMEOUT;
    start = rt_tick_get();
    while (transaction_current(generation, token, expected) &&
           (rt_tick_t)(rt_tick_get() - start) < rt_tick_from_millisecond(NTP_TIMEOUT_MS))
    {
        fd_set readfds;
        struct timeval timeout = {0, 200000};
        FD_ZERO(&readfds);
        FD_SET(fd, &readfds);
        int count = select(fd + 1, &readfds, RT_NULL, RT_NULL, &timeout);
        if (!transaction_current(generation, token, expected)) break;
        if (count < 0)
        {
            if (errno == EINTR) continue;
            detail = errno;
            result = -RT_ERROR;
            break;
        }
        if (!count) continue;
        count = recv(fd, response, sizeof(response), 0);
        if (!transaction_current(generation, token, expected)) break;
        if (count < 0)
        {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) continue;
            detail = errno;
            result = -RT_ERROR;
            break;
        }
        if (count < (int)sizeof(response)) continue;
        uint32_t header = ntohl(response[0]);
        unsigned version = (header >> 27) & 7;
        unsigned stratum = (header >> 16) & 255;
        if ((version != 3 && version != 4) || ((header >> 24) & 7) != 4 ||
            response[6] != request[10] || response[7] != request[11]) continue;
        /* Stratum zero is a server denial/rate-limit response; stop this session. */
        if (!stratum)
        {
            stage = "server-denied";
            result = -RT_EBUSY;
            break;
        }
        if ((header >> 30) == 3 || stratum > 15 || (!response[10] && !response[11])) continue;

        uint64_t seconds = ntohl(response[10]);
        if (seconds < NTP_EPOCH_DELTA) seconds += 1ULL << 32; /* NTP era rollover in 2036. */
        seconds -= NTP_EPOCH_DELTA;
        if (!system_time_utc_valid((int64_t)seconds)) continue;
        *utc = (int64_t)seconds;
        result = RT_EOK;
        break;
    }

done:
    if (fd >= 0) closesocket(fd);
    if (result != RT_EOK && transaction_current(generation, token, expected))
        LOG_W("NTP failed: stage=%s result=%d detail=%d", stage, result, detail);
    return result;
}

network_sync_t network_time_sync_status(void)
{
    rt_enter_critical();
    network_sync_t state = manual_sync;
    rt_exit_critical();
    return state;
}

network_sync_t network_time_sync_now(void)
{
    rt_enter_critical();
    if (manual_sync != SYNC_BUSY) {
        manual_sync = !worker || initializing || suspended ? SYNC_FAILED : SYNC_BUSY;
        if (manual_sync == SYNC_BUSY) wake_locked();
    }
    network_sync_t state = manual_sync;
    rt_exit_critical();
    return state;
}

typedef struct
{
    uint32_t expected;
    uint32_t token;
    bool manual;
} time_wait_ctx_t;

static bool time_wait_cancelled(void *arg)
{
    const time_wait_ctx_t *ctx = (const time_wait_ctx_t *)arg;
    if (!session_current(ctx->expected)) return true;
    return !ctx->manual && !system_time_ntp_current(ctx->token);
}

/* Acquire a temporary STA lease when needed, or reuse an already-ready
 * non-Wi-Fi route. The caller always releases *lease on exit. */
static bool acquire_link(uint32_t expected, uint32_t token, bool manual,
                         wlan_lease_t *lease, uint32_t *generation)
{
    network_snapshot_t route;
    network_snapshot(&route);
    if (route.ready && route.source != NETWORK_WIFI)
    {
        *generation = route.generation;
        return true;
    }
    if (wlan_service_lease_acquire(lease) != RT_EOK) return false;
    time_wait_ctx_t ctx = {.expected = expected, .token = token, .manual = manual};
    if (!wlan_service_lease_wait_ready(lease, 30000, time_wait_cancelled, &ctx) ||
        !link_snapshot(generation))
    {
        wlan_service_lease_release(lease);
        return false;
    }
    return true;
}

static bool auto_sync_due(int64_t now, uint32_t last, unsigned boot_attempts)
{
    if (!system_time_utc_valid(now)) return boot_attempts == 0;
    if (!last) return true;
    if ((int64_t)last > now + AUTO_SYNC_BACKWARD_TOLERANCE_SEC) return true;
    if (now < (int64_t)last) return false;
    return now - (int64_t)last >= AUTO_SYNC_INTERVAL_SEC;
}

static bool low_battery_for_sync(void)
{
    battery_snapshot_t b = {0};
    battery_get_snapshot(&b);
    return b.running && b.percentage_valid && b.percentage < 10 &&
           !(b.usb_present || (b.charge_valid && b.charging));
}

void network_time_auto_process(void)
{
    static bool polled;
    static rt_tick_t last_poll;
    rt_tick_t now_tick = rt_tick_get();
    if (now_tick < rt_tick_from_millisecond(AUTO_SYNC_BOOT_SETTLE_MS)) return;
    if (polled && (rt_tick_t)(now_tick - last_poll) < rt_tick_from_millisecond(AUTO_SYNC_POLL_MS)) return;
    polled = true;
    last_poll = now_tick;

    system_time_settings_t cfg;
    system_time_get_settings(&cfg);
    if (!cfg.automatic) return;
    if (low_battery_for_sync()) return;
    if (!network_ready() && !wlan_service_has_saved_network()) return;

    rt_enter_critical();
    bool skip = !worker || initializing || suspended || manual_sync == SYNC_BUSY ||
                auto_dial_pending || auto_boot_attempts >= AUTO_SYNC_BOOT_ATTEMPTS ||
                (auto_attempted && (rt_tick_t)(now_tick - auto_last_attempt) <
                 rt_tick_from_millisecond(AUTO_SYNC_RETRY_MS));
    unsigned attempts_seen = auto_boot_attempts;
    rt_exit_critical();
    if (skip) return;

    if (!auto_sync_due(system_time_get_utc(), system_time_last_sync(), attempts_seen)) return;

    rt_enter_critical();
    if (worker && !initializing && !suspended && manual_sync != SYNC_BUSY &&
        !auto_dial_pending && auto_boot_attempts < AUTO_SYNC_BOOT_ATTEMPTS)
    {
        auto_dial_pending = true;
        auto_attempted = true;
        auto_last_attempt = now_tick;
        ++auto_boot_attempts;
        wake_locked();
    }
    rt_exit_critical();
}

static void time_worker(void *parameter)
{
    uint32_t generation = 0, sync_token = 0, sync_session = 0;
    unsigned attempts = 0;
    bool synced = false;
    rt_tick_t last_attempt = 0;
    (void)parameter;

    while (1)
    {
        uint32_t events, current_session;
        if (!begin_work(&current_session))
        {
            rt_event_recv(&wakeup, 1, RT_EVENT_FLAG_OR | RT_EVENT_FLAG_CLEAR,
                          RT_WAITING_FOREVER, &events);
            continue;
        }
        rt_enter_critical();
        bool manual = manual_sync == SYNC_BUSY;
        bool auto_dial = !manual && auto_dial_pending;
        if (auto_dial) auto_dial_pending = false;
        rt_exit_critical();

        wlan_lease_t lease = {0};
        uint32_t current = 0;
        bool connected = link_snapshot(&current);
        if (manual)
        {
            connected = acquire_link(current_session, 0, true, &lease, &current);
        }
        else if (auto_dial)
        {
            uint32_t auto_token = system_time_ntp_token();
            if (auto_token)
                connected = acquire_link(current_session, auto_token, false, &lease, &current);
            else
                auto_dial = false;
        }
        bool started = manual && connected && session_current(current_session) && system_time_begin_once();
        uint32_t token = system_time_ntp_token();
        if (current != generation || token != sync_token || current_session != sync_session || auto_dial)
        {
            generation = current;
            sync_token = token;
            sync_session = current_session;
            attempts = 0;
            synced = false;
        }
        bool active = (!manual || (started && system_time_once_pending(token))) && token && connected && !synced && attempts < SYNC_ATTEMPTS;
        network_snapshot_t route;
        network_snapshot(&route);
        ip4_addr_t local_address = {route.address};
        if (active && (!attempts || auto_dial || (rt_tick_t)(rt_tick_get() - last_attempt) >=
                                   rt_tick_from_millisecond(SYNC_RETRY_MS)) && route.ready &&
            transaction_current(generation, token, current_session))
        {
            unsigned tries = (manual || auto_dial) ? 2u : 1u;
            for (unsigned t = 0; t < tries && !synced && attempts < SYNC_ATTEMPTS; ++t)
            {
                if (t > 0) rt_thread_mdelay(1000);
                if (!transaction_current(generation, token, current_session)) break;
                int64_t utc;
                attempts++;
                rt_err_t result = request_time(generation, token, current_session, &local_address, &utc);
                if (transaction_current(generation, token, current_session))
                {
                    if (result == RT_EOK) synced = system_time_apply_ntp(token, utc);
                    if (result == -RT_EBUSY) attempts = SYNC_ATTEMPTS;
                    if (!synced && attempts == SYNC_ATTEMPTS)
                        LOG_W("Time sync stopped; retry on next network connection");
                }
                last_attempt = rt_tick_get();
                if (synced || result == -RT_EBUSY) break;
            }
            if (synced)
            {
                rt_enter_critical();
                auto_boot_attempts = 0;
                rt_exit_critical();
            }
        }
        wlan_service_lease_release(&lease);
        if (manual) {
            if (started) system_time_end_once(token);
            rt_enter_critical();
            if (current_session == session)
                manual_sync = !connected ? SYNC_OFFLINE : started && synced ? SYNC_DONE : SYNC_FAILED;
            rt_exit_critical();
            if (!system_time_ntp_current(token)) attempts = SYNC_ATTEMPTS;
        }
        rt_int32_t wait = RT_WAITING_FOREVER;
        if (!manual && !auto_dial && token && connected && !synced && attempts < SYNC_ATTEMPTS)
        {
            rt_tick_t elapsed = rt_tick_get() - last_attempt;
            rt_tick_t interval = rt_tick_from_millisecond(SYNC_RETRY_MS);
            wait = elapsed < interval ? interval - elapsed : 0;
        }
        wait = finish_work(current_session, wait);
        rt_event_recv(&wakeup, 1, RT_EVENT_FLAG_OR | RT_EVENT_FLAG_CLEAR, wait, &events);
    }
}

rt_err_t network_time_init(void)
{
    rt_enter_critical();
    if (initializing || (!worker && suspended))
    {
        rt_exit_critical();
        return -RT_EBUSY;
    }
    if (worker)
    {
        rt_exit_critical();
        return RT_EOK;
    }
    initializing = true;
    rt_exit_critical();
    rt_err_t loaded = system_time_init();
    rt_err_t result = rt_event_init(&wakeup, "time_w", RT_IPC_FLAG_FIFO);
    if (result != RT_EOK) goto done;
    rt_enter_critical();
    event_ready = true;
    rt_exit_critical();
    uint32_t subscription = network_subscribe(&wakeup, 1);
    worker = subscription ? epd_thread_create_psram("net_time", time_worker, RT_NULL, 4096, 23, 10) : NULL;
    if (worker)
    {
        result = rt_thread_startup(worker);
        if (result == RT_EOK)
        {
            result = loaded;
            goto done;
        }
        rt_thread_delete(worker);
        worker = RT_NULL;
    }
    else result = -RT_ENOMEM;
    network_unsubscribe(subscription);
    rt_enter_critical();
    event_ready = false;
    rt_exit_critical();
    rt_event_detach(&wakeup);
done:
    rt_enter_critical();
    initializing = false;
    if (!worker) parked_locked();
    wake_locked();
    rt_exit_critical();
    return result;
}

void network_time_settings_changed(void)
{
    rt_enter_critical();
    if (!suspended) wake_locked();
    rt_exit_critical();
}

rt_err_t network_time_suspend(void)
{
    rt_enter_critical();
    if (!suspended)
    {
        suspended = true;
        auto_dial_pending = false;
        if (manual_sync == SYNC_BUSY) manual_sync = SYNC_FAILED;
        ++session;
        suspend_started = rt_tick_get();
        suspend_status = -RT_EBUSY;
        if (!initializing && !worker) parked_locked();
        wake_locked();
    }
    rt_exit_critical();
    return RT_EOK;
}

rt_err_t network_time_suspend_result(void)
{
    rt_enter_critical();
    if (suspended) suspend_deadline_locked();
    rt_err_t result = suspend_status;
    rt_exit_critical();
    return result;
}

void network_time_resume(void)
{
    rt_enter_critical();
    suspended = false;
    suspend_status = -RT_ERROR;
    /* PREPARING can park the worker before suspend() is requested. Always wake
     * it on cancellation, preserving the session of any work not suspended. */
    wake_locked();
    rt_exit_critical();
}
