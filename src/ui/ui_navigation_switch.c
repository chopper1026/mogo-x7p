#include "ui_navigation.h"
#include "gui_app_int.h"
#include "platform/app_catalog.h"
#include "platform/epd_power.h"
#include "boards/board_service.h"
#include "storage_file_internal.h"
#include "storage_internal.h"
#include "ui_shell.h"
#include "system_reset.h"
#include "oobe_store.h"
#include "sleep_guard.h"
#include <rthw.h>
#include <string.h>

#define DBG_TAG "ui.nav"
#define DBG_LVL DBG_INFO
#include <rtdbg.h>

/* Queue only compiled-in destinations. The SDK still owns the page stack.
 * Execute outside the LVGL callback that requested the transition. */
static struct {
    _intent target;
    ui_page_id_t page;
    bool pending;
    sleep_guard_owner_t hold;
} nav;

bool ui_navigation_busy(void) { return nav.pending; }

bool ui_navigation_cancel(void)
{
    if (!nav.pending) return false;
    nav.pending = false;
    sleep_guard_release(&nav.hold);
    return true;
}

static bool blocked(const char *id)
{
    return ui_shell_locked() || board_power_pending() || epd_power_sleeping() ||
           storage_changing() || storage_release_requested() ||
           (system_reset_blocks_apps() && strcmp(id, "settings")) || oobe_blocks_apps();
}

rt_err_t ui_navigation_request(intent_t intent)
{
    const _intent *input = intent;
    if (!input || !input->content_len || input->content_len >= INTENT_MAX_LEN ||
        input->content[input->content_len - 1] || !app_catalog_is_builtin(input->content))
        return -RT_EINVAL;
    if (blocked(input->content)) return -RT_EBUSY;
    if (!nav.pending) {
        nav.hold.id = "navigation";
        if (!sleep_guard_acquire(&nav.hold)) return -RT_EBUSY;
    }
    nav.target = *input;
    nav.page = UI_PAGE_COUNT;
    nav.pending = true;
    epd_power_notify();
    return RT_EOK;
}

bool ui_navigation_run(const char *app)
{
    if (!app || !*app || strlen(app) >= GUI_APP_ID_MAX_LEN) return false;
    intent_t intent = intent_init(app);
    if (!intent) return false;
    rt_err_t result = ui_navigation_request(intent);
    intent_deinit(intent);
    return result == RT_EOK;
}

bool ui_navigation_run_page(const char *app, ui_page_id_t page)
{
    if (page < UI_PAGE_HOME || page >= UI_PAGE_COUNT || !ui_navigation_run(app)) return false;
    if (!nav.pending) return ui_navigation_open(page);
    nav.page = page;
    return true;
}

void ui_navigation_process(void)
{
    if (!nav.pending) return;
    _intent target = nav.target;
    ui_page_id_t page = nav.page;
    ui_navigation_cancel();
    if (blocked(target.content)) return;
    int rc = intent_runapp(&target);
    gui_app_exec_now();
    if (rc != RT_EOK || !gui_app_is_actived(target.content) ||
        (page != UI_PAGE_COUNT && !ui_navigation_open(page))) {
        LOG_W("built-in page unavailable: %s (%d)", target.content, rc);
        ui_shell_navigation_failed();
    }
}
