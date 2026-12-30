// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "display/canvas.h"
#include "portal/portal.h"
#include "usb_card_reader.h"
#include "storage.h"

typedef struct {
    portal_snapshot_t network;
    portal_upload_t upload;
    storage_info_t card;
    char station[33];
    bool hotspot, show_url, failed, connected, connecting, timed_out;
} transfer_view_t;

static inline bool transfer_ready(const transfer_view_t *v) {
    const portal_snapshot_t *s=&v->network;
    return s->phase==PORTAL_ON && s->url[0] && !v->failed &&
        (v->hotspot ? !s->lan && s->hotspot_requested :
                      s->lan && v->connected && !s->hotspot_requested);
}

typedef enum { TRANSFER_NONE, TRANSFER_BACK, TRANSFER_JOIN, TRANSFER_WEB,
               TRANSFER_ACTION } transfer_control_t;
transfer_control_t transfer_hit(int x,int y,bool hotspot);
void transfer_network_draw(mogo_canvas_t *,const transfer_view_t *,bool english);
void transfer_usb_draw(mogo_canvas_t *,usb_card_reader_status_t,uint64_t capacity,bool waiting,bool english);
