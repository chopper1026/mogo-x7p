// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "display/canvas.h"
#include "cloud/epd_ota.h"

typedef enum {
    UPGRADE_NONE, UPGRADE_CHECK, UPGRADE_DOWNLOAD, UPGRADE_PAUSE, UPGRADE_CONFIRM,
    UPGRADE_LATER, UPGRADE_TOGGLE
} upgrade_action_t;

upgrade_action_t upgrade_hit(epd_ota_state_t state,bool confirm,int x,int y);
void upgrade_draw(mogo_canvas_t *fb,const epd_ota_snapshot_t *ota,const char *version,
                  bool configured,bool automatic,bool confirm,bool english);
bool upgrade_progress_due(unsigned before,unsigned now,uint32_t elapsed);
void upgrade_progress_delta(mogo_canvas_t *fb,unsigned before,unsigned now);

/* Foreground consent is consumed once, even if installation is refused. */
typedef struct { uint32_t release, session; } upgrade_consent_t;
bool upgrade_take_install(upgrade_consent_t *consent,const epd_ota_snapshot_t *ota,uint32_t session);
