// SPDX-License-Identifier: GPL-3.0-only
#include "upgrade_view.h"
#include "chart_paint.h"
#include "../../../assets/mogo/upgrade.inc"
#include <stdio.h>
#if __has_include("x7p_lab_config.h")
#include "x7p_lab_config.h"
#endif

#include <string.h>

#define TR(zh,en) (english?(en):(zh))

bool upgrade_take_install(upgrade_consent_t *consent,const epd_ota_snapshot_t *s,uint32_t session) {
    bool same=consent->release && consent->release==s->offer.release_id && consent->session==session;
    if (same && (s->state==EPD_OTA_DOWNLOADING || s->state==EPD_OTA_VERIFYING)) return false;
    *consent=(upgrade_consent_t){0};
    return same && s->state==EPD_OTA_READY_TO_INSTALL;
}

static bool hit_rect(int x,int y,mogo_rect_t r) {
    return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}

upgrade_action_t upgrade_hit(epd_ota_state_t state,upgrade_mode_t mode,
                             bool configured,bool has_history,int x,int y) {
    if (mode==UPGRADE_VIEW_HISTORY) {
        return hit_rect(x,y,(mogo_rect_t){192,920,300,68})?UPGRADE_CLOSE_HISTORY:UPGRADE_NONE;
    }
    if (upgrade_confirming(mode)) {
        if (state!=EPD_OTA_AVAILABLE && state!=EPD_OTA_READY_TO_INSTALL && state!=EPD_OTA_PAUSED) return UPGRADE_NONE;
#ifdef X7P_PUBLIC_OTA
        if (hit_rect(x,y,(mogo_rect_t){44,767,596,104})) return UPGRADE_SHARE_ONCE;
#endif
        if (hit_rect(x,y,(mogo_rect_t){44,896,276,76})) return UPGRADE_LATER;
        return hit_rect(x,y,(mogo_rect_t){364,896,276,76})?UPGRADE_DOWNLOAD:UPGRADE_NONE;
    }
    bool downloading=state==EPD_OTA_DOWNLOADING;
    if (configured && hit_rect(x,y,(mogo_rect_t){44,downloading?932:896,596,118}))
        return UPGRADE_TOGGLE;
    if (has_history && hit_rect(x,y,(mogo_rect_t){44,downloading?678:558,596,downloading?222:296}))
        return UPGRADE_HISTORY;
    if (!configured) return UPGRADE_NONE;
    if (downloading)
        return hit_rect(x,y,(mogo_rect_t){428,524,192,72})?UPGRADE_PAUSE:UPGRADE_NONE;
    if (!hit_rect(x,y,(mogo_rect_t){162,418,360,68})) return UPGRADE_NONE;
    switch (state) {
        case EPD_OTA_READY_TO_INSTALL: case EPD_OTA_AVAILABLE: return UPGRADE_CONFIRM;
#ifdef X7P_PUBLIC_OTA
        case EPD_OTA_PAUSED: return UPGRADE_CONFIRM;
#else
        case EPD_OTA_PAUSED: return UPGRADE_DOWNLOAD;
#endif
        case EPD_OTA_VERIFYING: case EPD_OTA_REBOOTING: case EPD_OTA_CHECKING: return UPGRADE_NONE;
        default: return UPGRADE_CHECK;
    }
}

/* ---- Scheme A anti-aliased GRAY4 primitives (0=black .. 15=white) ---- */

static void draw_disc(mogo_canvas_t *fb,int cx,int cy,int r,uint8_t fg) {
    if (r<=0) return;
    int inner=r>2?r-2:0;
    int inner2=inner*inner;
    int lim=8*r;
    int lim2=lim*lim;
    for (int dy=-r-1;dy<=r+1;dy++) {
        int dy2=dy*dy;
        int span=0;
        if (inner>0 && dy2<=inner2) {
            while ((span+1)*(span+1)+dy2<=inner2) span++;
            mogo_fill(fb,(mogo_rect_t){cx-span,cy+dy,2*span+1,1},fg);
        }
        for (int side=0;side<2;side++) {
            int start=inner>0 && dy2<=inner2?span+1:(side?1:0);
            for (int ax=start;ax<=r+1;ax++) {
                int dx=side?-ax:ax;
                if (side && ax==0) continue;
                int hits=0;
                for (int sy=-3;sy<=3;sy+=2) {
                    int qy=8*dy+sy;
                    int qy2=qy*qy;
                    for (int sx=-3;sx<=3;sx+=2) {
                        int qx=8*dx+sx;
                        if (qx*qx+qy2<=lim2) hits++;
                    }
                }
                if (!hits) continue;
                int px=cx+dx, py=cy+dy;
                if (hits==16) mogo_pixel(fb,px,py,fg);
                else {
                    unsigned bg=mogo_gray(fb,px,py);
                    mogo_pixel(fb,px,py,(uint8_t)((bg*(unsigned)(16-hits)+(unsigned)fg*(unsigned)hits+8u)/16u));
                }
            }
        }
    }
}

static void blit_icon(mogo_canvas_t *fb,int cx,int cy,const unsigned char *mask,int size,uint8_t fg) {
    int ox=cx-size/2, oy=cy-size/2;
    for (int y=0;y<size;y++) {
        for (int x=0;x<size;x++) {
            int idx=y*size+x;
            unsigned a=(mask[idx/2]>>(idx&1?0:4))&15u;
            if (a==15u) continue;
            if (a==0u) mogo_pixel(fb,ox+x,oy+y,fg);
            else {
                unsigned bg=mogo_gray(fb,ox+x,oy+y);
                mogo_pixel(fb,ox+x,oy+y,(uint8_t)((bg*a+(unsigned)fg*(15u-a)+7u)/15u));
            }
        }
    }
}

static void draw_card(mogo_canvas_t *fb,mogo_rect_t r,int rad,uint8_t fill_g,uint8_t border_g,int border_px) {
    (void)border_px;
    /* Two-tone anti-aliased border matching settings_view.c panel(). */
    uint8_t mid=(uint8_t)((border_g+fill_g+1)/2);
    rounded((painter_t){.c=fb},r.x,r.y,r.w,r.h,rad,border_g);
    if (r.w>2 && r.h>2)
        rounded((painter_t){.c=fb},r.x+1,r.y+1,r.w-2,r.h-2,rad>1?rad-1:0,mid);
    if (r.w>4 && r.h>4)
        rounded((painter_t){.c=fb},r.x+2,r.y+2,r.w-4,r.h-4,rad>2?rad-2:0,fill_g);
}

static void draw_pill_btn(mogo_canvas_t *fb,mogo_rect_t r,int px,const char *label,bool strong) {
    if (strong) {
        rounded((painter_t){.c=fb},r.x,r.y,r.w,r.h,r.h/2,0);
    } else {
        draw_card(fb,r,r.h/2,15,2,2);
    }
    int max_h=r.h>28?r.h-24:r.h-10;
    if (max_h>px+6) max_h=px+6;
    ui_line_px(fb,r.x+r.w/2,r.y+r.h/2,r.w-40,max_h,ui_px(px),label,ALIGN_CENTER,
               strong?15:0,strong?0:15,UI_FIT|(strong?UI_BOLD:0));
}

static void draw_hero_emblem(mogo_canvas_t *fb,int cx,int cy,int outer_r,int inner_r,
                             epd_ota_state_t state,bool dot_badge) {
    draw_disc(fb,cx,cy,outer_r,3);
    draw_disc(fb,cx,cy,outer_r-2,15);
    draw_disc(fb,cx,cy,inner_r,14);
    const unsigned char *glyph=upgrade_icon_check_48;
    switch (state) {
        case EPD_OTA_AVAILABLE: glyph=upgrade_icon_up_48; break;
        case EPD_OTA_DOWNLOADING:
        case EPD_OTA_PAUSED: glyph=upgrade_icon_download_48; break;
        case EPD_OTA_CHECKING:
        case EPD_OTA_VERIFYING:
        case EPD_OTA_REBOOTING: glyph=upgrade_icon_sync_48; break;
        case EPD_OTA_ERROR: glyph=upgrade_icon_alert_48; break;
        default: glyph=upgrade_icon_check_48; break;
    }
    blit_icon(fb,cx,cy,glyph,48,0);
    if (dot_badge) {
        draw_disc(fb,cx+outer_r-14,cy-outer_r+14,13,15);
        draw_disc(fb,cx+outer_r-14,cy-outer_r+14,9,0);
    }
}

static void format_version_tag(char *out,size_t cap,const char *version) {
    if (!version || !*version) { out[0]=0; return; }
    if (version[0]=='v' || version[0]=='V') snprintf(out,cap,"%s",version);
    else snprintf(out,cap,"v%s",version);
}

static void format_mb(char *out,size_t cap,uint64_t bytes) {
    unsigned long mb100=(unsigned long)((bytes*100u+524288u)/1048576u);
    snprintf(out,cap,"%lu.%02lu MB",mb100/100u,mb100%100u);
}

/* ---- Incremental download progress update (matches full draw pixel-for-pixel) ---- */

bool upgrade_progress_due(unsigned before,unsigned now,uint32_t elapsed) {
    return now<before || (now>=before+5 && elapsed>=5000);
}

static void paint_progress_widgets(mogo_canvas_t *fb,unsigned pct,uint64_t downloaded,uint64_t total) {
    if (pct>100) pct=100;
    char percent[12];
    snprintf(percent,sizeof percent,"%u%%",pct);
    mogo_fill(fb,(mogo_rect_t){472,436,138,48},15);
    ui_line_px(fb,608,462,132,46,ui_px(30),percent,ALIGN_RIGHT,0,15,UI_FIT|UI_BOLD);

    const mogo_rect_t track={76,504,532,12};
    mogo_fill(fb,track,15);
    rounded((painter_t){.c=fb},track.x,track.y,track.w,track.h,6,13);
    int width=(int)(track.w*(int)pct/100);
    if (width>0) {
        if (width<12) width=12;
        if (width>track.w) width=track.w;
        rounded((painter_t){.c=fb},track.x,track.y,width,track.h,6,0);
    }

    mogo_fill(fb,(mogo_rect_t){74,536,348,48},15);
    if (total>0) {
        char dl_s[24], tot_s[24], span[64];
        format_mb(dl_s,sizeof dl_s,downloaded);
        format_mb(tot_s,sizeof tot_s,total);
        snprintf(span,sizeof span,"%s / %s",dl_s,tot_s);
        ui_line(fb,76,560,342,36,19,span,ALIGN_LEFT,5,15);
    }
}

void upgrade_progress_delta(mogo_canvas_t *fb,unsigned before,unsigned now,
                            uint64_t downloaded,uint64_t total) {
    (void)before;
    paint_progress_widgets(fb,now,downloaded,total);
}

/* ---- Recent changelog summary card ---- */

static void draw_history_card(mogo_canvas_t *fb,const epd_ota_history_t *history,
                              bool compact,bool english) {
    int sec_y=compact?654:534;
    int top=compact?678:558;
    int height=compact?222:296;
    ui_line(fb,56,sec_y,400,32,21,TR("最近一次升级记录","Latest upgrade"),ALIGN_LEFT,5,15);
    draw_card(fb,(mogo_rect_t){44,top,596,height},28,15,6,2);

    if (!history || !history->valid) {
        int mid=top+height/2;
        ui_line_px(fb,342,mid-18,520,38,ui_px(24),TR("暂无 OTA 升级记录","No OTA upgrade history"),
                   ALIGN_CENTER,3,15,UI_FIT|UI_BOLD);
        ui_line(fb,342,mid+22,520,34,19,
                TR("通过联网升级后，将自动保存最近一次更新日志","Release notes from your latest OTA update appear here"),
                ALIGN_CENTER,6,15);
        return;
    }

    int head_y=top+44;
    ui_line_px(fb,74,head_y,240,36,ui_px(24),history->version_name,ALIGN_LEFT,0,15,UI_FIT|UI_BOLD);
    if (history->date[0]) {
        int vw=ui_text_fixed_width_px(ui_px(24),history->version_name);
        if (vw>230) vw=230;
        int px=74+vw+14;
        if (px+116<474) {
            rounded((painter_t){.c=fb},px,head_y-15,116,30,15,14);
            ui_line(fb,px+58,head_y,106,24,16,history->date,ALIGN_CENTER,3,14);
        }
    }
    ui_line(fb,608,head_y,134,32,20,TR("完整日志 ›","Full notes ›"),ALIGN_RIGHT,4,15);
    mogo_fill(fb,(mogo_rect_t){74,top+72,536,2},13);

    const char *notes=history->changelog[0]?history->changelog:TR("本次更新暂无说明","No release notes");
    int body_top=top+88;
    int body_h=compact?114:152;
    ui_wrap(fb,(mogo_rect_t){74,body_top,536,body_h},21,notes,compact?3:5,ALIGN_LEFT,2);
    if (!compact) {
        ui_line(fb,74,top+height-30,536,30,18,
                TR("点击卡片查看完整更新日志","Tap card for full release notes"),ALIGN_LEFT,6,15);
    }
}

/* ---- Auto-check OTA setting card ---- */

static void draw_auto_card(mogo_canvas_t *fb,int top,bool automatic,bool english) {
    draw_card(fb,(mogo_rect_t){44,top,596,118},28,15,6,2);
    rounded((painter_t){.c=fb},72,top+32,54,54,14,13);
    blit_icon(fb,99,top+59,upgrade_icon_sync_28,28,1);
    ui_line_px(fb,146,top+44,365,36,ui_px(24),TR("自动检查 OTA 更新","Automatic updates"),
               ALIGN_LEFT,0,15,UI_FIT|UI_BOLD);
    ui_line(fb,146,top+82,365,32,19,TR("每 12 小时静默检查","Check silently every 12 hours"),
            ALIGN_LEFT,6,15);
    rounded((painter_t){.c=fb},532,top+37,80,44,22,automatic?0:9);
    if (!automatic) rounded((painter_t){.c=fb},533,top+38,78,42,21,12);
    if (!automatic) draw_disc(fb,554,top+59,18,5);
    draw_disc(fb,automatic?590:554,top+59,17,15);
}

/* ---- Mode 2: New version confirmation screen ---- */

static void draw_confirm_view(mogo_canvas_t *fb,const epd_ota_snapshot_t *s,
                              const char *version,bool english,bool share) {
    draw_hero_emblem(fb,342,236,56,44,EPD_OTA_AVAILABLE,true);
    char heading[64];
    snprintf(heading,sizeof heading,TR("发现新版本 %s","New version %s"),s->offer.version_name);
    ui_line_px(fb,342,330,600,44,ui_px(32),heading,ALIGN_CENTER,0,15,UI_FIT|UI_BOLD);

    char sub[96];
    if (s->offer.package_size>0) {
        char sz[24];
        format_mb(sz,sizeof sz,s->offer.package_size);
        snprintf(sub,sizeof sub,TR("当前版本 %s  ·  %s","Current %s  ·  %s"),version,sz);
    } else {
        snprintf(sub,sizeof sub,TR("当前版本 %s","Current %s"),version);
    }
    ui_line(fb,342,370,600,34,20,sub,ALIGN_CENTER,5,15);

    draw_card(fb,(mogo_rect_t){44,412,596,444},28,15,6,2);
    ui_line_px(fb,74,458,360,36,ui_px(24),TR("新版本更新内容","What's new"),ALIGN_LEFT,0,15,UI_FIT|UI_BOLD);
    rounded((painter_t){.c=fb},492,440,118,34,17,14);
    ui_line(fb,551,457,108,28,18,TR("官方签名","Signed"),ALIGN_CENTER,2,14);
    mogo_fill(fb,(mogo_rect_t){74,492,536,2},13);

    const char *notes=*s->offer.changelog?s->offer.changelog:TR("本次更新暂无说明","No release notes");
#ifdef X7P_PUBLIC_OTA
    ui_wrap(fb,(mogo_rect_t){74,510,536,174},22,notes,5,ALIGN_LEFT,1);
    ui_line(fb,342,722,544,36,19,TR("自动重启两次，请保持供电并插好 TF 卡","Two restarts. Keep power and TF card connected."),ALIGN_CENTER,3,15);
    rounded((painter_t){.c=fb},60,767,564,86,16,14);
    const char *label=share?TR("[x] 仅本次向官网发送升级回执","[x] Share this update with Mogo"):
                            TR("[ ] 仅本次向官网发送升级回执","[ ] Share this update with Mogo");
    ui_line(fb,342,789,548,34,21,label,ALIGN_CENTER,0,14);
    ui_line(fb,342,827,548,30,18,TR("型号、目标版本、随机任务号、线路及结果","Model, version, random task ID, route and result"),ALIGN_CENTER,3,14);
#else
    (void)share;
    ui_wrap(fb,(mogo_rect_t){74,512,536,232},22,notes,7,ALIGN_LEFT,1);

    rounded((painter_t){.c=fb},70,766,544,64,16,14);
    ui_line(fb,342,798,524,34,19,
            TR("升级将自动重启两次，请保持供电并插好 TF 卡","Two restarts required. Keep power and TF card connected."),
            ALIGN_CENTER,3,14);

#endif
    draw_pill_btn(fb,(mogo_rect_t){44,896,276,76},25,TR("稍后提醒","Later"),false);
    draw_pill_btn(fb,(mogo_rect_t){364,896,276,76},25,TR("立即更新","Update now"),true);
}

/* ---- Mode 3: Full changelog screen for last completed OTA upgrade ---- */

static void draw_history_view(mogo_canvas_t *fb,const epd_ota_history_t *history,
                              const char *version,bool english) {
    draw_card(fb,(mogo_rect_t){44,186,596,148},28,14,10,2);
    draw_disc(fb,116,260,36,3);
    draw_disc(fb,116,260,34,15);
    blit_icon(fb,116,260,upgrade_icon_up_34,34,0);

    char vtag[40];
    format_version_tag(vtag,sizeof vtag,history->version_name);
    ui_line_px(fb,172,244,300,38,ui_px(27),vtag,ALIGN_LEFT,0,14,UI_FIT|UI_BOLD);

    char meta[80];
    if (history->date[0])
        snprintf(meta,sizeof meta,TR("最近一次 OTA 升级 · %s","Latest OTA upgrade · %s"),history->date);
    else
        snprintf(meta,sizeof meta,"%s",TR("最近一次 OTA 升级","Latest OTA upgrade"));
    ui_line(fb,172,286,316,30,19,meta,ALIGN_LEFT,5,14);

    bool current_match=version && !strcmp(history->version_name,version);
    rounded((painter_t){.c=fb},500,242,112,36,18,0);
    ui_line(fb,556,260,102,24,18,current_match?TR("当前运行","Running"):TR("上次升级","Previous"),
            ALIGN_CENTER,15,0);

    ui_line(fb,56,374,560,32,21,TR("本次升级包含以下改进","Changes in this upgrade"),ALIGN_LEFT,5,15);
    draw_card(fb,(mogo_rect_t){44,396,596,476},28,15,6,2);
    const char *notes=history->changelog[0]?history->changelog:TR("本次更新暂无说明","No release notes");
    ui_wrap(fb,(mogo_rect_t){74,424,536,330},22,notes,10,ALIGN_LEFT,1);

    mogo_fill(fb,(mogo_rect_t){74,774,536,2},13);
    ui_line(fb,74,808,536,32,19,TR("固件通道：X7pro 公开测试通道","Channel: X7pro test channel"),ALIGN_LEFT,5,15);
    ui_line(fb,74,842,536,32,19,TR("签名校验：Ed25519 官方签名已通过","Signature: Ed25519 verified"),ALIGN_LEFT,5,15);

    draw_pill_btn(fb,(mogo_rect_t){192,920,300,68},24,TR("返回系统升级","Back to updates"),false);
}

/* ---- Main entry ---- */

void upgrade_draw(mogo_canvas_t *fb,const epd_ota_snapshot_t *s,
                  const epd_ota_history_t *history,const char *version,
                  const char *build_date,bool configured,bool automatic,
                  upgrade_mode_t mode,bool english) {
    if (mode==UPGRADE_VIEW_HISTORY && history && history->valid) {
        draw_history_view(fb,history,version,english);
        return;
    }
    if (upgrade_confirming(mode) &&
        (s->state==EPD_OTA_AVAILABLE || s->state==EPD_OTA_READY_TO_INSTALL || s->state==EPD_OTA_PAUSED)) {
        draw_confirm_view(fb,s,version,english,mode==UPGRADE_VIEW_SHARE);
        return;
    }

    bool downloading=s->state==EPD_OTA_DOWNLOADING;
    draw_hero_emblem(fb,342,242,58,46,s->state,
                     s->state==EPD_OTA_AVAILABLE || s->state==EPD_OTA_READY_TO_INSTALL);

    char title[72];
    if (downloading && s->offer.version_name[0])
        snprintf(title,sizeof title,TR("正在下载 %s","Downloading %s"),s->offer.version_name);
    else if (s->state==EPD_OTA_AVAILABLE && s->offer.version_name[0])
        snprintf(title,sizeof title,TR("发现新版本 %s","Update %s"),s->offer.version_name);
    else if (s->state==EPD_OTA_READY_TO_INSTALL && s->offer.version_name[0])
        snprintf(title,sizeof title,TR("已就绪 %s","Ready %s"),s->offer.version_name);
    else
        format_version_tag(title,sizeof title,version);
    ui_line_px(fb,342,340,600,46,ui_px(34),title,ALIGN_CENTER,0,15,UI_FIT|UI_BOLD);

    char sub_buf[112];
    const char *detail=NULL;
    const char *action=TR("检查系统更新","Check for updates");
    bool strong=true;

    switch (s->state) {
        case EPD_OTA_CHECKING:
            detail=TR("正在连接更新服务…","Contacting update service...");
            action=TR("正在检查…","Checking...");
            strong=false;
            break;
        case EPD_OTA_UP_TO_DATE:
            if (build_date && *build_date) {
                snprintf(sub_buf,sizeof sub_buf,TR("已是最新系统版本 · 构建 %s","Up to date · Built %s"),build_date);
                detail=sub_buf;
            } else detail=TR("已是最新系统版本","Up to date");
            break;
        case EPD_OTA_AVAILABLE:
            snprintf(sub_buf,sizeof sub_buf,TR("当前版本 %s · 可查看更新内容","Current %s · Tap to review"),version);
            detail=sub_buf;
            action=TR("查看新版本","View update");
            break;
        case EPD_OTA_DOWNLOADING:
            detail=TR("断网后将自动重连并断点续传","Auto-reconnects and resumes if disconnected");
            break;
        case EPD_OTA_PAUSED:
            detail=TR("下载已暂停，可随时继续","Download paused");
            action=TR("继续下载","Resume download");
            break;
        case EPD_OTA_VERIFYING:
            detail=TR("正在校验固件包与官方签名…","Verifying package and signature...");
            action=TR("正在校验…","Verifying...");
            strong=false;
            break;
        case EPD_OTA_READY_TO_INSTALL:
            detail=TR("签名校验通过，确认后即可安装","Signature verified, ready to install");
            action=TR("查看并安装","Review & install");
            break;
        case EPD_OTA_REBOOTING:
            detail=TR("正在进入独立升级程序…","Entering standalone updater...");
            action=TR("准备重启…","Restarting...");
            strong=false;
            break;
        case EPD_OTA_ERROR:
            if (s->error==EPD_OTA_ERR_NO_SPACE) detail=TR("TF 卡空间不足","Not enough TF card space");
            else if (s->error==EPD_OTA_ERR_NO_SDCARD) detail=TR("请检查 TF 卡是否插稳","Check the TF card");
            else if (s->error==EPD_OTA_ERR_LOW_BATTERY) detail=TR("电量不足，请连接电源后重试","Connect power and retry");
            else if (s->error==EPD_OTA_ERR_SIGNATURE || s->error==EPD_OTA_ERR_SHA256)
                detail=TR("升级包校验失败，请重试","Verification failed");
            else if (s->error==EPD_OTA_ERR_DFU_REQUEST) detail=TR("无法启动升级程序","Could not start update");
            else detail=TR("请检查 Wi-Fi 和更新服务","Check Wi-Fi and update service");
            action=TR("重新检查","Retry");
            break;
        default:
            if (build_date && *build_date) {
                snprintf(sub_buf,sizeof sub_buf,TR("X7pro 测试通道 · 构建 %s","X7pro channel · Built %s"),build_date);
                detail=sub_buf;
            } else detail=TR("检查 X7pro 测试通道更新","Check the X7pro update channel");
            break;
    }
    if (!configured) detail=TR("离线固件未配置联网更新服务","Offline firmware");
    ui_line(fb,342,380,600,34,20,detail,ALIGN_CENTER,5,15);

    if (downloading && configured) {
        draw_card(fb,(mogo_rect_t){44,420,596,194},28,15,6,2);
        ui_line_px(fb,76,462,360,36,ui_px(23),TR("下载固件包","Downloading package"),
                   ALIGN_LEFT,0,15,UI_FIT|UI_BOLD);
        paint_progress_widgets(fb,s->progress_pct,s->downloaded_bytes,s->total_bytes);
        draw_pill_btn(fb,(mogo_rect_t){444,534,164,52},21,TR("暂停下载","Pause"),false);
    } else if (configured) {
        draw_pill_btn(fb,(mogo_rect_t){162,418,360,68},24,action,strong);
    }

    draw_history_card(fb,history,downloading && configured,english);
    if (configured) draw_auto_card(fb,downloading?932:896,automatic,english);
}
