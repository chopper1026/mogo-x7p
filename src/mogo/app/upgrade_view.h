// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "display/canvas.h"
#include "cloud/epd_ota.h"

typedef enum {
    UPGRADE_VIEW_MAIN = 0,
    UPGRADE_VIEW_CONFIRM,
    UPGRADE_VIEW_HISTORY,
    UPGRADE_VIEW_SHARE,
} upgrade_mode_t;

typedef enum {
    UPGRADE_NONE, UPGRADE_CHECK, UPGRADE_DOWNLOAD, UPGRADE_PAUSE, UPGRADE_CONFIRM,
    UPGRADE_SHARE_ONCE, UPGRADE_LATER, UPGRADE_TOGGLE, UPGRADE_HISTORY, UPGRADE_CLOSE_HISTORY
} upgrade_action_t;

static inline bool upgrade_confirming(upgrade_mode_t mode) {
    return mode==UPGRADE_VIEW_CONFIRM || mode==UPGRADE_VIEW_SHARE;
}

upgrade_action_t upgrade_hit(epd_ota_state_t state, upgrade_mode_t mode,
                             bool configured, bool has_history, int x, int y);
void upgrade_draw(mogo_canvas_t *fb, const epd_ota_snapshot_t *ota,
                  const epd_ota_history_t *history, const char *version,
                  const char *build_date, bool configured, bool automatic,
                  upgrade_mode_t mode, bool english);
bool upgrade_progress_due(unsigned before, unsigned now, uint32_t elapsed);
void upgrade_progress_delta(mogo_canvas_t *fb, unsigned before, unsigned now,
                            uint64_t downloaded, uint64_t total);

/* Foreground consent is consumed once, even if installation is refused. */
typedef struct { uint32_t release, session; } upgrade_consent_t;
bool upgrade_take_install(upgrade_consent_t *consent, const epd_ota_snapshot_t *ota, uint32_t session);
