// SPDX-License-Identifier: GPL-3.0-only
// Portrait layout adapted from the E4P app_transfer screen.
#include "transfer_view.h"
#include "chart_paint.h"
#include "../../thirdparty/qrcodegen/qrcodegen.h"
#include <stdio.h>
#include <string.h>

#define TR(zh,en) (english?(en):(zh))
static const mogo_rect_t tabs[]={{36,608,296,56},{352,608,296,56}};
static const mogo_rect_t action={36,976,612,76};
static bool inside(mogo_rect_t r,int x,int y) {
    return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}
transfer_control_t transfer_hit(int x,int y,bool hotspot) {
    if (inside((mogo_rect_t){0,62,120,98},x,y)) return TRANSFER_BACK;
    if (inside(action,x,y)) return TRANSFER_ACTION;
    if (hotspot && inside(tabs[0],x,y)) return TRANSFER_JOIN;
    if (hotspot && inside(tabs[1],x,y)) return TRANSFER_WEB;
    return TRANSFER_NONE;
}
static void transfer_label(mogo_canvas_t *c,int x,int y,int px,int width,int height,const char *s) {
    ui_line(c,x,y,width,height,px,s,ALIGN_LEFT,0,15);
}
static void center(mogo_canvas_t *c,int cy,int px,int width,int height,const char *s) {
    ui_line(c,342,cy,width,height,px,s,ALIGN_CENTER,0,15);
}
static void header(mogo_canvas_t *c,const char *title) {
    ui_draw_icon(c,64,107,32,UI_ICON_CHEVRON_LEFT,0);
    center(c,107,34,468,70,title);
}
static void size_line(char *out,size_t len,uint64_t bytes,unsigned shift) {
    uint64_t tenths=(bytes*10+(1ull<<(shift-1)))>>shift;
    snprintf(out,len,"%lu.%u",(unsigned long)(tenths/10),(unsigned)(tenths%10));
}
void transfer_usb_draw(mogo_canvas_t *c,usb_card_reader_status_t u,uint64_t capacity,bool waiting,bool english) {
    header(c,TR("USB 读卡","USB reader"));
    transfer_label(c,42,181,20,590,42,TR("连接状态","Connection"));
    ui_draw_round_rect_raw(c,(mogo_rect_t){36,211,612,190},24,144);
    const char *state=u.ready?TR("电脑已连接","Computer connected"):
        u.busy?TR("正在准备 TF 卡","Preparing TF card"):
        waiting || u.enabled?TR("等待电脑连接","Waiting for computer"):
        TR("USB 读卡未开启","USB reader off");
    transfer_label(c,64,264,31,556,52,state);
    if (u.enabled && !u.error) {
        transfer_label(c,64,312,20,556,36,TR("读卡器  EPD TF Card Reader","Reader  EPD TF Card Reader"));
        char size[24],line[80];
        size_line(size,sizeof size,capacity,30);
        snprintf(line,sizeof line,TR("TF 卡容量  %s GB","TF card capacity  %s GB"),size);
        transfer_label(c,64,353,20,556,38,capacity?line:TR("TF 卡容量暂不可用","Capacity unavailable"));
    } else transfer_label(c,64,335,20,556,50,!u.supported?TR("设备不支持 USB 读卡","USB reader unavailable"):
        u.error?TR("请检查 TF 卡和 USB 连接","Check TF card and USB cable"):
        waiting?TR("请使用 USB 数据线连接电脑","Connect with a USB data cable"):
        TR("如需再次传输，请重新进入此页","Reopen this page to start again"));
    transfer_label(c,42,450,20,590,46,TR("文件存放位置","File locations"));
    transfer_label(c,64,518,27,556,52,"books");
    transfer_label(c,64,565,19,556,26,TR("EPUB、TXT 书籍","EPUB and TXT books"));
    mogo_fill(c,(mogo_rect_t){64,580,556,1},10);
    transfer_label(c,64,606,27,556,44,"fonts");
    transfer_label(c,64,654,19,556,40,TR("TTF 字体","TTF fonts"));
    transfer_label(c,42,740,20,590,46,TR("完成传输","Finish transfer"));
    transfer_label(c,64,821,21,556,46,TR("1  在电脑上等待复制完成","1  Wait for copying to finish on your computer"));
    transfer_label(c,64,874,21,556,46,TR("2  安全弹出 TF 卡，再结束读卡","2  Safely eject the TF card before stopping"));
    ui_fill_round_rect_raw(c,action,22,56);
    ui_line(c,342,1014,568,64,24,u.enabled?TR("结束 USB 读卡","Stop USB reader"):
                     TR("停止传输服务","Stop transfer"),ALIGN_CENTER,15,0);
}

// The portal generates EPD-xxxx and an eight-digit password. Neither field
// contains Wi-Fi delimiters. Only the local listener supplies the HTTP URL.
static bool draw_qr(mogo_canvas_t *c,const portal_snapshot_t *s,bool join) {
    char payload[128];
    if (join) {
        if (!s->ssid[0] || !s->password[0]) return false;
        snprintf(payload,sizeof payload,"WIFI:T:WPA;S:%s;P:%s;;",s->ssid,s->password);
    } else snprintf(payload,sizeof payload,"%s",s->url);
    uint8_t work[qrcodegen_BUFFER_LEN_FOR_VERSION(6)],qr[sizeof work];
    if (!qrcodegen_encodeText(payload,work,qr,qrcodegen_Ecc_MEDIUM,1,6,qrcodegen_Mask_AUTO,true)) return false;
    int n=qrcodegen_getSize(qr),scale=240/(n+8);
    for (int y=0;y<n;y++) for (int x=0;x<n;x++) if (qrcodegen_getModule(qr,x,y))
        mogo_fill(c,(mogo_rect_t){342-n*scale/2+x*scale,450-n*scale/2+y*scale,scale,scale},0);
    return true;
}
static void status(mogo_canvas_t *c,const transfer_view_t *v,bool ready,bool english) {
    const portal_upload_t *u=&v->upload;
    char line[128],a[24],b[24];
    ui_draw_round_rect_raw(c,(mogo_rect_t){36,676,612,270},24,0);
    transfer_label(c,64,718,26,556,42,!v->card.mounted?TR("请检查 TF 卡","Check TF card"):
        v->timed_out?(v->hotspot?TR("热点启动超时","Hotspot timed out"):TR("WiFi 连接超时","Wi-Fi timed out")):
        v->failed && !v->hotspot && !v->connected?TR("WiFi 连接失败","Wi-Fi connection failed"):
        v->failed?(v->hotspot?TR("热点传书未启动","Hotspot unavailable"):TR("WiFi 传书未启动","Wi-Fi transfer unavailable")):
        !v->hotspot && !v->connected?(v->connecting?TR("正在连接 WiFi…","Connecting to Wi-Fi..."):TR("请先连接 WiFi","Connect to Wi-Fi first")):
        !ready?TR("正在准备传书…","Preparing transfer..."):
        u->active?TR("正在接收","Receiving"):u->failed?TR("上传失败，请重试","Upload failed. Try again"):
        TR("等待上传","Waiting for upload"));
    if (v->hotspot) snprintf(line,sizeof line,TR("已连接 %u 台 · 已完成 %lu 个文件","%u connected · %lu files uploaded"),
                            v->network.clients,(unsigned long)u->completed);
    else snprintf(line,sizeof line,TR("同网浏览器上传 · 已完成 %lu 个文件","Same network · %lu files uploaded"),(unsigned long)u->completed);
    transfer_label(c,64,758,19,556,34,line);
    size_line(a,sizeof a,u->received,20);
    size_line(b,sizeof b,u->total,20);
    snprintf(line,sizeof line,"%s / %s MB",a,b);
    int w=ui_line(c,620,799,278,38,19,line,ALIGN_RIGHT,0,15);
    ui_line_px(c,64,799,540-w,38,ui_px(19),*u->name?u->name:TR("尚无正在传输的文件","No file in progress"),
               ALIGN_LEFT,0,15,UI_VALUE);
    mogo_rect_t track={64,826,556,10};
    ui_fill_round_rect_raw(c,track,5,200);
    if (u->total) {
        track.w=(int)((uint64_t)u->received*556/u->total);
        ui_fill_round_rect_raw(c,track,5,0);
    }
    if (v->card.mounted && v->card.total>=v->card.used) {
        size_line(a,sizeof a,v->card.total-v->card.used,20);
        snprintf(line,sizeof line,TR("TF 卡 · 剩余 %s MB","TF card · %s MB free"),a);
        transfer_label(c,64,879,18,556,36,line);
    }
    transfer_label(c,64,918,18,556,36,TR("此页打开时，同网设备可读写文件","Devices on this network can edit files while open"));
}
void transfer_network_draw(mogo_canvas_t *c,const transfer_view_t *v,bool english) {
    const portal_snapshot_t *s=&v->network;
    bool ap=v->hotspot,ready=transfer_ready(v);
    header(c,ap?TR("热点传书","Hotspot transfer"):TR("WiFi 传书","Wi-Fi transfer"));
    ui_draw_round_rect_raw(c,(mogo_rect_t){36,168,612,132},24,0);
    const char *name=ap?s->ssid:v->station;
    transfer_label(c,66,203,26,374,48,*name?name:ap?TR("设备热点","Device hotspot"):"Wi-Fi");
    ui_line(c,614,203,158,48,20,ready?TR("服务已开启","Active"):v->failed?TR("未启动","Failed"):
                     TR("准备中","Preparing"),ALIGN_RIGHT,0,15);
    char hint[80];
    snprintf(hint,sizeof hint,TR("口令：%s","Password  %s"),s->password);
    transfer_label(c,66,259,19,548,48,ap?(
        v->failed && s->failure==PORTAL_FAIL_RADIO?TR("无线模块未就绪，请重试","Radio not ready. Try again"):
        v->failed && s->failure==PORTAL_FAIL_ADDRESS?TR("热点未获取到地址，请重试","No hotspot address. Try again"):
        v->failed && s->failure==PORTAL_FAIL_HTTP?TR("传书网页启动失败，请重试","Web service failed. Try again"):
        v->failed?TR("请重试或检查无线网络","Retry or check wireless settings"):
        s->phase==PORTAL_STARTING && s->error?TR("正在重试启动热点","Retrying hotspot"):
        *s->password?hint:TR("等待热点启动","Waiting for hotspot")):
        ready?TR("设备已连接，手机需同网","Connect your phone to the same Wi-Fi"):
        s->hotspot_requested?TR("请先关闭传书热点","Stop the hotspot first"):
        v->failed && !v->connected?TR("点下方“连接 WiFi”重新连接","Tap Connect Wi-Fi to reconnect"):
        v->failed?TR("传书网页启动失败，正在重试","Web service failed. Retrying"):
        v->connected?TR("正在等待网络地址","Waiting for network address"):
        v->connecting?TR("正在自动连接已保存的 WiFi","Connecting to saved Wi-Fi"):TR("尚未连接 WiFi","Wi-Fi disconnected"));
    if (!ready || !draw_qr(c,s,ap && !v->show_url)) {
        ui_draw_round_rect_raw(c,(mogo_rect_t){222,330,240,240},8,160);
        center(c,450,19,218,50,ready?TR("请手动连接","Connect manually"):v->timed_out?TR("请重试","Try again"):
               v->failed && !ap && !v->connected?TR("请重新连接","Reconnect"):v->failed?TR("服务启动失败","Service failed"):
               TR("等待网络地址…","Waiting for address"));
    }
    if (ap) {
        /* Keep the full QR quiet zone clear through y=569. */
        center(c,589,20,598,34,ready?s->url:TR("热点就绪后显示访问地址","Address shown when hotspot is ready"));
        for (int i=0;i<2;i++) {
            bool selected=i==v->show_url;
            if (selected) ui_fill_round_rect_raw(c,tabs[i],18,66);
            ui_draw_round_rect_raw(c,tabs[i],18,146);
            ui_line(c,tabs[i].x+148,636,274,46,21,i?TR("打开传书网页","Open web page"):
                             TR("连接设备热点","Join hotspot"),ALIGN_CENTER,selected?15:0,selected?4:15);
        }
    } else {
        center(c,602,22,612,40,ready?s->url:TR("服务启动后显示访问地址","Address shown when service is ready"));
        center(c,642,18,612,34,TR("手机或电脑扫码后，即可在浏览器上传内容","Scan to upload from your phone or computer"));
    }
    status(c,v,ready,english);
    ui_draw_round_rect_raw(c,action,22,0);
    center(c,1014,24,568,64,ap?(v->failed?TR("重试热点传书","Retry hotspot"):TR("停止传输服务","Stop transfer")):
        s->hotspot_requested?TR("管理传书热点","Manage hotspot"):
        !v->connected?TR("连接 WiFi","Connect Wi-Fi"):TR("停止传输服务","Stop transfer"));
}
