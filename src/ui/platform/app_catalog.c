#include "app_service_internal.h"
#include "storage_internal.h"
#include "app_catalog.h"
#include "portal.h"
#include "ai_settings.h"
#include "speech/speech_internal.h"
#include "speech/speech_settings.h"

#include <string.h>
#include <rthw.h>
static uint32_t revision;
void app_catalog_changed(void)
{
    rt_base_t level=rt_hw_interrupt_disable();
    ++revision;
    rt_hw_interrupt_enable(level);
}
uint32_t app_catalog_revision(void) { return revision; }
bool app_catalog_is_builtin(const char *id) { return id && !strcmp(id,"Main"); }

static bool release_storage(uint32_t release_id)
{
    bool portal_idle = portal_release_storage();
    ai_settings_stop();
    speech_settings_stop();
    speech_stop_all();
    speech_process();
    if (release_id) app_service_stop_tf_modules(release_id);
    else app_service_stop_modules();
    app_service_process();
    return portal_idle && ai_settings_idle() && speech_settings_idle() && speech_idle() &&
           !(release_id ? app_service_tf_modules_running(release_id) : app_service_modules_running());
}

bool app_catalog_release_storage(void) { return release_storage(0); }
bool app_catalog_release_tf_export(uint32_t release_id) { return release_storage(release_id); }

