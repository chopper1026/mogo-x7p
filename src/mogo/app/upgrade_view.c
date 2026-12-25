// SPDX-License-Identifier: GPL-3.0-only
#include "upgrade_view.h"
#include "chart_paint.h"
#include <stdio.h>

upgrade_action_t upgrade_hit(epd_ota_state_t state,bool confirm,int x,int y) {
    if (confirm) {
        if (state!=EPD_OTA_READY_TO_INSTALL || y<842 || y>=906) return UPGRADE_NONE;
        if (x>=60 && x<320) return UPGRADE_LATER;
        return x>=364 && x<624?UPGRADE_INSTALL:UPGRADE_NONE;
    }
    if (x>=36 && x<648 && y>=662 && y<776) return UPGRADE_TOGGLE;
    if (x<60 || x>=624 || y<550 || y>=612) return UPGRADE_NONE;
    switch (state) {
        case EPD_OTA_READY_TO_INSTALL: return UPGRADE_CONFIRM;
        case EPD_OTA_AVAILABLE: case EPD_OTA_PAUSED: return UPGRADE_DOWNLOAD;
        case EPD_OTA_DOWNLOADING: return UPGRADE_PAUSE;
        case EPD_OTA_VERIFYING: case EPD_OTA_REBOOTING: case EPD_OTA_CHECKING: return UPGRADE_NONE;
        default: return UPGRADE_CHECK;
    }
}

#define TR(zh,en) (english?(en):(zh))
static void upgrade_label(mogo_canvas_t *fb,int y,int px,const char *value) {
    ui_line(fb,62,y,555,40,px,value,ALIGN_LEFT,0,15);
}
static void upgrade_button(mogo_canvas_t *fb,mogo_rect_t r,const char *value,bool strong) {
    if (strong) ui_fill_round_rect_raw(fb,r,r.h/2,0);
    else ui_draw_round_rect_raw(fb,r,r.h/2,0);
    ui_line(fb,r.x+r.w/2,r.y+r.h/2,r.w-16,r.h-10,24,value,ALIGN_CENTER,strong?15:0,strong?0:15);
}
void upgrade_draw(mogo_canvas_t *fb,const epd_ota_snapshot_t *s,const char *version,
                  bool configured,bool automatic,bool confirm,bool english) {
    ui_draw_round_rect_raw(fb,(mogo_rect_t){36,204,612,114},26,0);
    ui_line(fb,62,261,155,40,25,TR("当前版本","Version"),ALIGN_LEFT,0,15);
    ui_line(fb,622,261,390,56,26,version,ALIGN_RIGHT,0,15);
    if (confirm && s->state==EPD_OTA_READY_TO_INSTALL) {
        ui_draw_round_rect_raw(fb,(mogo_rect_t){36,356,612,574},26,0);
        upgrade_label(fb,400,30,TR("发现新版本","New version"));
        upgrade_label(fb,463,27,s->offer.version_name);
        upgrade_label(fb,511,24,TR("更新内容","Changes"));
        ui_wrap(fb,(mogo_rect_t){62,540,555,204},22,*s->offer.changelog?s->offer.changelog:TR("本次更新暂无说明","No release notes"),4,ALIGN_LEFT,0);
        upgrade_label(fb,790,22,TR("升级期间保持供电，请勿拔出 TF 卡","Keep power connected and the TF card inserted"));
        upgrade_button(fb,(mogo_rect_t){60,842,260,64},TR("稍后","Later"),false);
        upgrade_button(fb,(mogo_rect_t){364,842,260,64},TR("重启更新","Install"),true);
        return;
    }
    ui_draw_round_rect_raw(fb,(mogo_rect_t){36,352,612,282},26,0);
    upgrade_label(fb,398,28,TR("联网升级","Online update"));
    const char *detail=TR("检查 X7P 测试版本","Check the X7P test channel");
    const char *action=TR("检查更新","Check for updates");
    bool active=false;
    char progress[48];
    switch (s->state) {
        case EPD_OTA_CHECKING: detail=action=TR("正在检查","Checking"); break;
        case EPD_OTA_UP_TO_DATE: detail=TR("已是最新版本","Up to date"); break;
        case EPD_OTA_AVAILABLE: detail=TR("发现新版本","New version"); action=TR("开始更新","Download"); active=true; break;
        case EPD_OTA_DOWNLOADING:
            snprintf(progress,sizeof progress,TR("正在下载 %u%%","Downloading %u%%"),(unsigned)s->progress_pct);
            detail=progress;
            action=TR("暂停下载","Pause");
            mogo_fill(fb,(mogo_rect_t){62,502,560,6},10);
            mogo_fill(fb,(mogo_rect_t){62,502,560*s->progress_pct/100,6},0);
            break;
        case EPD_OTA_PAUSED: detail=TR("下载已暂停","Paused"); action=TR("继续下载","Resume"); break;
        case EPD_OTA_VERIFYING: detail=action=TR("正在校验","Verifying"); break;
        case EPD_OTA_READY_TO_INSTALL: detail=TR("签名校验通过","Signature verified"); action=TR("安装更新","Install update"); active=true; break;
        case EPD_OTA_REBOOTING: detail=action=TR("准备重启","Preparing restart"); break;
        case EPD_OTA_ERROR:
            if (s->error==EPD_OTA_ERR_NO_SPACE) detail=TR("TF 卡空间不足","Not enough TF card space");
            else if (s->error==EPD_OTA_ERR_NO_SDCARD) detail=TR("请检查 TF 卡","Check the TF card");
            else if (s->error==EPD_OTA_ERR_LOW_BATTERY) detail=TR("请连接电源后重试","Connect power and retry");
            else if (s->error==EPD_OTA_ERR_SIGNATURE || s->error==EPD_OTA_ERR_SHA256)
                detail=TR("升级包校验失败","Verification failed");
            else if (s->error==EPD_OTA_ERR_DFU_REQUEST) detail=TR("无法启动升级","Could not start update");
            else detail=TR("请检查 Wi-Fi 和更新服务","Check Wi-Fi and the update service");
            break;
        default: break;
    }
    upgrade_label(fb,447,21,configured?detail:TR("离线固件未配置更新服务","Offline firmware"));
    if (s->has_offer && s->state!=EPD_OTA_DOWNLOADING) upgrade_label(fb,491,24,s->offer.version_name);
    if (!configured) return;
    upgrade_button(fb,(mogo_rect_t){60,550,564,62},action,active);
    ui_draw_round_rect_raw(fb,(mogo_rect_t){36,662,612,114},26,0);
    ui_line(fb,62,698,460,40,25,TR("自动检查 OTA 更新","Automatic updates"),ALIGN_LEFT,0,15);
    ui_line(fb,62,741,460,40,19,TR("每 12 小时静默检查","Check silently every 12 hours"),ALIGN_LEFT,0,15);
    ui_fill_round_rect_raw(fb,(mogo_rect_t){546,697,76,44},22,automatic?0:170);
    ui_fill_round_rect_raw(fb,(mogo_rect_t){automatic?582:550,701,36,36},18,255);
}
