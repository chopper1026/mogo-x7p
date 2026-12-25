// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "services/device_log.h"
#include "portal_protocol.h"

typedef enum { WEB_SIGNATURE, WEB_SAVE_SIGNATURE, WEB_WALLPAPER, WEB_LOGS } portal_command_t;
typedef struct {
    portal_command_t command;
    uint32_t session;
    union {
        char signature[64];
        char path[PORTAL_PATH_MAX];
        device_log_status_t logs;
    };
} portal_job_t;

/* One HTTP worker, one outstanding job. Only the native thread touches UI state. */
bool portal_ui_request(portal_job_t *job);
void portal_ui_process(bool (*allowed)(void));
