/* SPDX-License-Identifier: Apache-2.0 */
#include "epd_ota.h"
#include "epd_cloud.h"
#include "ed25519_verify.h"
#include "epd_dfu_request.h"
#include "epd_http_stream.h"
#include "epd_json.h"
#include "epd_memory.h"
#include "storage.h"
#include "storage_file.h"
#include "sleep_guard.h"
#include "network.h"
#include "wlan_service.h"
#include "battery.h"
#include "system_info.h"
#include "system_time.h"
#include "epd_device_id.h"
#include "x7p_lab_config.h"
#include "x7p_ota_policy.h"
#include "x7p_public_ota.h"
#ifdef X7P_PUBLIC_OTA
#include "epd_app_profile.h"
#include "epd_http.h"
#include "x7p_public_report.h"
#include "x7p_public_random.h"
#define PUBLIC_REPORT_FILE "/flash/mogo/ota-public-result.bin"
#define PUBLIC_REPORT_MAGIC 0x31525058u
#include "dfu_records.h"
#include "ptab.h"
#endif
#include <dfs_fs.h>
#define DIR FAT_DIR
#include <ff.h>
#undef DIR
#include "ui/platform/epd_system_internal.h"
#include "ui/platform/epd_locale.h"
#include "ui/platform/epd_power.h"
#include "mem_section.h"
#include <cJSON.h>
#include <rtthread.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>

#ifdef PKG_USING_MBEDTLS
#include "mbedtls/sha256.h"
#endif

#define OTA_NOTIF_APP_ID   "settings"
#define OTA_NOTIF_PAGE     "update"
#define OTA_PREF "/flash/mogo/ota-auto.bin"
#define OTA_PREF_MAGIC 0x31545541u
#define OTA_CHECKED "/flash/mogo/ota-last.bin"
#define OTA_TIME_MAGIC 0x314b4843u
#define OTA_HISTORY_FILE "/flash/mogo/ota-history.bin"
#define OTA_HISTORY_MAGIC 0x3147484fu
#define OTA_STAGED_HISTORY_FILE "/flash/mogo/ota-history-next.bin"
#define OTA_STAGED_HISTORY_MAGIC 0x314e484fu
#define OTA_WRITE_BUF_SIZE (16u * 1024u)
#define OTA_CONFIRM_MS     30000u

#define EV_OTA_CHECK_NOW    (1u << 0)
#define EV_OTA_DOWNLOAD     (1u << 1)
#define EV_OTA_BOOT_CONFIRM (1u << 2)
#define EV_OTA_INSTALL      (1u << 3)
#define EV_OTA_CHECK_AUTO   (1u << 4)

typedef struct
{
    uint32_t version_code;
    char version_name[32];
    char date[16];
    char changelog[512];
} ota_history_disk_t;

typedef struct
{
    bool initialized;
    uint8_t automatic;
    bool prompt_pending;
    x7p_compact_t compact;
    uint32_t card_session;
    int64_t last_checked;
    epd_ota_history_t history;
    epd_ota_state_t state;
    epd_ota_error_t error;
    uint32_t revision;
    bool has_offer;
    epd_ota_offer_t offer;
    uint64_t downloaded_bytes;
    uint64_t total_bytes;
    char local_zip_path[128];

    volatile bool cancel_requested;
    volatile bool pause_requested;

    /* L3 mandatory prompt 24h throttle */
    int64_t last_mandatory_prompt_utc;
    uint32_t last_mandatory_prompt_ver;

    /* Pending post-DFU confirmation */
#ifdef X7P_PUBLIC_OTA
    bool share_once;
    x7p_report_t active_report, boot_report;
#endif
    _Atomic bool boot_pending_confirm;
    x7p_receipt_t receipt;
    uint32_t pending_release_id;
    uint32_t pending_target_ver;
    uint32_t pending_from_ver;
    struct rt_mutex lock;
    struct rt_event ev;
    rt_thread_t worker;
} ota_state_t;

L2_RET_BSS_SECT_BEGIN(epd_ota_state)
static ota_state_t s_ota L2_RET_BSS_SECT(epd_ota_state);
L2_RET_BSS_SECT_END
static bool s_ota_zeroed;
static sleep_guard_owner_t s_ota_hold = { .id = "epd_ota" };

static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1u;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static void ensure_ota_zeroed(void)
{
    if (!s_ota_zeroed)
    {
        memset(&s_ota, 0, sizeof(s_ota));
        rt_mutex_init(&s_ota.lock, "epd_ota", RT_IPC_FLAG_PRIO);
        rt_event_init(&s_ota.ev, "epd_ota", RT_IPC_FLAG_FIFO);
        s_ota_zeroed = true;
    }
}

static bool ota_history_disk_valid(const ota_history_disk_t *rec)
{
    return rec && rec->version_name[0] != '\0' &&
           rec->version_name[sizeof(rec->version_name) - 1u] == '\0' &&
           rec->date[sizeof(rec->date) - 1u] == '\0' &&
           rec->changelog[sizeof(rec->changelog) - 1u] == '\0';
}

static void ota_history_from_disk(epd_ota_history_t *dst, const ota_history_disk_t *src)
{
    memset(dst, 0, sizeof(*dst));
    if (!ota_history_disk_valid(src)) return;
    dst->valid = true;
    dst->version_code = src->version_code;
    copy_str(dst->version_name, sizeof(dst->version_name), src->version_name);
    copy_str(dst->date, sizeof(dst->date), src->date);
    copy_str(dst->changelog, sizeof(dst->changelog), src->changelog);
}

static void ota_stage_history(const epd_ota_offer_t *offer)
{
    if (!offer || !offer->version_name[0]) return;
    ota_history_disk_t rec;
    memset(&rec, 0, sizeof(rec));
    rec.version_code = offer->version_code;
    copy_str(rec.version_name, sizeof(rec.version_name), offer->version_name);
    copy_str(rec.changelog, sizeof(rec.changelog), offer->changelog);
    struct tm tm;
    if (system_time_get_local(&tm) && tm.tm_year + 1900 >= 2024)
        rt_snprintf(rec.date, sizeof(rec.date), "%04d-%02d-%02d",
                    tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    (void)storage_record_save(OTA_STAGED_HISTORY_FILE, OTA_STAGED_HISTORY_MAGIC,
                              1, &rec, sizeof(rec));
}

static void ota_load_and_promote_history(void)
{
    ota_history_disk_t saved;
    if (storage_record_load(OTA_HISTORY_FILE, OTA_HISTORY_MAGIC, 1, &saved, sizeof(saved)))
        ota_history_from_disk(&s_ota.history, &saved);

    ota_history_disk_t staged;
    if (!storage_record_load(OTA_STAGED_HISTORY_FILE, OTA_STAGED_HISTORY_MAGIC, 1, &staged, sizeof(staged)))
        return;

    if (ota_history_disk_valid(&staged) && staged.version_code == epd_cloud_fw_version_code())
    {
        if (staged.date[0] == '\0')
        {
            system_info_t info;
            system_info_identity(&info);
            copy_str(staged.date, sizeof(staged.date), info.build_date);
        }
        if (storage_record_save(OTA_HISTORY_FILE, OTA_HISTORY_MAGIC, 1, &staged, sizeof(staged)))
            ota_history_from_disk(&s_ota.history, &staged);
    }
    storage_lock();
    unlink(OTA_STAGED_HISTORY_FILE);
    storage_unlock();
}

static bool hex_to_bytes(const char *hex, uint8_t *out, size_t out_len)
{
    if (!hex || strlen(hex) != out_len * 2u) return false;
    for (size_t i = 0; i < out_len; ++i)
    {
        int hi = -1, lo = -1;
        char c0 = hex[2u * i], c1 = hex[2u * i + 1u];
        if (c0 >= '0' && c0 <= '9') hi = c0 - '0';
        else if (c0 >= 'a' && c0 <= 'f') hi = c0 - 'a' + 10;
        else if (c0 >= 'A' && c0 <= 'F') hi = c0 - 'A' + 10;
        if (c1 >= '0' && c1 <= '9') lo = c1 - '0';
        else if (c1 >= 'a' && c1 <= 'f') lo = c1 - 'a' + 10;
        else if (c1 >= 'A' && c1 <= 'F') lo = c1 - 'A' + 10;
        if (hi < 0 || lo < 0) return false;
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static bool is_valid_sha256_hex(const char *hex)
{
    uint8_t tmp[32];
    return hex_to_bytes(hex, tmp, sizeof(tmp));
}

static bool ota_is_en(void)
{
    return strncmp(epd_locale_get(), "en", 2) == 0;
}

static void publish_ota_notification(const char *ver_name, const char *text, bool ongoing)
{
    epd_notification_t n;
    memset(&n, 0, sizeof(n));
    copy_str(n.app_id, sizeof(n.app_id), OTA_NOTIF_APP_ID);
    rt_snprintf(n.id, sizeof(n.id), "ota-%s", (ver_name && ver_name[0]) ? ver_name : "update");
    copy_str(n.title, sizeof(n.title), ota_is_en() ? "System update available" : "系统更新可用");
    copy_str(n.text, sizeof(n.text), text ? text : "");
    copy_str(n.page, sizeof(n.page), OTA_NOTIF_PAGE);
    n.ongoing = ongoing;
    (void)epd_notification_publish_resident(&n);
    epd_power_notify();
}

bool epd_ota_configured(void)
{
#ifdef X7P_PUBLIC_OTA
    return strlen(epd_cloud_ota_pubkey_hex()) == 64;
#else
    return epd_cloud_is_configured();
#endif
}

#ifdef X7P_PUBLIC_OTA
static int public_report(const x7p_report_t *r, x7p_outcome_t result)
{
    char body[240];
    int n=x7p_report_body(r,system_time_get_utc(),result,body,sizeof body);
    if (!n || !network_ready()) return 0;
    const epd_http_header_t type={"Content-Type","application/json"};
    epd_http_request_t req={.host=X7P_SITE,.path="/api/v2/statistics/ota-events",.method="POST",
        .headers=&type,.header_count=1,.body=body,.body_size=(size_t)n,.body_limit=1024,.timeout_ms=5000};
    epd_http_response_t resp={0};
    int status=epd_http_perform(&req,&resp)?resp.status:0;
    epd_http_response_clear(&resp);
    return status;
}

static void discard_boot_report(void)
{
    s_ota.boot_pending_confirm=false;
    storage_lock();
    unlink(PUBLIC_REPORT_FILE);
    storage_unlock();
}
#endif

static int report_ota_status_cloud(uint32_t release_id, const char *state,
                                    uint32_t from_ver, const char *err_detail)
{
#ifdef X7P_PUBLIC_OTA
    (void)release_id; (void)state; (void)from_ver; (void)err_detail;
    return 0;
#else
    if (!epd_cloud_is_configured() || !network_ready() || release_id == 0) return false;
    char body[320];
    int n = rt_snprintf(body, sizeof(body),
                        "{\"release_id\":%lu,\"state\":\"%s\",\"from_version_code\":%lu,\"error_detail\":\"%s\"}",
                        (unsigned long)release_id, state ? state : "failed",
                        (unsigned long)from_ver, err_detail ? err_detail : "");
    if (n <= 0 || (size_t)n >= sizeof(body)) return false;
    int st = 0;
    char *resp = NULL;
    size_t rlen = 0;
    bool sent = epd_cloud_signed_request("POST", "/api/v1/ota/status", body, (size_t)n,
                                   "application/json", NULL, &st, &resp, &rlen);
    if (resp) epd_app_free(resp);
    return sent ? st : 0;
#endif
}

static void set_state_locked(epd_ota_state_t st, epd_ota_error_t err)
{
    if (st != EPD_OTA_AVAILABLE) s_ota.prompt_pending = false;
    s_ota.state = st;
    s_ota.error = err;
    s_ota.revision++;
    epd_power_notify();
}

/* ---------- Streaming Range Download + SHA-256 + Ed25519 Verify ---------- */

typedef struct
{
    int fd;
    const char *part_path;
    const x7p_compact_t *compact;
    const epd_http_stream_response_t *resp;
    uint64_t existing;
    bool status_checked, range_seen, invalid_range;
    uint8_t *wbuf;
    size_t wlen;
    uint64_t written_total;
    bool io_error;
} ota_dl_ctx_t;

static bool ota_dl_flush(ota_dl_ctx_t *ctx)
{
    if (ctx->wlen == 0) return true;
    if (ctx->fd < 0) { ctx->io_error = true; return false; }
    storage_lock();
    ssize_t w = storage_card_io_available() && storage_session_valid(STORAGE_SD, s_ota.card_session)
                ? write(ctx->fd, ctx->wbuf, ctx->wlen) : -1;
    storage_unlock();
    if (w != (ssize_t)ctx->wlen) { ctx->io_error = true; return false; }
    ctx->written_total += ctx->wlen;
    ctx->wlen = 0;
    return true;
}

static bool ota_dl_cancelled(void *user)
{
    (void)user;
    return s_ota.cancel_requested || s_ota.pause_requested;
}

static bool ota_dl_header(void *user, const char *name, const char *value)
{
    ota_dl_ctx_t *ctx = user;
    if (strcasecmp(name, "Content-Range") || ctx->resp->status != 206) return true;
    ctx->invalid_range = ctx->range_seen ||
        !(ctx->compact->prefix ?
            x7p_prefix_matches(value, ctx->existing, ctx->compact->prefix, ctx->compact->full_size) :
            x7p_range_matches(value, ctx->existing, s_ota.total_bytes));
    ctx->range_seen = true;
    return !ctx->invalid_range;
}

static epd_http_stream_action_t ota_dl_on_body(void *user, const unsigned char *data,
                                               size_t size, bool *valid_data)
{
    ota_dl_ctx_t *ctx = (ota_dl_ctx_t *)user;
    if (valid_data) *valid_data = true;
    if (s_ota.cancel_requested || s_ota.pause_requested) return EPD_HTTP_STREAM_CANCEL;

    int status = ctx->resp ? ctx->resp->status : 0;
    if (!ctx->status_checked)
    {
        ctx->status_checked = true;
        if (status != 200 && status != 206)
            return EPD_HTTP_STREAM_ERROR;
        if (status == 206 && (!ctx->range_seen || ctx->invalid_range))
        {
            ctx->invalid_range = true;
            return EPD_HTTP_STREAM_ERROR;
        }
        if (status == 200 && ctx->existing > 0)
        {
            /* Server ignored Range or If-Range mismatched: restart cleanly from offset 0. */
            storage_lock();
            if (ctx->fd >= 0) { close(ctx->fd); ctx->fd = -1; }
            ctx->fd = storage_session_valid(STORAGE_SD, s_ota.card_session)
                    ? open(ctx->part_path, O_WRONLY | O_CREAT | O_TRUNC, 0644) : -1;
            storage_unlock();
            if (ctx->fd < 0) { ctx->io_error = true; return EPD_HTTP_STREAM_ERROR; }
            ctx->existing = 0;
            ctx->written_total = 0;
            ctx->wlen = 0;
            rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
            s_ota.downloaded_bytes = 0;
            s_ota.revision++;
            rt_mutex_release(&s_ota.lock);
            epd_power_notify();
        }
    }
    else if (status != 200 && status != 206)
    {
        return EPD_HTTP_STREAM_ERROR;
    }

    /* A mirror can ignore Range. Stop cleanly after the authenticated ZIP prefix. */
    bool stop = false;
    if (ctx->compact->prefix)
    {
        uint64_t pos = ctx->written_total + ctx->wlen;
        if (pos >= ctx->compact->prefix) return EPD_HTTP_STREAM_ERROR;
        size_t left = ctx->compact->prefix - pos;
        if (status == 206 && size > left) return EPD_HTTP_STREAM_ERROR;
        if (status == 200 && size >= left) { stop = true; size = left; }
    }
    if (ctx->written_total + ctx->wlen > s_ota.total_bytes ||
        size > s_ota.total_bytes - ctx->written_total - ctx->wlen)
        return EPD_HTTP_STREAM_ERROR;
    size_t off = 0;
    while (off < size)
    {
        size_t space = OTA_WRITE_BUF_SIZE - ctx->wlen;
        size_t take = (size - off) < space ? (size - off) : space;
        memcpy(ctx->wbuf + ctx->wlen, data + off, take);
        ctx->wlen += take;
        off += take;
        if (ctx->wlen == OTA_WRITE_BUF_SIZE)
        {
            if (!ota_dl_flush(ctx)) return EPD_HTTP_STREAM_ERROR;
            rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
            s_ota.downloaded_bytes = ctx->written_total;
            s_ota.revision++;
            rt_mutex_release(&s_ota.lock);
            epd_power_notify();
        }
    }
    return stop ? EPD_HTTP_STREAM_COMPLETE : EPD_HTTP_STREAM_CONTINUE;
}

static bool verify_downloaded_package(const char *path, const epd_ota_offer_t *offer,
                                      epd_ota_error_t *out_err)
{
    if (!offer || !is_valid_sha256_hex(offer->package_sha256))
    {
        if (out_err) *out_err = EPD_OTA_ERR_SHA256;
        return false;
    }
#ifndef PKG_USING_MBEDTLS
    (void)path; (void)offer;
    if (out_err) *out_err = EPD_OTA_ERR_SHA256;
    return false;
#else
    uint8_t *rbuf = epd_app_alloc(8192u, EPD_APP_PSRAM);
    if (!rbuf) { if (out_err) *out_err = EPD_OTA_ERR_NO_SPACE; return false; }

    mbedtls_sha256_context sctx;
    mbedtls_sha256_init(&sctx);
    mbedtls_sha256_starts_ret(&sctx, 0);

    storage_lock();
    int fd = open(path, O_RDONLY);
    bool read_ok = false;
    if (fd >= 0)
    {
        ssize_t r;
        while ((r = read(fd, rbuf, 8192u)) > 0)
            mbedtls_sha256_update_ret(&sctx, rbuf, (size_t)r);
        read_ok = (r == 0);
        close(fd);
    }
    storage_unlock();

    uint8_t digest[32];
    mbedtls_sha256_finish_ret(&sctx, digest);
    mbedtls_sha256_free(&sctx);
    epd_app_free(rbuf);

    if (!read_ok) { if (out_err) *out_err = EPD_OTA_ERR_SHA256; return false; }

    char hex[65];
    static const char lut[] = "0123456789abcdef";
    for (int i = 0; i < 32; ++i)
    {
        hex[2 * i]     = lut[digest[i] >> 4];
        hex[2 * i + 1] = lut[digest[i] & 0x0Fu];
    }
    hex[64] = '\0';
    if (strcasecmp(hex, offer->package_sha256) != 0)
    {
        if (out_err) *out_err = EPD_OTA_ERR_SHA256;
        return false;
    }

    /* The X7P channel signs the lowercase ASCII package digest. */
    const char *pub_hex = epd_cloud_ota_pubkey_hex();
    uint8_t pub[32], sig[64];
    if (!pub_hex || strlen(pub_hex) != 64u || strlen(offer->package_sig) != 128u ||
        !hex_to_bytes(pub_hex, pub, 32u) || !hex_to_bytes(offer->package_sig, sig, 64u) ||
        !epd_ed25519_verify(pub, (const uint8_t *)hex, 64u, sig))
    {
        if (out_err) *out_err = EPD_OTA_ERR_SIGNATURE;
        return false;
    }
    return true;
#endif
}

static bool ota_check_cancelled(void *user)
{
    bool automatic = user != NULL;
    if (s_ota.cancel_requested) return true;
    if (!automatic) return false;
    sleep_guard_snapshot_t guard;
    sleep_guard_snapshot(&guard);
    return guard.state != SLEEP_GUARD_AWAKE;
}

static bool ota_acquire_network(wlan_lease_t *lease, bool (*cancelled)(void *), void *ctx)
{
    network_snapshot_t route;
    network_snapshot(&route);
    if (route.ready && route.source != NETWORK_WIFI) return true;
    if (wlan_service_lease_acquire(lease) != RT_EOK) return false;
    if (!wlan_service_lease_wait_ready(lease, 30000u, cancelled, ctx) || !network_ready())
    {
        wlan_service_lease_release(lease);
        return false;
    }
    return true;
}

static void ota_check_fail_locked(bool automatic, epd_ota_error_t err)
{
    if (automatic)
    {
        if (s_ota.state == EPD_OTA_CHECKING)
            set_state_locked(EPD_OTA_IDLE, EPD_OTA_ERR_NONE);
    }
    else
    {
        set_state_locked(EPD_OTA_ERROR, err);
    }
}

#ifdef X7P_PUBLIC_OTA
static bool public_feed(bool mirror, bool automatic, char **body, size_t *length)
{
    epd_http_request_t req = {
        .host = mirror ? X7P_CNB : X7P_SITE,
        .path = mirror ? X7P_CNB_ROOT X7P_FEED : X7P_SITE_ROOT X7P_FEED,
        .timeout_ms = 20000, .body_limit = 8192,
        .cancelled = ota_check_cancelled, .user = automatic ? (void *)1 : NULL
    };
    epd_http_response_t res = {0};
    char *payload, *signature;
    uint8_t pub[32], sig[64];
    bool valid = epd_http_perform(&req, &res) && res.status == 200 && !res.verify_flags &&
        res.body && x7p_split_feed(res.body, res.size, &payload, length, &signature) &&
        hex_to_bytes(epd_cloud_ota_pubkey_hex(), pub, sizeof(pub)) &&
        hex_to_bytes(signature, sig, sizeof(sig)) &&
        epd_ed25519_verify(pub, (const uint8_t *)payload, *length, sig);
    if (valid)
    {
        *body = memmove(res.body, payload, *length + 1);
        res.body = NULL;
    }
    epd_http_response_clear(&res);
    return valid;
}
#endif

static void run_ota_check_worker(bool automatic)
{
    wlan_lease_t lease = {0};
    char *body = NULL;
    cJSON *root = NULL;

    if (!epd_ota_configured())
    {
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        ota_check_fail_locked(automatic, EPD_OTA_ERR_UNCONFIGURED);
        rt_mutex_release(&s_ota.lock);
        return;
    }
    if (!ota_acquire_network(&lease, ota_check_cancelled, automatic ? (void *)1 : NULL))
    {
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        ota_check_fail_locked(automatic, EPD_OTA_ERR_OFFLINE);
        rt_mutex_release(&s_ota.lock);
        return;
    }

    size_t len = 0;
#ifdef X7P_PUBLIC_OTA
    bool ok = public_feed(false, automatic, &body, &len) ||
              (!ota_check_cancelled(automatic ? (void *)1 : NULL) &&
               public_feed(true, automatic, &body, &len));
#else
    char path[192];
    rt_snprintf(path, sizeof(path), "/api/v1/ota/check?lang=%s&fw_code=%lu"
                "&product=mogo-x7p&board=" DFU_PACKAGE_BOARD "&dfu_layout=" DFU_PACKAGE_LAYOUT "&pair_version=%u",
                epd_locale_get(), (unsigned long)epd_cloud_fw_version_code(), DFU_PAIR_VERSION);
    int status = 0;
    bool ok = epd_cloud_signed_request("GET", path, NULL, 0, NULL, NULL, &status, &body, &len);
    ok = ok && status == 200;
#endif
    if (!ok || !body)
    {
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        ota_check_fail_locked(automatic, EPD_OTA_ERR_NETWORK);
        rt_mutex_release(&s_ota.lock);
        goto done;
    }

    if (epd_json_parse(body, len, &root) == EPD_JSON_OK && cJSON_IsObject(root))
    {
        const cJSON *jtr = cJSON_GetObjectItemCaseSensitive(root, "build_trust");
        if (cJSON_IsString(jtr) && strcmp(jtr->valuestring, "unofficial") == 0)
        {
            rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
            ota_check_fail_locked(automatic, EPD_OTA_ERR_UNOFFICIAL);
            rt_mutex_release(&s_ota.lock);
            goto done;
        }
        const cJSON *jota = cJSON_GetObjectItemCaseSensitive(root, "ota");
        if (jota)
        {
            epd_ota_parse_offer(jota);
            /* A manual check can be the first working connection after DFU. */
            epd_ota_confirm_boot_if_due();
            int64_t now = system_time_get_utc();
            rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
            if (automatic && s_ota.automatic && s_ota.state == EPD_OTA_AVAILABLE)
                s_ota.prompt_pending = true;
            s_ota.last_checked = now;
            rt_mutex_release(&s_ota.lock);
            if (now >= 1704067200LL)
                (void)storage_record_save(OTA_CHECKED, OTA_TIME_MAGIC, 1, &now, sizeof(now));
        }
        else
        {
            rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
            ota_check_fail_locked(automatic, EPD_OTA_ERR_NETWORK);
            rt_mutex_release(&s_ota.lock);
        }
    }
    else
    {
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        ota_check_fail_locked(automatic, EPD_OTA_ERR_NETWORK);
        rt_mutex_release(&s_ota.lock);
    }

done:
    if (root) epd_json_delete(root);
    if (body) epd_app_free(body);
    wlan_service_lease_release(&lease);
}

static void run_ota_download_with_lease(wlan_lease_t *lease)
{
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    if (!s_ota.has_offer)
    {
        set_state_locked(EPD_OTA_IDLE, EPD_OTA_ERR_NONE);
        rt_mutex_release(&s_ota.lock);
        return;
    }
    epd_ota_offer_t offer = s_ota.offer;
    /* Offers are immutable throughout download, verification and install. */
    const x7p_compact_t *compact = &s_ota.compact;
    set_state_locked(EPD_OTA_DOWNLOADING, EPD_OTA_ERR_NONE);
    rt_mutex_release(&s_ota.lock);

    if (!storage_card_io_available() || !storage_session_valid(STORAGE_SD, s_ota.card_session))
    {
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        set_state_locked(EPD_OTA_ERROR, EPD_OTA_ERR_NO_SDCARD);
        rt_mutex_release(&s_ota.lock);
        return;
    }
    uint16_t port = 443u;
    char dl_path[192];
#ifdef X7P_PUBLIC_OTA
    const char *host;
#else
    char host[128], prefix[64];
    if (!epd_cloud_get_endpoint(host, sizeof(host), &port, prefix, sizeof(prefix)))
    {
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        set_state_locked(EPD_OTA_ERROR, EPD_OTA_ERR_UNCONFIGURED);
        rt_mutex_release(&s_ota.lock);
        return;
    }

    rt_snprintf(dl_path, sizeof(dl_path), "%s/api/v1/ota/packages/%lu",
                prefix, (unsigned long)offer.release_id);
#endif

    char final_path[128], part_path[136];
    rt_snprintf(final_path, sizeof(final_path), "%s/ota_%lu%s.zip", OTA_SD_DIR,
                (unsigned long)offer.version_code, compact->prefix ? ".compact" : "");
    rt_snprintf(part_path, sizeof(part_path), "%s.part", final_path);

    storage_lock();
    mkdir("/sdcard/.mogo-x7p", 0755);
    mkdir(OTA_SD_DIR, 0755);
    struct stat st;
    uint64_t existing = 0;
    bool cached = stat(final_path, &st) == 0 && (uint64_t)st.st_size == offer.package_size;
    if (cached) existing = offer.package_size;
    else if (stat(part_path, &st) == 0 && st.st_size > 0 && (uint64_t)st.st_size <= offer.package_size)
    {
        existing = (uint64_t)st.st_size;
        if (compact->prefix && existing >= compact->prefix && existing != offer.package_size)
        {
            unlink(part_path);
            existing = 0;
        }
        /* A pause may coincide with the last block. Reuse only after full verification. */
        if (existing == offer.package_size && storage_session_valid(STORAGE_SD, s_ota.card_session))
        {
            unlink(final_path);
            cached = rename(part_path, final_path) == 0;
            if (!cached) existing = 0;
        }
    }
    else
        unlink(part_path);
    struct dfs_filesystem *fs = dfs_filesystem_lookup(STORAGE_SD_ROOT);
    FATFS *fat = fs && fs->ops && !strcmp(fs->ops->name, "elm") &&
                 !strcmp(fs->path, STORAGE_SD_ROOT) ? (FATFS *)fs->data : NULL;
#if FF_MAX_SS == FF_MIN_SS
    uint32_t cluster = fat ? (uint32_t)fat->csize * FF_MIN_SS : 0;
#else
    uint32_t cluster = fat ? (uint32_t)fat->csize * fat->ssize : 0;
#endif
    storage_unlock();
    storage_info_t sinfo;
    if (!storage_info(STORAGE_SD, &sinfo) || sinfo.used > sinfo.total ||
        !x7p_download_space(sinfo.total - sinfo.used, cluster, offer.package_size, existing,
                            offer.image_sizes, compact->prefix != 0))
    {
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        set_state_locked(EPD_OTA_ERROR, EPD_OTA_ERR_NO_SPACE);
        rt_mutex_release(&s_ota.lock);
        return;
    }
#ifdef X7P_PUBLIC_OTA
    // A pause can retain the previous routes only for this reviewed offer.
    x7p_report_t *report=&s_ota.active_report;
    if (!s_ota.share_once || report->target!=offer.version_code ||
        strcmp(report->version,offer.version_name) || !x7p_report_valid(report,system_time_get_utc()))
    {
        char random[33];
        bool consent=s_ota.share_once && !cached && x7p_random_id(random);
        x7p_report_start(report,consent,consent?random:NULL,offer.version_name,
                         offer.version_code,system_time_get_utc());
    }
#endif
    if (cached) goto verify_file;

    if (!ota_acquire_network(lease, ota_dl_cancelled, NULL))
    {
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        if (s_ota.cancel_requested)
            set_state_locked(EPD_OTA_AVAILABLE, EPD_OTA_ERR_NONE);
        else if (s_ota.pause_requested)
            set_state_locked(EPD_OTA_PAUSED, EPD_OTA_ERR_NONE);
        else
            set_state_locked(EPD_OTA_ERROR, EPD_OTA_ERR_OFFLINE);
        rt_mutex_release(&s_ota.lock);
        return;
    }

    report_ota_status_cloud(offer.release_id, "downloading", epd_cloud_fw_version_code(), "");

    uint8_t *wbuf = epd_app_alloc(OTA_WRITE_BUF_SIZE, EPD_APP_PSRAM);
    if (!wbuf)
    {
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        set_state_locked(EPD_OTA_ERROR, EPD_OTA_ERR_NO_SPACE);
        rt_mutex_release(&s_ota.lock);
        return;
    }

    storage_lock();
    int fd = open(part_path, O_WRONLY | O_CREAT | (existing > 0 ? O_APPEND : O_TRUNC), 0644);
    storage_unlock();
    if (fd < 0)
    {
        epd_app_free(wbuf);
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        set_state_locked(EPD_OTA_ERROR, EPD_OTA_ERR_NO_SDCARD);
        rt_mutex_release(&s_ota.lock);
        return;
    }

    epd_http_stream_response_t resp;
    resp = (epd_http_stream_response_t){0};

    ota_dl_ctx_t ctx = {
        .fd = fd,
        .part_path = part_path,
        .compact = compact,
        .resp = &resp,
        .existing = existing,
        .status_checked = false,
        .wbuf = wbuf,
        .wlen = 0,
        .written_total = existing,
        .io_error = false,
    };
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    s_ota.downloaded_bytes = existing;
    s_ota.total_bytes = offer.package_size;
    s_ota.revision++;
    rt_mutex_release(&s_ota.lock);

    bool ok = false;
    for (unsigned attempt = 0; !ota_dl_cancelled(NULL); ++attempt)
    {
        if (attempt)
        {
            for (unsigned tick = 0; tick < attempt * 5 && !ota_dl_cancelled(NULL); ++tick)
                rt_thread_mdelay(50);
            if (ota_dl_cancelled(NULL) || !storage_session_valid(STORAGE_SD, s_ota.card_session)) break;
            if (!network_ready())
            {
                wlan_service_lease_release(lease);
                if (!ota_acquire_network(lease, ota_dl_cancelled, NULL))
                {
                    if (attempt >= 3) break;
                    continue;
                }
            }
        }
        ctx.existing = ctx.written_total;
        ctx.status_checked = ctx.range_seen = ctx.invalid_range = false;
        resp = (epd_http_stream_response_t){ .struct_size=sizeof(resp), .version=EPD_HTTP_STREAM_VERSION };
#ifdef X7P_PUBLIC_OTA
        /* Alternate only between the two pinned routes, without device credentials. */
        bool mirror = (attempt & 1u) != 0;
        host = mirror ? X7P_CNB : X7P_SITE;
        rt_snprintf(dl_path, sizeof(dl_path), mirror ? X7P_CNB_ROOT "%lu.zip" : X7P_SITE_ROOT "%lu.zip",
                    (unsigned long)offer.release_id);
        epd_http_header_t hdrs[2];
        size_t hc = 0;
        if (!mirror && report->task[0])
            hdrs[hc++] = (epd_http_header_t){ "X-Mogo-Ota-Task", report->task };
#else
        char timestamp[24], signature[65], if_range_val[32];
        if (!epd_cloud_download_auth(dl_path, timestamp, signature)) break;
        epd_http_header_t hdrs[5] = {
            { "X-EPD-Chip-ID", epd_device_id_get() },
            { "X-EPD-Timestamp", timestamp },
            { "X-EPD-Signature", signature }
        };
        size_t hc = 3;
#endif
        char range_val[48];
        if (ctx.existing || compact->prefix)
        {
            if (compact->prefix)
                rt_snprintf(range_val, sizeof(range_val), "bytes=%lu-%lu", (unsigned long)ctx.existing,
                            (unsigned long)(compact->prefix - 1));
            else rt_snprintf(range_val, sizeof(range_val), "bytes=%lu-", (unsigned long)ctx.existing);
            hdrs[hc++] = (epd_http_header_t){ "Range", range_val };
#ifndef X7P_PUBLIC_OTA
            char sha20[21];
            memcpy(sha20, offer.package_sha256, 20u);
            sha20[20] = '\0';
            rt_snprintf(if_range_val, sizeof(if_range_val), "\"%s\"", sha20);
            hdrs[hc++] = (epd_http_header_t){ "If-Range", if_range_val };
#endif
        }
        epd_http_stream_request_t req = {
            .struct_size=sizeof(req), .version=EPD_HTTP_STREAM_VERSION,
            .options=EPD_HTTP_STREAM_FIRST_BODY_DATA, .host=host, .port=port, .path=dl_path,
            .method="GET", .headers=hc ? hdrs : NULL, .header_count=hc,
            .connect_timeout_ms=15000u, .send_idle_timeout_ms=15000u, .first_data_timeout_ms=30000u,
            .idle_timeout_ms=30000u, .total_timeout_ms=600000u, .cancelled=ota_dl_cancelled,
            .on_header=ota_dl_header, .on_body=ota_dl_on_body, .user=&ctx,
            .body_limit=compact->prefix ? compact->full_size : offer.package_size
        };
        bool complete = epd_http_stream_perform(&req, &resp) &&
                        (resp.http_complete || (compact->prefix && resp.status == 200 && resp.protocol_complete));
        if (!s_ota.cancel_requested && !ctx.io_error && !resp.verify_flags &&
            (resp.status == 200 || resp.status == 206)) ota_dl_flush(&ctx);
#ifdef X7P_PUBLIC_OTA
        if (report->task[0] && !resp.verify_flags && !ctx.invalid_range &&
            (resp.status==200 || resp.status==206) && ctx.written_total>ctx.existing)
            report->routes |= mirror ? X7P_MIRROR : X7P_DIRECT;
#endif
        if (compact->prefix && ctx.written_total == compact->prefix)
        {
            if (!complete || ctx.io_error || resp.verify_flags || ctx.invalid_range ||
                (resp.status != 200 && resp.status != 206)) break;
            memcpy(ctx.wbuf, compact->tail, compact->tail_size);
            ctx.wlen = compact->tail_size;
            ota_dl_flush(&ctx);
        }
        ok = complete && !resp.verify_flags && !ctx.io_error && !ctx.invalid_range &&
             (resp.status == 200 || resp.status == 206) && ctx.written_total == offer.package_size;
        if (ok || ctx.written_total >= offer.package_size || ctx.invalid_range ||
            !x7p_download_retry(attempt, resp.status, resp.verify_flags != 0, ctx.io_error,
                                ota_dl_cancelled(NULL))) break;
    }
    if (ctx.fd >= 0)
    {
        storage_lock();
        if (fsync(ctx.fd) < 0) ctx.io_error = true;
        close(ctx.fd);
        storage_unlock();
        ctx.fd = -1;
    }
    epd_app_free(wbuf);

    if (ctx.io_error || !storage_session_valid(STORAGE_SD, s_ota.card_session))
    {
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        set_state_locked(EPD_OTA_ERROR, EPD_OTA_ERR_NO_SDCARD);
        rt_mutex_release(&s_ota.lock);
        return;
    }
    if (s_ota.cancel_requested)
    {
        storage_lock(); unlink(part_path); storage_unlock();
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        s_ota.downloaded_bytes = 0;
        set_state_locked(EPD_OTA_AVAILABLE, EPD_OTA_ERR_NONE);
        rt_mutex_release(&s_ota.lock);
        return;
    }
    if (s_ota.pause_requested)
    {
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        s_ota.downloaded_bytes = ctx.written_total;
        set_state_locked(EPD_OTA_PAUSED, EPD_OTA_ERR_NONE);
        rt_mutex_release(&s_ota.lock);
        return;
    }
    if (!ok)
    {
        if (resp.status == 416)
        {
            storage_lock(); unlink(part_path); storage_unlock();
            ctx.written_total = 0;
        }
        report_ota_status_cloud(offer.release_id, "failed", epd_cloud_fw_version_code(), "download_error");
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        s_ota.downloaded_bytes = ctx.written_total;
        set_state_locked(EPD_OTA_ERROR, EPD_OTA_ERR_NETWORK);
        rt_mutex_release(&s_ota.lock);
        return;
    }

    storage_lock();
    bool ren_ok = storage_session_valid(STORAGE_SD, s_ota.card_session);
    if (ren_ok)
    {
        unlink(final_path);
        ren_ok = rename(part_path, final_path) == 0;
    }
    storage_unlock();
    if (!ren_ok)
    {
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        set_state_locked(EPD_OTA_ERROR, EPD_OTA_ERR_NO_SDCARD);
        rt_mutex_release(&s_ota.lock);
        return;
    }

verify_file:
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    s_ota.downloaded_bytes = offer.package_size;
    s_ota.total_bytes = offer.package_size;
    set_state_locked(EPD_OTA_VERIFYING, EPD_OTA_ERR_NONE);
    rt_mutex_release(&s_ota.lock);

    epd_ota_error_t verr = EPD_OTA_ERR_NONE;
    if (!storage_session_valid(STORAGE_SD, s_ota.card_session) ||
        !verify_downloaded_package(final_path, &offer, &verr) ||
        !storage_session_valid(STORAGE_SD, s_ota.card_session))
    {
        storage_lock();
        if (storage_session_valid(STORAGE_SD, s_ota.card_session)) unlink(final_path);
        storage_unlock();
#ifdef X7P_PUBLIC_OTA
        if (verr==EPD_OTA_ERR_SIGNATURE || verr==EPD_OTA_ERR_SHA256)
            public_report(report,X7P_VERIFY_FAILED);
#endif
        report_ota_status_cloud(offer.release_id, "failed", epd_cloud_fw_version_code(),
                                verr == EPD_OTA_ERR_SIGNATURE ? "sig_mismatch" : "sha256_mismatch");
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        s_ota.downloaded_bytes = 0;
        set_state_locked(EPD_OTA_ERROR, verr ? verr : EPD_OTA_ERR_NO_SDCARD);
        rt_mutex_release(&s_ota.lock);
        return;
    }

#ifdef X7P_PUBLIC_OTA
    if (!s_ota.cancel_requested && !s_ota.pause_requested) public_report(report,X7P_SOURCE_ONLY);
#endif
    report_ota_status_cloud(offer.release_id, "verified", epd_cloud_fw_version_code(), "");
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    copy_str(s_ota.local_zip_path, sizeof(s_ota.local_zip_path), final_path);
    set_state_locked(EPD_OTA_READY_TO_INSTALL, EPD_OTA_ERR_NONE);
    rt_mutex_release(&s_ota.lock);
}

static void run_ota_download_worker(void)
{
    wlan_lease_t lease = {0};
    run_ota_download_with_lease(&lease);
    wlan_service_lease_release(&lease);
}

static void run_ota_install_worker(void)
{
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    if (s_ota.state != EPD_OTA_REBOOTING || !s_ota.local_zip_path[0])
    {
        rt_mutex_release(&s_ota.lock);
        return;
    }
    uint32_t rel_id = s_ota.offer.release_id;
    uint32_t ver_code = s_ota.offer.version_code;
    char zip_path[128];
    copy_str(zip_path, sizeof(zip_path), s_ota.local_zip_path);
    epd_ota_offer_t offer = s_ota.offer;
    rt_mutex_release(&s_ota.lock);

    /* Recheck the exact download after a possible card swap. */
    epd_ota_error_t verify_error = EPD_OTA_ERR_NONE;
    if (!storage_card_io_available() || !storage_session_valid(STORAGE_SD, s_ota.card_session) ||
        !verify_downloaded_package(zip_path, &offer, &verify_error) || !storage_card_io_available() ||
        !storage_session_valid(STORAGE_SD, s_ota.card_session))
    {
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        set_state_locked(EPD_OTA_ERROR, verify_error ? verify_error : EPD_OTA_ERR_NO_SDCARD);
        rt_mutex_release(&s_ota.lock);
#ifdef X7P_PUBLIC_OTA
        if (verify_error==EPD_OTA_ERR_SHA256 || verify_error==EPD_OTA_ERR_SIGNATURE)
            public_report(&s_ota.active_report,X7P_VERIFY_FAILED);
#endif
        return;
    }
    x7p_ota_pending_t pending = {rel_id, epd_cloud_fw_version_code(), ver_code};
    storage_lock();
    mkdir("/flash/mogo", 0755);
    storage_unlock();
#ifdef X7P_PUBLIC_OTA
    bool saved = x7p_pending_valid(&pending, sizeof(pending));
    discard_boot_report();
    const x7p_report_t *report=&s_ota.active_report;
    if (saved && report->target==ver_code && !strcmp(report->version,offer.version_name) &&
        x7p_report_valid(report,system_time_get_utc()))
        (void)storage_record_save(PUBLIC_REPORT_FILE,PUBLIC_REPORT_MAGIC,1,report,sizeof(*report));
#else
    bool saved = x7p_pending_valid(&pending, sizeof(pending)) &&
                 epd_device_encrypt_file(OTA_PENDING_PATH, DFU_PACKAGE_LAYOUT, &pending, sizeof(pending));
#endif
    if (saved) ota_stage_history(&offer);
    rt_err_t rc = saved ? epd_dfu_request(zip_path) : -RT_EIO;
    if (rc != RT_EOK)
    {
        storage_lock();
        unlink(OTA_PENDING_PATH);
        unlink(OTA_STAGED_HISTORY_FILE);
        storage_unlock();
#ifdef X7P_PUBLIC_OTA
        discard_boot_report();
        public_report(report,X7P_INSTALL_FAILED);
#endif
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        set_state_locked(EPD_OTA_ERROR, EPD_OTA_ERR_DFU_REQUEST);
        rt_mutex_release(&s_ota.lock);
    }
}

/* One worker owns both the POST and changes to the durable marker. */
static void confirm_boot_worker(void)
{
#ifdef X7P_PUBLIC_OTA
    int64_t now=system_time_get_utc();
    if (now<1704067200) return;
    if (!x7p_report_valid(&s_ota.boot_report,now)) { discard_boot_report(); return; }
    if (!network_ready()) return;
    // Reserve an attempt before the POST so a reset cannot create an unbounded retry loop.
    if (++s_ota.boot_report.attempts>2 ||
        !storage_record_save(PUBLIC_REPORT_FILE,PUBLIC_REPORT_MAGIC,1,&s_ota.boot_report,sizeof(s_ota.boot_report)))
    {
        discard_boot_report();
        return;
    }
    bool installed=epd_cloud_fw_version_code()==s_ota.boot_report.target &&
                   !strcmp(EPD_FW_VERSION,s_ota.boot_report.version);
    int status=public_report(&s_ota.boot_report,installed?X7P_INSTALLED:X7P_VERSION_MISMATCH);
    x7p_receipt_result(&s_ota.receipt,status,rt_tick_get(),rt_tick_from_millisecond(15000u));
    if (!s_ota.receipt.delay || s_ota.boot_report.attempts>=2) discard_boot_report();
#else
    epd_cloud_status_t cloud;
    epd_cloud_get_status(&cloud);
    if (!network_ready() || !cloud.configured) return;
    if (cloud.busy)
    {
        /* The cloud worker signals once its check-in releases the connection. */
        return;
    }
    uint32_t current = epd_cloud_fw_version_code();
    bool ok = current == s_ota.pending_target_ver;
    int status = report_ota_status_cloud(s_ota.pending_release_id, ok ? "installed" : "boot_failed",
                                         s_ota.pending_from_ver, ok ? "" : "version_mismatch");
    x7p_receipt_result(&s_ota.receipt, status, rt_tick_get(), rt_tick_from_millisecond(15000u));
    if (status != 200) return;

    s_ota.boot_pending_confirm = false;
    storage_lock();
    unlink(OTA_PENDING_PATH);
    storage_unlock();
    /* Any notification created since this boot belongs to a newer offer. */
    rt_kprintf("epd_ota: boot confirmed ok=%u cur=%lu target=%lu\n",
               (unsigned)ok, (unsigned long)current, (unsigned long)s_ota.pending_target_ver);
#endif
}

static void ota_worker_entry(void *arg)
{
    (void)arg;
    for (;;)
    {
        rt_int32_t wait_ticks = RT_WAITING_FOREVER;
        if (s_ota.boot_pending_confirm && s_ota.receipt.delay)
            wait_ticks = (rt_int32_t)x7p_receipt_left(&s_ota.receipt, rt_tick_get());
        rt_uint32_t recved = 0;
        rt_err_t ev_rc = rt_event_recv(&s_ota.ev,
                                       EV_OTA_CHECK_NOW | EV_OTA_CHECK_AUTO | EV_OTA_DOWNLOAD | EV_OTA_BOOT_CONFIRM | EV_OTA_INSTALL,
                                       RT_EVENT_FLAG_OR | RT_EVENT_FLAG_CLEAR,
                                       wait_ticks, &recved);
        if (ev_rc != RT_EOK) recved = 0;

        if (s_ota.boot_pending_confirm &&
            (s_ota.receipt.delay || (recved & EV_OTA_BOOT_CONFIRM)) &&
            !x7p_receipt_left(&s_ota.receipt, rt_tick_get()))
        {
            s_ota.receipt.delay = 0;
            if (!(recved & (EV_OTA_DOWNLOAD | EV_OTA_INSTALL | EV_OTA_CHECK_NOW | EV_OTA_CHECK_AUTO)) &&
                sleep_guard_acquire_drain(&s_ota_hold))
            {
                confirm_boot_worker();
                sleep_guard_release(&s_ota_hold);
            }
        }
        if (recved & (EV_OTA_CHECK_NOW | EV_OTA_CHECK_AUTO))
        {
            bool automatic = (recved & EV_OTA_CHECK_NOW) == 0;
            if (sleep_guard_acquire_drain(&s_ota_hold))
            {
                run_ota_check_worker(automatic);
                sleep_guard_release(&s_ota_hold);
            }
            else
            {
                rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
                if (s_ota.state == EPD_OTA_CHECKING)
                    ota_check_fail_locked(automatic, EPD_OTA_ERR_NETWORK);
                rt_mutex_release(&s_ota.lock);
            }
        }
        /* Active OTA download must cancel auto-sleep preparation so Wi-Fi is not
         * suspended mid-transfer; sleep_guard_acquire() keeps radio/UI awake. */
        if (recved & EV_OTA_DOWNLOAD)
        {
            if (sleep_guard_acquire(&s_ota_hold))
            {
                run_ota_download_worker();
                sleep_guard_release(&s_ota_hold);
            }
            else
            {
                rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
                if (s_ota.state == EPD_OTA_DOWNLOADING ||
                    s_ota.state == EPD_OTA_AVAILABLE ||
                    s_ota.state == EPD_OTA_PAUSED)
                    set_state_locked(EPD_OTA_ERROR, EPD_OTA_ERR_NETWORK);
                rt_mutex_release(&s_ota.lock);
            }
        }
        if (recved & EV_OTA_INSTALL)
        {
            run_ota_install_worker();
        }
    }
}

/* ---------- Public API ---------- */

void epd_ota_init(void)
{
    ensure_ota_zeroed();
    if (s_ota.initialized) return;
    s_ota.initialized = true;
    ota_load_and_promote_history();
    if (epd_ota_configured())
    {
        uint8_t value = 1;
        s_ota.automatic = !storage_record_load(OTA_PREF, OTA_PREF_MAGIC, 1, &value, sizeof(value)) || value != 0;
        int64_t last = 0;
        if (storage_record_load(OTA_CHECKED, OTA_TIME_MAGIC, 1, &last, sizeof(last)))
            s_ota.last_checked = last;
    }

#ifdef X7P_PUBLIC_OTA
    if (storage_record_load(PUBLIC_REPORT_FILE,PUBLIC_REPORT_MAGIC,1,&s_ota.boot_report,sizeof(s_ota.boot_report)))
    {
        s_ota.boot_pending_confirm=true;
        s_ota.receipt.start=rt_tick_get();
        s_ota.receipt.delay=rt_tick_from_millisecond(OTA_CONFIRM_MS);
    }
#else
    x7p_ota_pending_t pending = {0};
    size_t bytes = 0;
    if (epd_cloud_is_configured() && epd_device_decrypt_file(OTA_PENDING_PATH, DFU_PACKAGE_LAYOUT, &pending, sizeof(pending), &bytes) &&
        x7p_pending_valid(&pending, bytes))
    {
        s_ota.pending_release_id = pending.release;
        s_ota.pending_target_ver = pending.target;
        s_ota.pending_from_ver = pending.from;
        s_ota.boot_pending_confirm = true;
        s_ota.receipt.delay = rt_tick_from_millisecond(OTA_CONFIRM_MS);
    }
#endif

    if (epd_ota_configured())
    {
        s_ota.worker = epd_thread_create_psram("epd_ota", ota_worker_entry, NULL, 10240u, 24u, 10u);
        if (s_ota.worker) rt_thread_startup(s_ota.worker);
    }
}

void epd_ota_confirm_boot_if_due(void)
{
    if (s_ota_zeroed && s_ota.worker)
        rt_event_send(&s_ota.ev, EV_OTA_BOOT_CONFIRM);
}

static const char *offer_string(const cJSON *obj, const char *field)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, field);
    return cJSON_IsString(item) ? item->valuestring : NULL;
}

static uint32_t offer_number(const cJSON *obj, const char *field, uint32_t limit)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, field);
    if (!cJSON_IsNumber(item) || !(item->valuedouble > 0 && item->valuedouble <= limit))
        return 0;
    uint32_t n = (uint32_t)item->valuedouble;
    return item->valuedouble == n ? n : 0;
}

#if defined(X7P_PUBLIC_OTA) && defined(PKG_USING_MBEDTLS)
/* Hash actual flash, not the app version. Users may have skipped a loader
 * migration or installed a custom font in the resource partition. */
static bool compact_base_matches(const epd_ota_offer_t *offer, const cJSON *item, unsigned mask)
{
    static const uint32_t addresses[] = { 0, BUILTIN_RESOURCE_START_ADDR, DFU_ACPU_FLASH_START_ADDR,
        CUSTOM_EPD_WAVE_TABLE_START_ADDR, DFU_LOADER_START_ADDR, FLASH_TABLE_START_ADDR };
    static const uint32_t limits[] = { 0, BUILTIN_RESOURCE_SIZE, DFU_ACPU_FLASH_SIZE,
        CUSTOM_EPD_WAVE_TABLE_SIZE, DFU_LOADER_SIZE - 2 * DFU_SECTOR_SIZE, FLASH_TABLE_SIZE };
    uint8_t expected[32], digest[32];
    if (!hex_to_bytes(offer_string(item, "base"), expected, sizeof(expected))) return false;
    uint8_t *buf = epd_app_alloc(8192, EPD_APP_PSRAM);
    if (!buf) return false;
    mbedtls_sha256_context hash;
    mbedtls_sha256_init(&hash);
    bool ok = mbedtls_sha256_starts_ret(&hash, 0) == 0;
    for (unsigned i = 1; ok && i < DFU_PACKAGE_MAX_IMAGES; ++i)
    {
        if (mask & (1u << i)) continue;
        uint32_t size = i < DFU_TARGET_DFU ? offer->image_sizes[i] :
            offer_number(item, i == DFU_TARGET_DFU ? "dfu_size" : "ftab_size", limits[i]);
        ok = size && size <= limits[i];
        for (uint32_t off = 0; ok && off < size;)
        {
            uint32_t n = size - off;
            if (n > 8192) n = 8192;
            ok = dfu_flash_read(addresses[i] + off, buf, n) && !mbedtls_sha256_update_ret(&hash, buf, n);
            off += n;
        }
    }
    ok = ok && !mbedtls_sha256_finish_ret(&hash, digest) && !memcmp(expected, digest, sizeof(digest));
    mbedtls_sha256_free(&hash);
    epd_app_free(buf);
    return ok;
}

static void select_compact(epd_ota_offer_t *offer, const cJSON *item, x7p_compact_t *compact)
{
    if (!cJSON_IsObject(item) || offer->image_sizes[DFU_TARGET_DFU]) return;
    unsigned mask = offer_number(item, "mask", 14);
    uint32_t prefix = offer_number(item, "prefix", OTA_ZIP_LIMIT);
    const char *tail = offer_string(item, "tail");
    size_t bytes = tail ? strlen(tail) / 2 : 0;
    const char *sha = offer_string(item, "sha256"), *sig = offer_string(item, "sig");
    uint8_t signature[64];
    if (!(mask & 1u) || !prefix || !bytes || bytes > sizeof(compact->tail) ||
        prefix + bytes >= offer->package_size || !hex_to_bytes(tail, compact->tail, bytes) ||
        !is_valid_sha256_hex(sha) || !hex_to_bytes(sig, signature, sizeof(signature)) ||
        !compact_base_matches(offer, item, mask)) return;
    compact->full_size = offer->package_size;
    compact->prefix = prefix;
    compact->tail_size = bytes;
    offer->package_size = prefix + bytes;
    copy_str(offer->package_sha256, sizeof(offer->package_sha256), sha);
    copy_str(offer->package_sig, sizeof(offer->package_sig), sig);
    for (unsigned i = 1; i <= DFU_TARGET_WAVEFORM; ++i)
        if (!(mask & (1u << i))) offer->image_sizes[i] = 0;
}
#endif

static void accept_offer(const epd_ota_offer_t *offer, const x7p_compact_t *compact);

void epd_ota_parse_offer(const cJSON *jota)
{
    if (!cJSON_IsObject(jota))
    {
        epd_ota_on_checkin_offer(NULL);
        return;
    }
    epd_ota_offer_t offer;
    memset(&offer, 0, sizeof(offer));
    const cJSON *f;
    offer.release_id = offer_number(jota, "release_id", UINT32_MAX);
    f = cJSON_GetObjectItemCaseSensitive(jota, "version_name");
    if (cJSON_IsString(f)) copy_str(offer.version_name, sizeof(offer.version_name), f->valuestring);
    offer.version_code = offer_number(jota, "version_code", UINT32_MAX);
    f = cJSON_GetObjectItemCaseSensitive(jota, "build_id");
    if (cJSON_IsString(f)) copy_str(offer.build_id, sizeof(offer.build_id), f->valuestring);
    f = cJSON_GetObjectItemCaseSensitive(jota, "changelog");
    if (cJSON_IsString(f)) copy_str(offer.changelog, sizeof(offer.changelog), f->valuestring);
    f = cJSON_GetObjectItemCaseSensitive(jota, "package_url");
    if (cJSON_IsString(f)) copy_str(offer.package_url, sizeof(offer.package_url), f->valuestring);
    offer.package_size = offer_number(jota, "package_size", OTA_ZIP_LIMIT);
    if (!offer.package_size) offer.package_size = offer_number(jota, "package_bytes", OTA_ZIP_LIMIT);
    f = cJSON_GetObjectItemCaseSensitive(jota, "package_sha256");
    if (cJSON_IsString(f)) copy_str(offer.package_sha256, sizeof(offer.package_sha256), f->valuestring);
    f = cJSON_GetObjectItemCaseSensitive(jota, "package_sig");
    if (cJSON_IsString(f)) copy_str(offer.package_sig, sizeof(offer.package_sig), f->valuestring);
    f = cJSON_GetObjectItemCaseSensitive(jota, "is_mandatory");
    if (!cJSON_IsBool(f)) f = cJSON_GetObjectItemCaseSensitive(jota, "mandatory");
    offer.mandatory = cJSON_IsBool(f) && cJSON_IsTrue(f);
    const cJSON *sizes = cJSON_GetObjectItemCaseSensitive(jota, "image_sizes");
    static const char *const names[] = {"main","resources","acpu","waveform","dfu","ftab"};
    for (unsigned i = 0; i < DFU_PACKAGE_MAX_IMAGES; ++i)
        offer.image_sizes[i] = offer_number(sizes, names[i], OTA_ZIP_LIMIT);
    if (offer_number(jota, "pair_version", UINT32_MAX) != DFU_PAIR_VERSION ||
        !x7p_offer_matches(offer_string(jota, "product"), offer_string(jota, "board"),
                           offer_string(jota, "layout")) ||
        cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(jota, "migrate_flash_config")) ||
        !x7p_space_available(UINT64_MAX, 1, offer.package_size, 0, offer.image_sizes))
    {
        epd_ota_on_checkin_offer(NULL);
        return;
    }

    if (offer.release_id > 0 && offer.version_code > epd_cloud_fw_version_code() && offer.package_sha256[0])
    {
#if defined(X7P_PUBLIC_OTA) && defined(PKG_USING_MBEDTLS)
        x7p_compact_t compact = {0};
        select_compact(&offer, cJSON_GetObjectItemCaseSensitive(jota, "compact"), &compact);
        accept_offer(&offer, &compact);
#else
        epd_ota_on_checkin_offer(&offer);
#endif
    }
    else
        epd_ota_on_checkin_offer(NULL);
}

void epd_ota_on_checkin_offer(const epd_ota_offer_t *offer)
{
    accept_offer(offer, NULL);
}

static void accept_offer(const epd_ota_offer_t *offer, const x7p_compact_t *compact)
{
    ensure_ota_zeroed();
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    if (!offer || offer->release_id == 0 ||
        offer->version_code <= epd_cloud_fw_version_code() ||
        !is_valid_sha256_hex(offer->package_sha256))
    {
        if (s_ota.state == EPD_OTA_AVAILABLE || s_ota.state == EPD_OTA_IDLE ||
            s_ota.state == EPD_OTA_CHECKING)
        {
            s_ota.has_offer = false;
            set_state_locked(EPD_OTA_UP_TO_DATE, EPD_OTA_ERR_NONE);
        }
        rt_mutex_release(&s_ota.lock);
        return;
    }

    if (s_ota.state == EPD_OTA_DOWNLOADING || s_ota.state == EPD_OTA_VERIFYING ||
        s_ota.state == EPD_OTA_READY_TO_INSTALL || s_ota.state == EPD_OTA_REBOOTING)
    {
        rt_mutex_release(&s_ota.lock);
        return;
    }

    bool changed = (!s_ota.has_offer || s_ota.offer.version_code != offer->version_code);
    if (changed && s_ota.state == EPD_OTA_PAUSED)
        s_ota.downloaded_bytes = 0;
    if (compact) s_ota.compact = *compact;
    else memset(&s_ota.compact, 0, sizeof(s_ota.compact));
    s_ota.offer = *offer;
    s_ota.has_offer = true;
    s_ota.total_bytes = offer->package_size;
    set_state_locked(EPD_OTA_AVAILABLE, EPD_OTA_ERR_NONE);
    rt_mutex_release(&s_ota.lock);

    if (changed)
    {
        char ntext[128];
        unsigned long mb10 = (unsigned long)(((uint64_t)offer->package_size * 10u + 524288u) / 1048576u);
        rt_snprintf(ntext, sizeof(ntext),
                    ota_is_en() ? "%s available (%lu.%lu MiB)" : "%s 可更新 (%lu.%lu MiB)",
                    offer->version_name, mb10 / 10u, mb10 % 10u);
        publish_ota_notification(offer->version_name, ntext, false);
    }
}

bool epd_ota_automatic(void) { return s_ota_zeroed && s_ota.automatic; }

bool epd_ota_set_automatic(bool enabled)
{
    uint8_t value = enabled;
    if (!epd_ota_configured() ||
        !storage_record_save(OTA_PREF, OTA_PREF_MAGIC, 1, &value, sizeof(value))) return false;
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    s_ota.automatic = value;
    if (!enabled) s_ota.prompt_pending = false;
    rt_mutex_release(&s_ota.lock);
    return true;
}

static bool start_ota_check(bool automatic)
{
    ensure_ota_zeroed();
    if (!epd_ota_configured())
    {
        if (!automatic)
        {
            rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
            set_state_locked(EPD_OTA_ERROR, EPD_OTA_ERR_UNCONFIGURED);
            rt_mutex_release(&s_ota.lock);
        }
        return false;
    }
    if (!s_ota.worker)
    {
        s_ota.worker = epd_thread_create_psram("epd_ota", ota_worker_entry, NULL, 10240u, 24u, 10u);
        if (s_ota.worker) rt_thread_startup(s_ota.worker);
    }
    if (!s_ota.worker) return false;
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    if (s_ota.state == EPD_OTA_CHECKING || s_ota.state == EPD_OTA_DOWNLOADING ||
        s_ota.state == EPD_OTA_VERIFYING || s_ota.state == EPD_OTA_REBOOTING)
    {
        rt_mutex_release(&s_ota.lock);
        return false;
    }
    s_ota.cancel_requested = false;
    set_state_locked(EPD_OTA_CHECKING, EPD_OTA_ERR_NONE);
    rt_mutex_release(&s_ota.lock);
    rt_event_send(&s_ota.ev, automatic ? EV_OTA_CHECK_AUTO : EV_OTA_CHECK_NOW);
    return true;
}

/* UI loop only. No periodic wakeups or automatic installs; may borrow a
 * temporary STA Wi-Fi lease when due and battery permits. */
void epd_ota_auto_process(void)
{
    static uint32_t polled, attempted;
    uint32_t now = rt_tick_get();
    if (now - polled < 30u * RT_TICK_PER_SECOND) return;
    polled = now;
#ifdef X7P_PUBLIC_OTA
    if (s_ota_zeroed && s_ota.boot_pending_confirm) epd_ota_confirm_boot_if_due();
#endif
    if (!epd_ota_automatic()) return;
    if (attempted && now - attempted < 300u * RT_TICK_PER_SECOND) return;
    battery_snapshot_t bat = {0};
    battery_get_snapshot(&bat);
    if (bat.running && bat.percentage_valid && bat.percentage < 10 &&
        !(bat.usb_present || (bat.charge_valid && bat.charging))) return;
    if (!network_ready() && !wlan_service_has_saved_network()) return;
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    bool idle = s_ota.state == EPD_OTA_IDLE || s_ota.state == EPD_OTA_UP_TO_DATE ||
                (s_ota.state == EPD_OTA_ERROR && !s_ota.has_offer);
    int64_t last = s_ota.last_checked;
    rt_mutex_release(&s_ota.lock);
    if (idle && x7p_auto_due(true, system_time_get_utc(), last) && start_ota_check(true))
        attempted = now;
}

bool epd_ota_release_card(void)
{
    if (!s_ota_zeroed) return true;
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    if (s_ota.state == EPD_OTA_DOWNLOADING) s_ota.pause_requested = true;
    bool ready = s_ota.state != EPD_OTA_DOWNLOADING && s_ota.state != EPD_OTA_VERIFYING &&
                 s_ota.state != EPD_OTA_REBOOTING;
    if (s_ota.state == EPD_OTA_READY_TO_INSTALL)
        set_state_locked(EPD_OTA_AVAILABLE, EPD_OTA_ERR_NONE);
    rt_mutex_release(&s_ota.lock);
    return ready;
}

bool epd_ota_check_now(void)
{
    return start_ota_check(false);
}

bool epd_ota_prompt_pending(void)
{
    if (!s_ota_zeroed) return false;
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    bool pending = s_ota.prompt_pending && s_ota.state == EPD_OTA_AVAILABLE;
    rt_mutex_release(&s_ota.lock);
    return pending;
}

void epd_ota_prompt_seen(uint32_t revision)
{
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    if (s_ota.revision == revision) s_ota.prompt_pending = false;
    rt_mutex_release(&s_ota.lock);
}

static bool start_download(bool reviewed, uint32_t revision, uint32_t session, bool share_once)
{
    ensure_ota_zeroed();
    if (!epd_ota_configured()) return false;
    if (!s_ota.worker)
    {
        s_ota.worker = epd_thread_create_psram("epd_ota", ota_worker_entry, NULL, 10240u, 24u, 10u);
        if (s_ota.worker) rt_thread_startup(s_ota.worker);
    }
    if (!s_ota.worker) return false;
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    if (!s_ota.has_offer || (reviewed && (s_ota.revision != revision || session != storage_card_session())) ||
        (s_ota.state != EPD_OTA_AVAILABLE && s_ota.state != EPD_OTA_PAUSED &&
         s_ota.state != EPD_OTA_READY_TO_INSTALL))
    {
        rt_mutex_release(&s_ota.lock);
        return false;
    }
    s_ota.cancel_requested = false;
    s_ota.pause_requested = false;
#ifdef X7P_PUBLIC_OTA
    s_ota.share_once=reviewed && share_once;
    if (!s_ota.share_once || s_ota.card_session!=session || s_ota.state!=EPD_OTA_PAUSED)
        memset(&s_ota.active_report,0,sizeof(s_ota.active_report));
#else
    (void)share_once;
#endif
    s_ota.card_session = session;
    set_state_locked(EPD_OTA_DOWNLOADING, EPD_OTA_ERR_NONE);
    rt_mutex_release(&s_ota.lock);
    rt_event_send(&s_ota.ev, EV_OTA_DOWNLOAD);
    return true;
}

bool epd_ota_start_download(void)
{
    return start_download(false, 0, storage_card_session(), false);
}

bool epd_ota_start_reviewed(uint32_t revision, uint32_t session, bool share_once)
{
    return start_download(true, revision, session, share_once);
}

void epd_ota_pause_download(void)
{
    if (!s_ota_zeroed) return;
    s_ota.pause_requested = true;
}

void epd_ota_cancel_download(void)
{
    if (!s_ota_zeroed) return;
    s_ota.cancel_requested = true;
}

bool epd_ota_install_now(void)
{
    ensure_ota_zeroed();
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    if (s_ota.state != EPD_OTA_READY_TO_INSTALL || !s_ota.local_zip_path[0] ||
        !storage_card_io_available() || !storage_session_valid(STORAGE_SD, s_ota.card_session))
    {
        rt_mutex_release(&s_ota.lock);
        return false;
    }
    rt_mutex_release(&s_ota.lock);

    /* Battery >= 30% or charging / USB power gate */
    battery_snapshot_t bat;
    battery_get_snapshot(&bat);
    if (!x7p_install_power(bat.usb_present, bat.charging, bat.percentage_valid, bat.percentage))
    {
        rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
        set_state_locked(EPD_OTA_ERROR, EPD_OTA_ERR_LOW_BATTERY);
        rt_mutex_release(&s_ota.lock);
        return false;
    }

    if (!s_ota.worker)
    {
        s_ota.worker = epd_thread_create_psram("epd_ota", ota_worker_entry, NULL, 10240u, 24u, 10u);
        if (s_ota.worker) rt_thread_startup(s_ota.worker);
    }
    if (!s_ota.worker) return false;

    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    if (s_ota.state != EPD_OTA_READY_TO_INSTALL || !storage_card_io_available() ||
        !storage_session_valid(STORAGE_SD, s_ota.card_session))
    {
        rt_mutex_release(&s_ota.lock);
        return false;
    }
    set_state_locked(EPD_OTA_REBOOTING, EPD_OTA_ERR_NONE);
    rt_mutex_release(&s_ota.lock);

    /* Execute flash write + epd_dfu_request() on 10 KiB PSRAM worker stack so
     * callers on smaller shell or native UI stacks never risk STKOF overflow. */
    rt_event_send(&s_ota.ev, EV_OTA_INSTALL);
    return true;
}

void epd_ota_clear_cache(void)
{
    ensure_ota_zeroed();
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    if (s_ota.state == EPD_OTA_DOWNLOADING ||
        s_ota.state == EPD_OTA_VERIFYING ||
        s_ota.state == EPD_OTA_REBOOTING)
    {
        rt_mutex_release(&s_ota.lock);
        return;
    }
    if (!storage_card_io_available())
    {
        rt_mutex_release(&s_ota.lock);
        return;
    }
    storage_lock();
    DIR *d = opendir(OTA_SD_DIR);
    if (d)
    {
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL)
        {
            if (!x7p_cache_file(ent->d_name)) continue;
            char full[192];
            rt_snprintf(full, sizeof(full), "%s/%s", OTA_SD_DIR, ent->d_name);
            unlink(full);
        }
        closedir(d);
    }
    storage_unlock();
    s_ota.local_zip_path[0] = '\0';
    s_ota.downloaded_bytes = 0;
    if (s_ota.state == EPD_OTA_READY_TO_INSTALL || s_ota.state == EPD_OTA_PAUSED)
        set_state_locked(s_ota.has_offer ? EPD_OTA_AVAILABLE : EPD_OTA_IDLE, EPD_OTA_ERR_NONE);
    rt_mutex_release(&s_ota.lock);
}

bool epd_ota_last_changelog(epd_ota_history_t *out)
{
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!s_ota_zeroed) return false;
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    *out = s_ota.history;
    rt_mutex_release(&s_ota.lock);
    return out->valid;
}

void epd_ota_get_snapshot(epd_ota_snapshot_t *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!s_ota_zeroed) return;
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    out->state = s_ota.state;
    out->error = s_ota.error;
    out->revision = s_ota.revision;
    out->has_offer = s_ota.has_offer;
    out->offer = s_ota.offer;
    out->downloaded_bytes = s_ota.downloaded_bytes;
    out->total_bytes = s_ota.total_bytes;
    if (s_ota.total_bytes > 0)
    {
        uint64_t pct = (s_ota.downloaded_bytes * 100u) / s_ota.total_bytes;
        out->progress_pct = (uint8_t)(pct > 100u ? 100u : pct);
    }
    copy_str(out->local_zip_path, sizeof(out->local_zip_path), s_ota.local_zip_path);
    rt_mutex_release(&s_ota.lock);
}

bool epd_ota_has_badge(bool *out_ready_to_install)
{
    if (out_ready_to_install) *out_ready_to_install = false;
    if (!s_ota_zeroed || !s_ota.has_offer) return false;
    epd_ota_state_t st = s_ota.state;
    if (st == EPD_OTA_READY_TO_INSTALL)
    {
        if (out_ready_to_install) *out_ready_to_install = true;
        return true;
    }
    return (st == EPD_OTA_AVAILABLE || st == EPD_OTA_DOWNLOADING ||
            st == EPD_OTA_PAUSED || st == EPD_OTA_VERIFYING);
}

bool epd_ota_consume_mandatory_prompt(epd_ota_offer_t *out_offer)
{
    if (!s_ota_zeroed) return false;
    rt_mutex_take(&s_ota.lock, RT_WAITING_FOREVER);
    bool show = false;
    if (s_ota.has_offer && s_ota.offer.mandatory &&
        (s_ota.state == EPD_OTA_AVAILABLE || s_ota.state == EPD_OTA_READY_TO_INSTALL))
    {
        int64_t now = system_time_get_utc();
        if (s_ota.last_mandatory_prompt_ver != s_ota.offer.version_code ||
            (now > 0 && (now - s_ota.last_mandatory_prompt_utc) >= 86400LL))
        {
            s_ota.last_mandatory_prompt_ver = s_ota.offer.version_code;
            s_ota.last_mandatory_prompt_utc = now;
            if (out_offer) *out_offer = s_ota.offer;
            show = true;
        }
    }
    rt_mutex_release(&s_ota.lock);
    return show;
}
