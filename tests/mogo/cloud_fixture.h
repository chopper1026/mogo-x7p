// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <cJSON.h>

#define RT_EOK 0
#define EPD_JSON_OK 0
#define epd_app_free free
#define epd_json_delete cJSON_Delete
typedef int rt_err_t;
typedef int rt_thread_t;
typedef struct { bool connected; } wlan_radio_status_t;
typedef struct { bool active; } wlan_lease_t;
static bool wifi=true,saved_wifi,lease_active,temp_wifi,hotspot,upgrade;
static unsigned lease_acquires,lease_releases;
static void (*pending)(void *);
static inline int wlan_service_radio_status(wlan_radio_status_t *s) { s->connected=wifi || temp_wifi; return 0; }
static inline bool wlan_service_has_saved_network(void) { return saved_wifi; }
static inline int wlan_service_lease_acquire(wlan_lease_t *lease) {
    assert(lease && !lease_active);
    lease->active=false;
    if (!wifi && !saved_wifi) return -1;
    lease->active=true;
    lease_active=true;
    ++lease_acquires;
    if (!wifi) temp_wifi=true;
    return 0;
}
static inline bool wlan_service_lease_wait_ready(wlan_lease_t *lease,uint32_t timeout_ms,
                                                 bool (*cancelled)(void *),void *ctx) {
    assert(lease && lease->active && lease_active && timeout_ms>=10000);
    if (cancelled && cancelled(ctx)) return false;
    return wifi || temp_wifi;
}
static inline void wlan_service_lease_release(wlan_lease_t *lease) {
    if (!lease || !lease->active) return;
    assert(lease_active);
    lease->active=false;
    lease_active=false;
    temp_wifi=false;
    ++lease_releases;
}
static int epd_thread_create_psram(const char *name,void (*run)(void *),void *arg,int n,int p,int slice) {
    assert(name && run && !arg && n>=16384 && p && slice && !pending);
    pending=run;
    return 1;
}
static int rt_thread_startup(int thread) { assert(thread); return 0; }
static void rt_thread_delete(int thread) { (void)thread;assert(false); }
static int epd_json_parse(const char *data,size_t n,cJSON **root) {
    assert(n==strlen(data));
    *root=cJSON_Parse(data);
    return *root?0:-1;
}

#include "sleep_guard.h"
#include "storage_file.h"
#include "portal/portal.h"
#include "cloud/epd_ota.h"
static unsigned card_id=5;
static bool locked;
void portal_snapshot(portal_snapshot_t *p) { *p=(portal_snapshot_t){.hotspot_requested=hotspot}; }
void epd_ota_get_snapshot(epd_ota_snapshot_t *p) {
    *p=(epd_ota_snapshot_t){.state=upgrade?EPD_OTA_DOWNLOADING:EPD_OTA_IDLE};
}
bool storage_card_io_available(void) { return true; }
bool storage_session_valid(storage_volume_t volume,uint32_t id) { return volume==STORAGE_SD && id==card_id; }
void storage_lock(void) { assert(!locked); locked=true; }
void storage_unlock(void) { assert(locked); locked=false; }
bool sleep_guard_acquire_drain(sleep_guard_owner_t *g) { assert(!g->held);g->held=true;return true; }
void sleep_guard_release(sleep_guard_owner_t *g) { assert(g->held);g->held=false; }
bool epd_cloud_is_configured(void) { return true; }
