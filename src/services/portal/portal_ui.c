// SPDX-License-Identifier: GPL-3.0-only
#include "portal_ui.h"
#include "settings_screen.h"
#include "services/wall_art.h"
#include "system_reset_guard.h"
#include <rthw.h>

static enum { IDLE, PENDING, RUNNING, DONE } state;
static portal_job_t slot;
static bool success;

bool portal_ui_request(portal_job_t *job)
{
    rt_base_t level=rt_hw_interrupt_disable();
    if (state!=IDLE) { rt_hw_interrupt_enable(level); return false; }
    slot=*job;
    state=PENDING;
    rt_hw_interrupt_enable(level);
    for (unsigned i=0;;i++) {
        rt_thread_mdelay(10);
        level=rt_hw_interrupt_disable();
        if (state==DONE || (state==PENDING && i>=300)) {
            bool ok=state==DONE && success;
            if (ok) *job=slot;
            state=IDLE;
            rt_hw_interrupt_enable(level);
            return ok;
        }
        rt_hw_interrupt_enable(level);
    }
}

void portal_ui_process(bool (*allowed)(void))
{
    rt_base_t level=rt_hw_interrupt_disable();
    if (state!=PENDING) { rt_hw_interrupt_enable(level); return; }
    state=RUNNING;
    rt_hw_interrupt_enable(level);
    bool ok=false;
    if (allowed()) switch (slot.command) {
    case WEB_LOGS:
        slot.logs=device_log_status();
        ok=true;
        break;
    case WEB_SIGNATURE:
    case WEB_SAVE_SIGNATURE:
        ok=settings_signature(slot.signature,slot.command==WEB_SAVE_SIGNATURE);
        break;
    case WEB_WALLPAPER:
        if (storage_session_valid(STORAGE_SD,slot.session) && system_reset_write_allowed()) {
            book_wallpaper_t choice={0};
            ok=gallery_read(&choice,slot.path,slot.session) && home_wallpaper_set_image(&choice,false);
            book_wallpaper_clear(&choice);
        }
        break;
    }
    level=rt_hw_interrupt_disable();
    success=ok;
    state=DONE;
    rt_hw_interrupt_enable(level);
}
