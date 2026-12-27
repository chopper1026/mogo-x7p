// SPDX-License-Identifier: GPL-3.0-only
#include "quick.h"
#include "frontlight.h"
#include <string.h>

static int level(const light_drag_t *d) {
    if (d->menu) return quick_level(d->item,d->x);
    return d->x<=42?0:d->x>=642?100:(d->x-42)/6;
}
static frontlight_mode_t tone(int v) {
    return v==0?FRONTLIGHT_COOL:v==100?FRONTLIGHT_WARM:FRONTLIGHT_MIXED;
}

void light_drag_start(light_drag_t *d,const quick_status_t *menu,quick_action_t item,int x) {
    *d=(light_drag_t){.menu=menu,.item=item,.x=x,.active=true,.applied=-1,.painted=-1};
}

static bool preview_page(int v) {
    mogo_rect_t r={42,316,600,24};
    uint8_t *strip=native_slider_buffer(r);
    if (!strip) return false;
    for (int y=0;y<r.h;y++) {
        memset(strip,0,6*v);
        if (v<100) memset(strip+6*v,y>=9 && y<15?0:255,r.w-6*v);
        strip+=r.w;
    }
    return native_slider_send(r);
}

/* Called once after draining the touch FIFO. Hardware follows the latest
 * point independently of the 22 ms factory slider repaint cadence. */
bool light_drag_process(light_drag_t *d) {
    if (!d->active) return true;
    int v=level(d);
    if (d->applied!=v) {
        if (!d->menu || d->menu->light) {
            bool ok=d->item==Q_TEMPERATURE?frontlight_preview_mode(tone(v)):frontlight_preview(v);
            if (!ok) return false;
        }
        d->applied=v;
    }
    /* Three-stop tone uses a single clean GRAY4 partial repaint on release. */
    if (d->item==Q_TEMPERATURE) return true;
    int pos=v;
    if (d->fallback || pos==d->painted || (d->submitted && native_elapsed(d->frame_at)<22)) return true;
    /* The driver can decline fast scans, notably in the cold. Preserve
     * live hardware control and let the ordinary release repaint settle it. */
    d->frame_at=native_ms();
    d->submitted=true;
    bool sent=d->menu?quick_preview_slider(d->menu,d->item,d->x):preview_page(v);
    if (sent) d->painted=pos;
    else d->fallback=true;
    return true;
}

bool light_drag_finish(light_drag_t *d,bool commit,uint8_t *previous) {
    if (!d->active) return true;
    d->active=false;
    int v=level(d);
    bool ok=true;
    if (commit) {
        if (d->item==Q_TEMPERATURE) ok=frontlight_set_mode(tone(v));
        else {
            if (!d->menu || d->menu->light) ok=frontlight_commit(v);
            if (ok && v) *previous=v;
        }
    }
    if (!commit || !ok) frontlight_cancel_preview();
    native_slider_stop();
    return ok;
}
