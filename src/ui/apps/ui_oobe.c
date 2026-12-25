// SPDX-License-Identifier: GPL-3.0-only
#include "ui_oobe.h"
#include "ui_internal.h"
#include "platform/epd_app.h"
#include "platform/epd_refresh.h"
#include "services/oobe_store.h"
#include "gui_app_int.h"

enum { BEGIN_READING = -20 };
void ui_oobe_create(lv_obj_t *screen) {
    label_create(screen,"mogo",42,188,600,ui_font_title());
    label_create(screen,"墨云芯 X7pro",42,268,600,ui_font_body());
    label_create(screen,"将 TXT 或 EPUB 复制到 TF 卡的 books 目录。",42,443,600,ui_font_body());
    label_create(screen,"左右滑动或按侧键翻页，轻触顶部返回书架。",42,620,600,ui_font_body());
    button_create(screen,42,955,600,112,"开始阅读",BEGIN_READING);
}
bool ui_oobe_action(int *target) {
    if (!target) return false;
    if (*target==NAV_BACK) return true;
    if (*target!=BEGIN_READING) return false;
    if (oobe_mark_complete()!=RT_EOK) {
        epd_app_toast("无法保存设置，请检查内部存储",2500);
        return true;
    }
    if (gui_app_goback()==RT_EOK) gui_app_exec_now();
    epd_refresh_request_full();
    return true;
}
