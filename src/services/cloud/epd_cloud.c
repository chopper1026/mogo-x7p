/* SPDX-License-Identifier: Apache-2.0 */
#include "epd_cloud.h"
#include "epd_cloud_build_config.h"
#include "x7p_lab_config.h"
#include "epd_ota.h"
#include "x7p_ota_policy.h"
#include "epd_device_id.h"
#include "epd_http_stream.h"
#include "epd_json.h"
#include "epd_memory.h"
#include "system_info.h"
#include "system_time.h"
#include "system_time_internal.h"
#include "oobe_store.h"
#include "platform/epd_locale.h"
#include "storage.h"
#include "sleep_guard.h"
#include "network.h"
#include "mem_section.h"
#include <cJSON.h>
#include <rtthread.h>
#include <rtm.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

#if defined(RT_USING_FINSH) && defined(EPD_DEBUG_CONSOLE)
#include <finsh.h>
#endif


#define CLOUD_SECRET_PATH    "/flash/mogo/cloud-" X7P_CHANNEL_ID ".bin"
#define CLOUD_SECRET_SALT    "mogo-x7p-" X7P_CHANNEL_ID
#define CLOUD_SECRET_MIN_LEN 32u

#define EV_NET        (1u << 0)
#define EV_CHECKIN    (1u << 1)
#define CLOUD_DEFAULT_COOLDOWN_S (6u * 3600u)
#define CLOUD_RESP_CAP           (32u * 1024u)

typedef struct
{
    bool initialized;
    bool configured;
    bool registered;
    bool busy;

    char base_url[192];
    char host[128];
    uint16_t port;
    char path_prefix[64];
    char build_attest[96];
    char ota_pubkey_hex[68];
    char device_secret[96];
    char build_trust[16];

    int64_t time_offset_s;
    bool time_offset_from_uptime;
    int64_t last_checkin_utc;
    uint32_t last_checkin_tick;
    uint32_t cooldown_s;
    uint32_t backoff_s;
    uint32_t next_retry_tick;
    uint32_t checkin_count;
    volatile uint32_t checkin_done_seq;
    int last_http_status;

    struct rt_event ev;
    struct rt_mutex lock;
    uint32_t net_sub;
    rt_thread_t worker;
} cloud_state_t;

L2_RET_BSS_SECT_BEGIN(epd_cloud_state)
static cloud_state_t s_cld L2_RET_BSS_SECT(epd_cloud_state);
L2_RET_BSS_SECT_END
static bool s_cld_zeroed;
static sleep_guard_owner_t s_cld_hold = { .id = "epd_cloud" };

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1u;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void ensure_cld_zeroed(void)
{
    if (!s_cld_zeroed)
    {
        memset(&s_cld, 0, sizeof(s_cld));
        rt_mutex_init(&s_cld.lock, "epd_cld", RT_IPC_FLAG_PRIO);
        rt_event_init(&s_cld.ev, "epd_cld", RT_IPC_FLAG_FIFO);
        s_cld.cooldown_s = CLOUD_DEFAULT_COOLDOWN_S;
        s_cld_zeroed = true;
    }
}

static bool parse_https_url(const char *url, char *host, size_t host_cap,
                            uint16_t *port, char *prefix, size_t prefix_cap)
{
    if (!url || strncmp(url, "https://", 8) != 0) return false;
    const char *p = url + 8;
    const char *slash = strchr(p, '/');
    const char *host_end = slash ? slash : (p + strlen(p));
    if (host_end <= p) return false;

    const char *colon = NULL;
    for (const char *c = p; c < host_end; ++c)
    {
        if (*c == ':') { colon = c; break; }
    }
    uint16_t parsed_port = 443u;
    const char *name_end = host_end;
    if (colon)
    {
        name_end = colon;
        long pv = strtol(colon + 1, NULL, 10);
        if (pv <= 0 || pv > 65535) return false;
        parsed_port = (uint16_t)pv;
    }
    size_t hlen = (size_t)(name_end - p);
    if (hlen == 0 || hlen >= host_cap) return false;
    memcpy(host, p, hlen);
    host[hlen] = '\0';
    *port = parsed_port;

    if (slash)
    {
        size_t plen = strlen(slash);
        while (plen > 0 && slash[plen - 1u] == '/') --plen;
        if (plen >= prefix_cap) return false;
        memcpy(prefix, slash, plen);
        prefix[plen] = '\0';
    }
    else
    {
        prefix[0] = '\0';
    }
    return true;
}

static void load_secret(void)
{
    char sec[96];
    size_t len = 0;
    if (epd_device_decrypt_file(CLOUD_SECRET_PATH, CLOUD_SECRET_SALT, sec, sizeof(sec) - 1u, &len) &&
        len >= CLOUD_SECRET_MIN_LEN)
    {
        sec[len] = '\0';
        copy_str(s_cld.device_secret, sizeof(s_cld.device_secret), sec);
        s_cld.registered = true;
    }
    memset(sec, 0, sizeof(sec));
}

static bool save_secret(const char *secret)
{
    if (!secret) return false;
    size_t len = strlen(secret);
    if (len < CLOUD_SECRET_MIN_LEN || len >= sizeof(s_cld.device_secret)) return false;
    storage_lock();
    mkdir("/flash/mogo", 0755);
    storage_unlock();
    if (!epd_device_encrypt_file(CLOUD_SECRET_PATH, CLOUD_SECRET_SALT, secret, len))
        return false;
    copy_str(s_cld.device_secret, sizeof(s_cld.device_secret), secret);
    s_cld.registered = true;
    return true;
}

/* ---------- Streaming HTTPS collector (supports custom port & X-Server-Time) ---------- */

typedef struct
{
    char *buf;
    size_t len;
    size_t cap;
    int64_t server_time;
    bool overflow;
} http_collect_t;

static bool ascii_ieq(const char *a, const char *b)
{
    while (*a && *b)
    {
        char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (ca != cb) return false;
        ++a; ++b;
    }
    return *a == '\0' && *b == '\0';
}

static bool collect_on_header(void *user, const char *name, const char *value)
{
    http_collect_t *c = (http_collect_t *)user;
    if (name && value && ascii_ieq(name, "X-Server-Time"))
    {
        long long st = strtoll(value, NULL, 10);
        if (st > 1700000000LL && st < 4100000000LL)
            c->server_time = (int64_t)st;
    }
    return true;
}

static epd_http_stream_action_t collect_on_body(void *user, const unsigned char *data,
                                                size_t size, bool *valid_data)
{
    http_collect_t *c = (http_collect_t *)user;
    if (valid_data) *valid_data = true;
    if (size == 0) return EPD_HTTP_STREAM_CONTINUE;
    if (c->len + size + 1u > c->cap)
    {
        c->overflow = true;
        return EPD_HTTP_STREAM_ERROR;
    }
    memcpy(c->buf + c->len, data, size);
    c->len += size;
    c->buf[c->len] = '\0';
    return EPD_HTTP_STREAM_CONTINUE;
}

static int64_t effective_unix_time(void)
{
    int64_t utc = system_time_get_utc();
    if (utc > 1700000000LL)
    {
        if (s_cld.time_offset_from_uptime)
        {
            s_cld.time_offset_s = 0;
            s_cld.time_offset_from_uptime = false;
            return utc;
        }
        return utc + s_cld.time_offset_s;
    }
    int64_t uptime_s = (int64_t)((uint64_t)rt_tick_get() / RT_TICK_PER_SECOND);
    if (s_cld.time_offset_from_uptime)
        return s_cld.time_offset_s + uptime_s;
    return uptime_s;
}

static void sync_server_time(int64_t server_time)
{
    if (server_time <= 1700000000LL || server_time >= 4100000000LL) return;
    int64_t local_utc = system_time_get_utc();
    if (local_utc > 1700000000LL)
    {
        s_cld.time_offset_s = server_time - local_utc;
        s_cld.time_offset_from_uptime = false;
    }
    else
    {
        /* Also help RTC sync if automatic time is on and RTC isn't set yet. */
        uint32_t tok = system_time_ntp_token();
        if (tok && system_time_apply_ntp(tok, server_time))
        {
            s_cld.time_offset_s = 0;
            s_cld.time_offset_from_uptime = false;
        }
        else
        {
            s_cld.time_offset_s = server_time - (int64_t)((uint64_t)rt_tick_get() / RT_TICK_PER_SECOND);
            s_cld.time_offset_from_uptime = true;
        }
    }
}

static bool http_raw_perform(const char *method, const char *path_and_query,
                             const epd_http_header_t *headers, size_t header_count,
                             const void *req_body, size_t req_len,
                             int *out_status, char **out_body, size_t *out_len,
                             int64_t *out_server_time)
{
    if (out_status) *out_status = 0;
    if (out_body) *out_body = NULL;
    if (out_len) *out_len = 0;
    if (out_server_time) *out_server_time = 0;

    if (!s_cld.configured || !network_ready()) return false;

    char full_path[288];
    if (s_cld.path_prefix[0])
        rt_snprintf(full_path, sizeof(full_path), "%s%s", s_cld.path_prefix, path_and_query);
    else
        copy_str(full_path, sizeof(full_path), path_and_query);

    char *buf = epd_app_alloc(CLOUD_RESP_CAP, EPD_APP_PSRAM);
    if (!buf) return false;
    buf[0] = '\0';

    http_collect_t col = { .buf = buf, .len = 0, .cap = CLOUD_RESP_CAP, .server_time = 0, .overflow = false };
    epd_http_stream_request_t req;
    memset(&req, 0, sizeof(req));
    req.struct_size = sizeof(req);
    req.version = EPD_HTTP_STREAM_VERSION;
    req.options = EPD_HTTP_STREAM_FIRST_BODY_DATA;
    req.host = s_cld.host;
    req.port = s_cld.port;
    req.path = full_path;
    req.method = method;
    req.headers = headers;
    req.header_count = header_count;
    req.body = req_body;
    req.body_size = req_len;
    req.body_limit = CLOUD_RESP_CAP - 1u;
    req.connect_timeout_ms = 12000u;
    req.send_idle_timeout_ms = 10000u;
    req.first_data_timeout_ms = 15000u;
    req.idle_timeout_ms = 10000u;
    req.total_timeout_ms = 25000u;
    req.on_header = collect_on_header;
    req.on_body = collect_on_body;
    req.user = &col;

    epd_http_stream_response_t resp;
    memset(&resp, 0, sizeof(resp));
    resp.struct_size = sizeof(resp);
    resp.version = EPD_HTTP_STREAM_VERSION;

    bool ok = epd_http_stream_perform(&req, &resp) && resp.http_complete && !resp.verify_flags;
    if (out_status) *out_status = resp.status;
    if (ok && !col.overflow && out_server_time) *out_server_time = col.server_time;
    s_cld.last_http_status = resp.status;

    if (!ok || col.overflow)
    {
        rt_kprintf("x7p: lab request failed stage=%s detail=%d status=%d flags=%lu\n",
                   resp.stage ? resp.stage : "unknown", resp.detail, resp.status, (unsigned long)resp.verify_flags);
        epd_app_free(buf);
        return false;
    }
    if (out_body) *out_body = buf;
    else epd_app_free(buf);
    if (out_len) *out_len = col.len;
    return true;
}

static bool register_locked(void)
{
    if (!s_cld_zeroed || !s_cld.configured) return false;
    if (s_cld.registered && s_cld.device_secret[0]) return true;
    if (!network_ready()) return false;

    system_info_t si;
    system_info_identity(&si);
    cJSON *body = cJSON_CreateObject();
    if (!body) return false;
    cJSON_AddStringToObject(body, "chip_id", epd_device_id_get());
    cJSON_AddStringToObject(body, "fw_ver", si.ui_version);
    cJSON_AddNumberToObject(body, "fw_code", (double)EPD_FW_VERSION_CODE_VAL);
    cJSON_AddStringToObject(body, "build_id", system_info_build_id());
    cJSON_AddStringToObject(body, "build_attest", s_cld.build_attest);
    cJSON_AddStringToObject(body, "product", "mogo-x7p");
    cJSON_AddStringToObject(body, "board", DFU_PACKAGE_BOARD);
    cJSON_AddStringToObject(body, "dfu_layout", DFU_PACKAGE_LAYOUT);
    cJSON_AddNumberToObject(body, "pair_version", DFU_PAIR_VERSION);
    char *txt = cJSON_PrintUnformatted(body);
    cJSON_Delete(body);
    if (!txt) return false;

    epd_http_header_t hdrs[1] = { { "Content-Type", "application/json" } };
    int status = 0;
    char *resp_body = NULL;
    size_t resp_len = 0;
    int64_t srv_time = 0;
    bool ok = http_raw_perform("POST", "/api/v1/device/register", hdrs, 1,
                               txt, strlen(txt), &status, &resp_body, &resp_len, &srv_time);
    cJSON_free(txt);
    if (srv_time) sync_server_time(srv_time);

    bool reg_ok = false;
    if (ok && status == 200 && resp_body)
    {
        cJSON *root = NULL;
        if (epd_json_parse(resp_body, resp_len, &root) == EPD_JSON_OK && cJSON_IsObject(root))
        {
            const cJSON *sec = cJSON_GetObjectItemCaseSensitive(root, "device_secret");
            const cJSON *st  = cJSON_GetObjectItemCaseSensitive(root, "server_time");
            const cJSON *tr  = cJSON_GetObjectItemCaseSensitive(root, "build_trust");
            if (cJSON_IsNumber(st)) sync_server_time((int64_t)st->valuedouble);
            if (cJSON_IsString(tr)) copy_str(s_cld.build_trust, sizeof(s_cld.build_trust), tr->valuestring);
            if (cJSON_IsString(sec) && strlen(sec->valuestring) >= CLOUD_SECRET_MIN_LEN)
            {
                reg_ok = save_secret(sec->valuestring);
            }
        }
        if (root) epd_json_delete(root);
    }
    if (resp_body) epd_app_free(resp_body);
    return reg_ok;
}

static bool ensure_registered(void)
{
    if (!s_cld_zeroed || !s_cld.configured) return false;
    rt_mutex_take(&s_cld.lock, RT_WAITING_FOREVER);
    bool ok = register_locked();
    rt_mutex_release(&s_cld.lock);
    return ok;
}

bool epd_cloud_download_auth(const char *path, char timestamp[24], char signature[65])
{
    if (!ensure_registered()) return false;
    rt_snprintf(timestamp, 24, "%lu", (unsigned long)effective_unix_time());
    return epd_device_hmac_sign(s_cld.device_secret, "GET", path, timestamp, NULL, 0, signature);
}

bool epd_cloud_signed_request(const char *method, const char *path_and_query,
                              const void *req_body, size_t req_len,
                              const char *content_type, const char *content_encoding,
                              int *out_status, char **out_body, size_t *out_len)
{
    if (!ensure_registered()) return false;

    /* Extract pure path (including optional prefix, excluding query string) for HMAC. */
    char sign_path[256];
    if (s_cld.path_prefix[0])
        rt_snprintf(sign_path, sizeof(sign_path), "%s%s", s_cld.path_prefix, path_and_query);
    else
        copy_str(sign_path, sizeof(sign_path), path_and_query);
    char *q = strchr(sign_path, '?');
    if (q) *q = '\0';

    for (int attempt = 0; attempt < 2; ++attempt)
    {
        char ts_str[24];
        int64_t ts_val = effective_unix_time();
        rt_snprintf(ts_str, sizeof(ts_str), "%lu", (unsigned long)(ts_val > 0 ? ts_val : 0));
        char sig_hex[65];
        if (!epd_device_hmac_sign(s_cld.device_secret, method, sign_path, ts_str,
                                  req_body, req_len, sig_hex))
            return false;

        epd_http_header_t hdrs[5];
        size_t hc = 0;
        hdrs[hc++] = (epd_http_header_t){ "X-EPD-Chip-ID", epd_device_id_get() };
        hdrs[hc++] = (epd_http_header_t){ "X-EPD-Timestamp", ts_str };
        hdrs[hc++] = (epd_http_header_t){ "X-EPD-Signature", sig_hex };
        if (content_type && content_type[0])
            hdrs[hc++] = (epd_http_header_t){ "Content-Type", content_type };
        if (content_encoding && content_encoding[0])
            hdrs[hc++] = (epd_http_header_t){ "Content-Encoding", content_encoding };

        int status = 0;
        char *body = NULL;
        size_t len = 0;
        int64_t srv_time = 0;
        bool ok = http_raw_perform(method, path_and_query, hdrs, hc,
                                   req_body, req_len, &status, &body, &len, &srv_time);
        if (srv_time) sync_server_time(srv_time);

        if (ok && status == 401 && attempt == 0)
        {
            /* Only retry after syncing the clock. Never discard a paired secret on a 401. */
            if (body) epd_app_free(body);
            continue;
        }
        if (out_status) *out_status = status;
        if (out_body) *out_body = body;
        else if (body) epd_app_free(body);
        if (out_len) *out_len = len;
        return ok;
    }
    return false;
}

static bool perform_checkin(void)
{
    if (!s_cld.configured || !network_ready()) return false;
    if (!ensure_registered())
    {
        rt_kprintf("x7p: lab registration failed status=%d\n", s_cld.last_http_status);
        s_cld.checkin_done_seq++;
        return false;
    }

    system_info_t si;
    system_info_identity(&si);
    cJSON *root = cJSON_CreateObject();
    if (!root) { s_cld.checkin_done_seq++; return false; }
    cJSON_AddStringToObject(root, "fw_ver", si.ui_version);
    cJSON_AddNumberToObject(root, "fw_code", (double)EPD_FW_VERSION_CODE_VAL);
    cJSON_AddStringToObject(root, "build_id", system_info_build_id());
    cJSON_AddStringToObject(root, "product", "mogo-x7p");
    cJSON_AddStringToObject(root, "board", DFU_PACKAGE_BOARD);
    cJSON_AddStringToObject(root, "dfu_layout", DFU_PACKAGE_LAYOUT);
    cJSON_AddNumberToObject(root, "pair_version", DFU_PAIR_VERSION);
    const char *lang = epd_locale_get();
    cJSON_AddStringToObject(root, "lang", (lang && lang[0]) ? lang : "zh_cn");
    char *txt = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!txt) { s_cld.checkin_done_seq++; return false; }

    int status = 0;
    char *resp_body = NULL;
    size_t resp_len = 0;
    bool ok = epd_cloud_signed_request("POST", "/api/v1/device/checkin",
                                       txt, strlen(txt), "application/json", NULL,
                                       &status, &resp_body, &resp_len);
    cJSON_free(txt);

    bool success = false;
    if (ok && status == 200 && resp_body)
    {
        cJSON *jresp = NULL;
        if (epd_json_parse(resp_body, resp_len, &jresp) == EPD_JSON_OK && cJSON_IsObject(jresp))
        {
            success = true;
            const cJSON *jst = cJSON_GetObjectItemCaseSensitive(jresp, "server_time");
            if (cJSON_IsNumber(jst)) sync_server_time((int64_t)jst->valuedouble);

            const cJSON *jci = cJSON_GetObjectItemCaseSensitive(jresp, "checkin_interval_s");
            if (cJSON_IsNumber(jci) && jci->valuedouble >= 300.0 && jci->valuedouble <= 86400.0)
                s_cld.cooldown_s = (uint32_t)jci->valuedouble;

            const cJSON *jtr = cJSON_GetObjectItemCaseSensitive(jresp, "build_trust");
            if (cJSON_IsString(jtr)) copy_str(s_cld.build_trust, sizeof(s_cld.build_trust), jtr->valuestring);

            /* Offers are requested separately, respecting the user's 12-hour toggle. */

            s_cld.checkin_count++;
            s_cld.last_checkin_utc = effective_unix_time();
            s_cld.last_checkin_tick = (uint32_t)rt_tick_get();
            s_cld.backoff_s = 0;
        }
        if (jresp) epd_json_delete(jresp);
    }
    if (resp_body) epd_app_free(resp_body);

    s_cld.checkin_done_seq++;
    if (!success)
    {
        /* Silent exponential backoff: 300s -> 900s -> 3600s -> 21600s */
        if (s_cld.backoff_s == 0) s_cld.backoff_s = 300u;
        else if (s_cld.backoff_s < 900u) s_cld.backoff_s = 900u;
        else if (s_cld.backoff_s < 3600u) s_cld.backoff_s = 3600u;
        else s_cld.backoff_s = CLOUD_DEFAULT_COOLDOWN_S;
        s_cld.next_retry_tick = (uint32_t)rt_tick_get() + rt_tick_from_millisecond(s_cld.backoff_s * 1000u);
    }
    return success;
}

static void cloud_worker_entry(void *arg)
{
    (void)arg;
    for (;;)
    {
        rt_uint32_t recved = 0;
        /* Wait indefinitely — zero periodic wakeup while idle! */
        rt_event_recv(&s_cld.ev,
                      EV_NET | EV_CHECKIN,
                      RT_EVENT_FLAG_OR | RT_EVENT_FLAG_CLEAR,
                      RT_WAITING_FOREVER, &recved);

        if (!sleep_guard_acquire_drain(&s_cld_hold))
        {
            continue;
        }
        __atomic_store_n(&s_cld.busy, true, __ATOMIC_RELEASE);
        bool connected = false;

        if ((recved & EV_CHECKIN) || ((recved & EV_NET) && !oobe_blocks_apps()))
        {
            if (network_ready())
            {
                bool forced = (recved & EV_CHECKIN) != 0;
                uint32_t now = (uint32_t)rt_tick_get();
                uint32_t elapsed_s = s_cld.checkin_count == 0
                                     ? s_cld.cooldown_s
                                     : (uint32_t)((uint64_t)(now - s_cld.last_checkin_tick) / RT_TICK_PER_SECOND);
                bool backoff_ok = (s_cld.backoff_s == 0) || ((int32_t)(now - s_cld.next_retry_tick) >= 0);
                if (forced || (elapsed_s >= s_cld.cooldown_s && backoff_ok))
                {
                    connected = perform_checkin();
                }
                else
                {
                    /* Network returned after the initial boot confirmation window. */
                    connected = true;
                }
            }
        }

        __atomic_store_n(&s_cld.busy, false, __ATOMIC_RELEASE);
        if (connected) epd_ota_confirm_boot_if_due();
        sleep_guard_release(&s_cld_hold);
    }
}

void epd_cloud_init(void)
{
    ensure_cld_zeroed();
    if (s_cld.initialized) return;
    s_cld.initialized = true;

    copy_str(s_cld.build_attest, sizeof(s_cld.build_attest), EPD_BUILD_ATTEST_STR);
    copy_str(s_cld.ota_pubkey_hex, sizeof(s_cld.ota_pubkey_hex), EPD_OTA_PUBKEY_HEX_STR);

#if EPD_CLOUD_DEFAULT_ENABLED
    if (EPD_CLOUD_DEFAULT_BASE_URL[0] &&
        parse_https_url(EPD_CLOUD_DEFAULT_BASE_URL, s_cld.host, sizeof(s_cld.host),
                        &s_cld.port, s_cld.path_prefix, sizeof(s_cld.path_prefix)))
    {
        copy_str(s_cld.base_url, sizeof(s_cld.base_url), EPD_CLOUD_DEFAULT_BASE_URL);
        s_cld.configured = true;
    }
#endif

    /* Open-source default OFF: do NOT create worker or subscribe to network events. */
    if (!s_cld.configured) return;

    load_secret();
    s_cld.net_sub = network_subscribe(&s_cld.ev, EV_NET);
    s_cld.worker = epd_thread_create_psram("epd_cld", cloud_worker_entry, NULL, 10240u, 24u, 10u);
    if (s_cld.worker) rt_thread_startup(s_cld.worker);
    if (network_ready()) rt_event_send(&s_cld.ev, EV_NET);
}

bool epd_cloud_is_configured(void)
{
    return s_cld_zeroed && s_cld.configured;
}

uint32_t epd_cloud_fw_version_code(void)
{
    return (uint32_t)EPD_FW_VERSION_CODE_VAL;
}

const char *epd_cloud_ota_pubkey_hex(void)
{
    return s_cld_zeroed ? s_cld.ota_pubkey_hex : EPD_OTA_PUBKEY_HEX_STR;
}

bool epd_cloud_get_endpoint(char *host_out, size_t host_cap, uint16_t *port_out,
                            char *prefix_out, size_t prefix_cap)
{
    if (!s_cld_zeroed || !s_cld.configured) return false;
    if (host_out && host_cap > 0) copy_str(host_out, host_cap, s_cld.host);
    if (port_out) *port_out = s_cld.port;
    if (prefix_out && prefix_cap > 0) copy_str(prefix_out, prefix_cap, s_cld.path_prefix);
    return true;
}

void epd_cloud_get_status(epd_cloud_status_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!s_cld_zeroed) return;
    out->configured = s_cld.configured;
    out->registered = s_cld.registered;
    out->busy = __atomic_load_n(&s_cld.busy, __ATOMIC_ACQUIRE);
    copy_str(out->build_trust, sizeof(out->build_trust), s_cld.build_trust);
    copy_str(out->host, sizeof(out->host), s_cld.host);
    out->port = s_cld.port;
    out->last_http_status = s_cld.last_http_status;
    out->last_checkin_utc = s_cld.last_checkin_utc;
    out->checkin_count = s_cld.checkin_count;
}

void epd_cloud_trigger_checkin(void)
{
    if (!s_cld_zeroed || !s_cld.configured) return;
    rt_event_send(&s_cld.ev, EV_CHECKIN);
}

uint32_t epd_cloud_checkin_seq(void)
{
    return s_cld_zeroed ? s_cld.checkin_done_seq : 0u;
}
