// SPDX-License-Identifier: GPL-3.0-only
#include "log_view.h"
#include "chart_paint.h"
#include <stdio.h>
#if __has_include("x7p_lab_config.h")
#include "x7p_lab_config.h"
#endif


log_action_t log_view_hit(int x,int y) {
    if (x<36 || x>=648) return LOG_NONE;
    if (y>=244 && y<358) return LOG_TOGGLE;
    if (y>=452 && y<530) return LOG_SEND;
    if (y>=530 && y<608) return LOG_CLEAR;
    return LOG_NONE;
}

static void log_label(mogo_canvas_t *fb,int x,int y,int size,const char *value) {
    ui_line(fb,x,y,560,x==342?62:36,size,value,x==342?ALIGN_CENTER:ALIGN_LEFT,0,15);
}

bool log_confirm_current(log_send_view_t *view,const device_log_status_t *current) {
    if (view->phase!=SEND_CONFIRM) return false;
    if (!current->ready || current->session!=view->session) view->phase=SEND_CARD;
    else if (!current->bytes) {
        view->size=0;
        view->phase=current->enabled && current->errors?SEND_WRITE_ERROR:SEND_EMPTY;
    } else if (current->bytes!=view->size) {
        view->size=current->bytes;
        view->size_updated=true;
    } else return true;
    return false;
}

log_action_t log_send_hit(log_send_phase_t phase,int x,int y) {
    if (x<36 || x>=648) return LOG_NONE;
    if (phase==SEND_CONFIRM && y>=822 && y<900) return LOG_ACCEPT;
    if (y>=938 && y<1016) return LOG_CLOSE;
    return LOG_NONE;
}
#define TR(zh,en) (english?(en):(zh))
static void upload_draw(mogo_canvas_t *fb,const log_send_view_t *u,bool english) {
#ifdef X7P_PUBLIC_OTA
    const char *title=TR("上传至 Mogo 官网","Send to Mogo");
#else
    const char *title=TR("上传至 X7P 测试服务","Send to X7P lab");
#endif
    const char *detail=TR("仅上传系统日志，本地文件保留","Only diagnostic logs. Files stay on this card.");
    char text[80];
    snprintf(text,sizeof text,"%lu KB",(unsigned long)((u->size+1023u)/1024u));
    switch (u->phase) {
        case SEND_CONFIRM:
#ifdef X7P_PUBLIC_OTA
            log_label(fb,342,664,20,TR("含型号、版本、时间、页面编号和系统状态","Model, firmware, time, screen IDs and system state"));
            log_label(fb,342,712,20,TR("仅供故障排查，官网保留 30 天","Troubleshooting only. Kept for 30 days."));
            log_label(fb,342,760,20,TR("请使用 Wi-Fi，手机热点可能产生流量费","Wi-Fi only. Hotspot data charges may apply."));
#endif
            if (u->size_updated) detail=TR("日志大小已变化，请重新确认","Log size changed. Please confirm again.");
            snprintf(text,sizeof text,TR("%lu 字节","%lu bytes"),(unsigned long)u->size);
            ui_fill_round_rect_raw(fb,(mogo_rect_t){36,822,612,78},39,0);
#ifdef X7P_PUBLIC_OTA
            ui_line(fb,342,861,560,64,24,TR("同意通过 Wi-Fi 上传本次日志","Send these logs over Wi-Fi"),ALIGN_CENTER,15,0);
#else
            ui_line(fb,342,861,560,64,24,TR("确认上传","Confirm upload"),ALIGN_CENTER,15,0);
#endif
            break;
        case SEND_ACTIVE:
            title=TR("正在上传","Uploading");
            detail=TR("请保持网络连接","Keep Wi-Fi connected");
            snprintf(text,sizeof text,"%lu / %lu KB",(unsigned long)(u->sent/1024),(unsigned long)((u->size+1023u)/1024u));
            if (u->size) {
                mogo_fill(fb,(mogo_rect_t){62,642,560,8},10);
                mogo_fill(fb,(mogo_rect_t){62,642,(int)((uint64_t)560*u->sent/u->size),8},0);
            }
            break;
        case SEND_DONE:
            title=TR("上传成功","Uploaded");
#ifdef X7P_PUBLIC_OTA
            detail=TR("反馈时请提供此编号，30 天内有效","Include this code in feedback within 30 days.");
#else
            detail=TR("接收编号，日志保存在测试电脑","Receipt for the local test computer");
#endif
            snprintf(text,sizeof text,"%s",u->code);
            break;
        default:
            title=TR("上传未完成","Upload incomplete");
            detail=u->phase==SEND_CANCELLED?TR("已取消上传","Cancelled"):
                u->phase==SEND_EMPTY?TR("暂无日志，请开启记录后再试","No logs yet. Enable logging and retry"):
                u->phase==SEND_WRITE_ERROR?TR("日志写入失败，请检查卡空间和写保护","Log write failed. Check space and write access"):
                u->phase==SEND_CARD?TR("请检查 TF 卡和日志文件","Check TF card and logs"):
                u->phase==SEND_OFFLINE?TR("请先连接 Wi-Fi","Connect Wi-Fi first"):
                u->phase==SEND_BUSY?TR("设备正忙，请稍后重试","Busy, try again later"):
                u->phase==SEND_FULL?TR("上传受限，请稍后重试","Upload limit reached. Try later."):
                u->phase==SEND_INVALID?TR("日志或回执校验失败","Invalid log or receipt"):
                TR("上传服务暂不可用","Upload service unavailable");
    }
    log_label(fb,342,302,32,title);
    log_label(fb,342,392,22,detail);
    ui_draw_round_rect_raw(fb,(mogo_rect_t){36,460,612,150},26,0);
    log_label(fb,342,535,36,text);
    ui_draw_round_rect_raw(fb,(mogo_rect_t){36,938,612,78},39,0);
    log_label(fb,342,977,24,u->phase==SEND_ACTIVE || u->phase==SEND_CONFIRM?TR("取消","Cancel"):TR("完成","Done"));
}
void log_view_draw(mogo_canvas_t *fb,const device_log_status_t *s,bool confirm,bool english,
                   bool available,const log_send_view_t *upload) {
    if (available && upload && upload->phase!=SEND_IDLE) { upload_draw(fb,upload,english); return; }
    log_label(fb,50,222,22,english?"System log":"系统日志");
    ui_draw_round_rect_raw(fb,(mogo_rect_t){36,244,612,364},26,0);
    ui_line(fb,62,279,340,40,26,english?"Write system log":"写入系统日志",ALIGN_LEFT,0,15);
    ui_line(fb,62,324,340,36,19,english?"Record restarts and refresh errors":"记录重启、刷新与字体异常",ALIGN_LEFT,0,15);
    ui_line(fb,524,301,114,48,22,s->enabled?TR("已开启","On"):TR("已关闭","Off"),ALIGN_RIGHT,0,15);
    ui_fill_round_rect_raw(fb,(mogo_rect_t){546,279,76,44},22,0);
    if (!s->enabled) ui_fill_round_rect_raw(fb,(mogo_rect_t){549,282,70,38},19,255);
    ui_fill_round_rect_raw(fb,(mogo_rect_t){s->enabled?582:552,285,32,32},16,s->enabled?255:0);
    ui_fill_rect_fast((mogo_rect_t){62,358,560,1},153,fb);
    char text[120];
    if (!s->ready) log_label(fb,62,387,22,english?"TF card unavailable":"TF 卡不可用");
    else {
        snprintf(text,sizeof text,english?"Log %lu KB · %lu lines":"日志占用 %lu KB · 已写 %lu 行",
                 (unsigned long)((s->bytes+1023u)/1024u),(unsigned long)s->lines);
        log_label(fb,62,387,22,text);
    }
    if (s->dropped || s->errors)
        snprintf(text,sizeof text,english?"Skipped %lu · Errors %lu":"跳过 %lu 行 · 写入失败 %lu 次",
                 (unsigned long)s->dropped,(unsigned long)s->errors);
    else snprintf(text,sizeof text,"/.mogo-x7p/logs/sys.log · 8 MB");
    log_label(fb,62,424,20,text);
    ui_fill_rect_fast((mogo_rect_t){62,452,560,1},153,fb);
#ifdef X7P_PUBLIC_OTA
    log_label(fb,342,491,22,TR("上传系统日志至 Mogo 官网","Send system logs to Mogo"));
#else
    log_label(fb,342,491,22,available?TR("上传至 X7P 测试服务","Send to X7P lab"):TR("离线版不支持上传","Upload unavailable offline"));
#endif
    if (available && upload && upload->code[0]) {
        snprintf(text,sizeof text,TR("上次上传编号 %s","Last receipt %s"),upload->code);
        log_label(fb,342,662,22,text);
    }
    ui_fill_rect_fast((mogo_rect_t){62,530,560,1},153,fb);
    log_label(fb,342,569,24,confirm?(english?"Tap again to confirm":"再次点击确认清空"):
                              (english?"Clear system log":"清空系统日志"));
}
