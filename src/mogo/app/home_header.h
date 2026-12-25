// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "lock_clock.h"
#include "services/reading_journal_model.h"

typedef struct {
    lock_face_t face;
    bool wifi,bluetooth;
} home_status_t;

static inline bool home_status_changed(home_status_t a,home_status_t b) {
    return a.face.valid!=b.face.valid || a.face.hour!=b.face.hour || a.face.minute!=b.face.minute ||
        a.face.charge.percent!=b.face.charge.percent || a.face.charge.charging!=b.face.charge.charging ||
        a.wifi!=b.wifi || a.bluetooth!=b.bluetooth;
}
void status_radio_icon(mogo_canvas_t *,int x,int y,bool bluetooth);
void status_bar_draw(mogo_canvas_t *,home_status_t,bool dark);
void status_battery_draw(mogo_canvas_t *,int x,int cy,lock_charge_t charge,int ink,int paper);
static inline void home_status_draw(mogo_canvas_t *c,home_status_t status) {
    status_bar_draw(c,status,false);
}
int home_streak_draw(mogo_canvas_t *,const reading_streak_view_t *,bool english);

/* UI-thread profile. Avatar is an optional packed 82 x 82 GRAY4 thumbnail. */
void home_hour_format(bool hour24);
void home_identity(const char *signature,const uint8_t *avatar,bool full);
void home_avatar_draw(mogo_canvas_t *,int x,int y,int size,const uint8_t *pixels);
bool home_avatar_custom(mogo_canvas_t *,int x,int y,int size);
bool home_full_refresh(void);
