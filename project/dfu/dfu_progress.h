/* SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include "dfu_display.h"
#include <stdio.h>
#include <string.h>

/* The resource area can be mid-erase. Only use glyphs in the loader. */
static void panel_card(int y, int height)
{
    /* 24 px radius. Coordinates follow the native upgrade page. */
    int inset=24;
    for (int i=0; i<24; ++i)
    {
        int previous=inset;
        while (inset && (25-inset)*(25-inset) + (24-i)*(24-i) <= 24*24) --inset;
        int length=i ? previous-inset+1 : 564;
        dfu_display_rect(36+inset,y+i,length,1,true);
        dfu_display_rect(36+inset,y+height-i-1,length,1,true);
        if (i) {
            dfu_display_rect(648-inset-length,y+i,length,1,true);
            dfu_display_rect(648-inset-length,y+height-i-1,length,1,true);
        }
    }
    dfu_display_rect(36,y+24,1,height-48,true);
    dfu_display_rect(647,y+24,1,height-48,true);
}

static void dfu_progress_panel(const char *phase, const char *target,
                               unsigned percent, bool font_update)
{
    const char *title = font_update ? "字体更新" : "系统升级";
    const char *stage = !strcmp(phase, "Preparing") ? "正在解压" :
                        !strcmp(phase, "Checking") ? "正在检查" :
                        !strcmp(phase, "Writing") ? "正在写入" :
                        !strcmp(phase, "Verifying") ? "正在校验" :
                        !strcmp(phase, "Update complete") ? "更新完成" :
                        !strcmp(phase, "Updating waveform") ? "正在更新波形" : "正在准备";
    dfu_display_clear();
    dfu_display_text(286, 105, title);
    panel_card(204, 114);
    dfu_display_text(62, 247, "安装阶段");
    const char *step = !strcmp(phase, "Updating waveform") ? "Waveform" :
                       !strcmp(phase, "Update complete") ? "Complete" : phase;
    dfu_display_text(622 - (int)strlen(step) * DFU_DISPLAY_CHAR_WIDTH, 249, step);
    panel_card(352, 282);
    dfu_display_text(62, 390, stage);
    if (target) dfu_display_text(62, 457, target);
    char label[12];
    snprintf(label, sizeof(label), "%u%%", percent);
    dfu_display_text(622 - (int)strlen(label) * DFU_DISPLAY_CHAR_WIDTH, 392, label);
    dfu_display_rect(62, 554, 560, 12, true);
    dfu_display_rect(64, 556, 556, 8, false);
    dfu_display_rect(64, 556, 556 * (int)percent / 100, 8, true);
    dfu_display_text(62, 700, percent==100 ? "即将自动重启" : "请保持供电  请勿拔卡");
    dfu_display_text(62, 758, percent==100 ? "Restarting..." : "Keep power and card in");
}
