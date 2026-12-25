#ifndef APP_CATALOG_H
#define APP_CATALOG_H

#include "storage_file_internal.h"
#define GUI_APP_ID_MAX_LEN 16
#include "storage_file.h"

#define EPD_APP_DIRECTORY STORAGE_FLASH_APPS
#define EPD_APP_MAX_WIDGETS 2u

typedef struct
{
    char id[24];
    char title[32];
    uint8_t tpl;
    uint8_t size_mask;
} epd_app_widget_decl_t;

typedef struct
{
    char id[GUI_APP_ID_MAX_LEN];
    char name[48];
    const void *icon;
    char icon_file[160];
    bool has_settings;
    bool resources_only;
    bool background;
    bool handles_content;
    bool lockscreen;
    bool sleep_cover;
    uint8_t widget_count;
    epd_app_widget_decl_t widgets[EPD_APP_MAX_WIDGETS];
    uint32_t version, data_version;
    char build_id[65];
    storage_volume_t volume;
} epd_app_entry_t;

/* Platform-only lookup in the SDK executable registration table. */
bool app_catalog_is_builtin(const char *id);
bool app_catalog_refresh(void);
/* Worker publishes a generation only; the UI thread reads metadata and images. */
void app_catalog_changed(void);
uint32_t app_catalog_revision(void);
/* UI thread: drain file users before unmount. */
bool app_catalog_release_storage(void);
/* UI thread: preserve applications that drained their TF work. */
bool app_catalog_release_tf_export(uint32_t release_id);
unsigned app_catalog_count(void);
const epd_app_entry_t *app_catalog_get(unsigned index);
bool app_catalog_lockscreen_available(const char *id);

#endif
