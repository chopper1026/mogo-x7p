/* SPDX-License-Identifier: Apache-2.0 */
#ifndef EPD_CLOUD_H
#define EPD_CLOUD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct
{
    bool configured;
    bool registered;
    bool busy;
    char build_trust[16];     /* "test" / "" */
    char host[128];
    uint16_t port;
    int last_http_status;
    int64_t last_checkin_utc;
    uint32_t checkin_count;
} epd_cloud_status_t;

/** Initialize cloud service. In open-source default builds (OFF / empty URL),
 *  does zero network I/O, zero thread creation, zero timers, and zero wakeups. */
void epd_cloud_init(void);

/** True only when cloud is enabled and has a valid HTTPS base URL. */
bool epd_cloud_is_configured(void);

/** Current firmware monotonic version code (EPD_FW_VERSION_CODE_VAL). */
uint32_t epd_cloud_fw_version_code(void);

/** Build-time Ed25519 OTA manifest verification public key hex (64 chars). */
const char *epd_cloud_ota_pubkey_hex(void);

/** Parsed cloud HTTPS endpoint components (valid when epd_cloud_is_configured()). */
bool epd_cloud_get_endpoint(char *host_out, size_t host_cap, uint16_t *port_out,
                            char *prefix_out, size_t prefix_cap);

/** Read cloud service status snapshot (nonblocking). */
void epd_cloud_get_status(epd_cloud_status_t *out);

/** Trigger nonblocking piggyback check-in (no-op if unconfigured or network down). */
void epd_cloud_trigger_checkin(void);

/** Monotonic counter incremented after each check-in attempt finishes (including failures). */
uint32_t epd_cloud_checkin_seq(void);

/** Shared signed HTTPS helper for epd_ota & epd_cloud (runs on worker thread).
 *  path_and_query must start with '/' (e.g. "/api/v1/ota/check?lang=zh_cn").
 *  Signature is computed over path without query string to match FastAPI request.url.path.
 *  Caller frees *out_body with epd_app_free(). */
bool epd_cloud_signed_request(const char *method, const char *path_and_query,
                              const void *req_body, size_t req_len,
                              const char *content_type, const char *content_encoding,
                              int *out_status, char **out_body, size_t *out_len);

/** Signed streaming GET for a package at the configured endpoint. */
bool epd_cloud_download_auth(const char *path, char timestamp[24], char signature[65]);

#ifdef __cplusplus
}
#endif

#endif /* EPD_CLOUD_H */
