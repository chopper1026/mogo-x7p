// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "display/canvas.h"
#include "cloud/epd_ota.h"

typedef enum {
    UPGRADE_NONE, UPGRADE_CHECK, UPGRADE_DOWNLOAD, UPGRADE_PAUSE, UPGRADE_CONFIRM,
    UPGRADE_LATER, UPGRADE_INSTALL, UPGRADE_TOGGLE
} upgrade_action_t;

upgrade_action_t upgrade_hit(epd_ota_state_t state,bool confirm,int x,int y);
void upgrade_draw(mogo_canvas_t *fb,const epd_ota_snapshot_t *ota,const char *version,
                  bool configured,bool automatic,bool confirm,bool english);
