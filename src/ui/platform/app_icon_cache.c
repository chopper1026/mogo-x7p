/* SPDX-License-Identifier: Apache-2.0 */
#include "platform/app_icon_cache.h"
#include "platform/app_image.h"
#include "icons/ui_icons.h"
#include "storage.h"
#include <stdio.h>
#include <string.h>

const epd_app_entry_t *app_icon_find_entry(const char *app_id)
{
    if (!app_id || !app_id[0]) return NULL;
    for (unsigned i = 0; i < app_catalog_count(); ++i)
    {
        const epd_app_entry_t *entry = app_catalog_get(i);
        if (entry && !strcmp(entry->id, app_id)) return entry;
    }
    return NULL;
}

const char *app_icon_display_name(const char *app_id)
{
    const epd_app_entry_t *entry = app_icon_find_entry(app_id);
    if (entry && entry->name[0]) return entry->name;
    return app_id ? app_id : "";
}

bool app_icon_bind(lv_obj_t *image, const epd_app_entry_t *entry, int32_t size, bool *is_file)
{
    if (!image) return false;
    bool ok = entry && entry->icon;
    lv_image_set_src(image, ok ? entry->icon : &ui_icon_quick);
    if (is_file) *is_file = false;
    if (size > 0)
    {
        lv_obj_set_size(image, size, size);
        lv_image_set_inner_align(image, LV_IMAGE_ALIGN_CONTAIN);
    }
    return ok;
}

bool app_icon_bind_id(lv_obj_t *image, const char *app_id, int32_t size, const lv_image_dsc_t *fallback)
{
    if (!image) return false;
    const epd_app_entry_t *entry = app_icon_find_entry(app_id);
    if (entry) return app_icon_bind(image, entry, size, NULL);
    epd_app_image_release(image);
    lv_image_set_src(image, fallback ? fallback : &ui_icon_quick);
    if (size > 0)
    {
        lv_obj_set_size(image, size, size);
        lv_image_set_inner_align(image, LV_IMAGE_ALIGN_CONTAIN);
    }
    return false;
}
