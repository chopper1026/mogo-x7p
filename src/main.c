#include "../project/dfu/dfu_package.h"
#include "../project/dfu/dfu_records.h"
#include "epd_app_profile.h"
#include <rtthread.h>
#include "board_service.h"
#include "boards/board_pm.h"
#include "platform/epd_panel_init.h"
#include "platform/epd_power.h"
#include "platform/epd_memory_manager.h"
#include "epd_json.h"
#include "network.h"
#include "bt_pan.h"
#include "network_time.h"
#include "wlan_service.h"
#include "device_identity.h"
#include "system_info.h"
#include "oobe_store.h"
#include "system_reset.h"
#include "ui_settings.h"
#include "platform/epd_device_id.h"
#include "platform/epd_crash_capture.h"
#include "services/cloud/epd_eval.h"
#include "services/cloud/epd_cloud.h"
#include "services/cloud/epd_ota.h"
#include "platform/epd_operation_runtime.h"
#include "platform/epd_resource_runtime.h"
#include "platform/app_memory_pressure.h"
#include "platform/app_recovery.h"
#include "app_service_internal.h"
#include "network_internal.h"
#include "ui_settings_internal.h"
#include "reminder_internal.h"
#include "mogo_native.h"
#include "services/x7p_clean_boot.h"

/* Fixed offset after the vector table. Pairs are size and CRC32 in DFU order. */
__attribute__((used, section(".x7p_layout"))) const struct {
    char layout[16];
    uint32_t images[6];
    dfu_version_t firmware;
} mogo_flash_layout = {
    DFU_PACKAGE_LAYOUT,
    {X7P_BIND_0, X7P_BIND_1, X7P_BIND_2, X7P_BIND_3, X7P_BIND_4, X7P_BIND_5},
    {DFU_VERSION_MARK, EPD_APP_FW_VERSION_CODE, ~EPD_APP_FW_VERSION_CODE}
};
_Static_assert(EPD_APP_FW_VERSION_CODE>0 && EPD_APP_FW_VERSION_CODE<UINT32_MAX,"Invalid firmware version");

#define DBG_TAG "main"
#define DBG_LVL DBG_INFO
#include <rtdbg.h>

int main(void)
{
    if (epd_power_init() != RT_EOK) return -RT_ERROR;
    board_pm_init();
    board_boot_low_battery_guard();
    board_boot_power_key_guard();
    rt_err_t ret = mogo_devices_init();
    if (ret != RT_EOK) { LOG_E("LCD open failed: %d",ret); return ret; }
    if (epd_memory_sdk_init() != EPD_MEMORY_OK) return -RT_ERROR;
    epd_json_init();
    const epd_resource_runtime_config_t resources = {
        .pressure = app_memory_pressure_request,
    };
    if (!epd_operation_runtime_init() || epd_resource_runtime_init(&resources) != 0)
    {
        LOG_E("Application resource runtime initialization failed");
        return -RT_ERROR;
    }
    ret = epd_panel_boot();
    if (ret != RT_EOK)
    {
        LOG_E("EPD initialization refresh failed: %d", ret);
        return ret;
    }

    /* 内部文件系统挂载到 /flash，TF 卡挂载到 /sdcard，并启动热插拔服务。 */
    board_start_filesystem();

    epd_device_id_init();
    system_reset_init();
    const bool clean = !system_reset_blocks_apps() && x7p_clean_pending();
    if (clean && network_reset_hold() != RT_EOK)
        LOG_W("Cannot pause wireless during clean install");
    app_recovery_init();
    oobe_init();
    epd_crash_capture_post_boot();
    epd_eval_init();
    ret = network_init();
    if (ret != RT_EOK) LOG_W("network init failed: %d", ret);
    char device_name[DEVICE_IDENTITY_NAME_CAPACITY] = DEVICE_IDENTITY_DEFAULT_NAME;
    ret = device_identity_init();
    if (ret != RT_EOK) LOG_W("device name load failed: %d", ret);
    device_identity_get_name(device_name, sizeof(device_name));
    ret = btpan_init(device_name);
    if (ret != RT_EOK) LOG_W("btpan init failed: %d", ret);
    if (!system_reset_blocks_apps()) ui_settings_init();
    ret = wlan_service_start(!system_reset_blocks_apps() && ui_settings_enabled(UI_SETTING_WIFI));
    if (ret != RT_EOK && ret != -RT_ENOSYS) LOG_W("WLAN service init failed: %d", ret);
    if (clean && !x7p_clean_finish())
        LOG_E("Clean install wireless reset incomplete");
    ret = network_time_init();
    if (ret != RT_EOK) LOG_W("time init failed: %d", ret);
    epd_cloud_init();
    epd_ota_init();

    system_info_emit_boot_banner();
    return mogo_main();
}
