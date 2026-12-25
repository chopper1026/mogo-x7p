// SPDX-License-Identifier: GPL-3.0-only
#include "bluetooth_screen.h"
#include "app/settings_view.h"
#include "app/chart_paint.h"
#include "net/turner.h"
#include "storage_file.h"
#include "ui_settings_internal.h"
#include <stdio.h>

#define T(zh,en) (english?(en):(zh))
#define TURNER_FILE STORAGE_FLASH_ROOT "/mogo/turners.bin"
#define TURNER_MAGIC 0x31525450u
typedef struct {
    turner_peer_t peer;
    uint8_t action[TURNER_KEYS];
    uint32_t key[TURNER_KEYS];
} binding_t;
typedef struct { unsigned count; binding_t entries[TURNER_PAIRED]; } bindings_t;
static bindings_t saved;
static turner_state_t radio;
static turner_peer_t selected;
static bool english,open_screen,enabled,scan_after_drop;
static enum { MAIN, SCAN, DETAIL, FORGET, DROP, KEYS, ACTIONS } view;
static int learn=-1,slot;
static unsigned page;
static uint32_t shown_revision;
static const char *notice;

static int index_of(const turner_peer_t *peer) {
    for (unsigned i=0;i<saved.count;i++) if (turner_same(peer,&saved.entries[i].peer)) return i;
    return -1;
}
static bool commit(const bindings_t *next) {
    if (!storage_record_save(TURNER_FILE,TURNER_MAGIC,1,next,sizeof *next)) {
        notice=T("保存失败，请重试","Could not save. Try again.");
        return false;
    }
    saved=*next;
    return true;
}
static const char *action_name(int i) {
    const char *names[]={T("上一页","Previous page"),T("下一页","Next page"),T("返回","Back"),T("前光开关","Frontlight"),
        T("锁屏","Lock"),T("手动全刷","Full refresh"),T("截屏","Screenshot"),T("无操作","None")};
    return names[i<=BT_NONE?i:BT_NONE];
}
static bool live(void) { return radio.connected && turner_same(&selected,&radio.current); }
static void remember(void);
static void capture(void) {
    turner_snapshot(&radio);
    enabled=native_bluetooth_enabled();
    if (open_screen && radio.connected && view!=FORGET) remember();
    if (!radio.connected) {
        learn=-1;
        if (view==KEYS || view==ACTIONS) view=MAIN;
    }
    if (page*6>=radio.count) page=0;
}
void bluetooth_open(void) {
    open_screen=true;
    view=MAIN;
    notice=NULL;
    learn=-1;
    page=0;
    if (!storage_record_load(TURNER_FILE,TURNER_MAGIC,1,&saved,sizeof saved) || saved.count>TURNER_PAIRED)
        saved=(bindings_t){0};
    for (unsigned i=0;i<saved.count;i++) {
        saved.entries[i].peer.name[32]=0;
        for (int j=0;j<TURNER_KEYS;j++)
            if (saved.entries[i].action[j]>BT_NONE) saved.entries[i].action[j]=BT_NONE;
    }
    capture();
}
void bluetooth_close(void) {
    capture();
    if (view==SCAN || radio.connecting) turner_stop();
    open_screen=scan_after_drop=false;
    learn=-1;
    view=MAIN;
}
bool bluetooth_back(void) {
    if (view==MAIN) return false;
    if (view==SCAN) turner_stop();
    scan_after_drop=false;
    learn=-1;
    notice=NULL;
    view=view==FORGET?DETAIL:view==ACTIONS?KEYS:MAIN;
    return true;
}
unsigned bluetooth_layout(void) { return (view*8+page)*4+learn+1; }
bool bluetooth_changed(void) {
    bool ready=radio.ready,on=enabled;
    capture();
    if (scan_after_drop && !radio.connected && !radio.connecting) {
        scan_after_drop=false;
        if (!turner_scan()) notice=T("搜索失败，请重试","Scan failed. Retry.");
        return true;
    }
    return radio.revision!=shown_revision || on!=enabled || ready!=radio.ready;
}
static void remember(void) {
    if (index_of(&radio.current)>=0) return;
    bindings_t next=saved;
    if (next.count==TURNER_PAIRED) {
        notice=T("请先遗忘一台设备","Forget a device first");
        return;
    }
    next.entries[next.count++]=(binding_t){.peer=radio.current,.action={BT_PREVIOUS,BT_NEXT,BT_NONE}};
    commit(&next);
}
static int builtin(uint32_t code) {
    if (code==0x4b || code==0x50 || code==0x52) return 0;
    if (code==0x4e || code==0x4f || code==0x51) return 1;
    return -1;
}
bt_action_t bluetooth_poll(void) {
    uint32_t code=turner_poll();
    if (!code) return BT_NONE;
    capture();
    if (!radio.connected) return BT_NONE;
    int n=index_of(&radio.current);
    if (n<0) return BT_NONE;
    binding_t *b=saved.entries+n;
    if (open_screen && view==KEYS && learn>=0) {
        bindings_t next=saved;
        for (int i=0;i<TURNER_KEYS;i++) if (b->key[i]==code) next.entries[n].key[i]=0;
        next.entries[n].key[learn]=code;
        if (commit(&next)) notice=T("识别成功 · 已绑定按键","Button learned");
        learn=-1;
        native_redraw();
        return BT_NONE;
    }
    int key=builtin(code);
    for (int i=0;i<TURNER_KEYS;i++) if (code==b->key[i]) key=i;
    if (open_screen) {
        notice=key<0?T("已收到翻页器按键","Button received"):action_name(b->action[key]);
        native_redraw();
        return BT_NONE;
    }
    return key<0?BT_NONE:b->action[key];
}
static void text(mogo_canvas_t *c,int x,int y,int w,int px,const char *s) {
    ui_line(c,x,y,w,40,px,s,ALIGN_LEFT,0,15);
}
static int keys_top(void) { return 448+88*(saved.count?saved.count:2)+78; }
static void draw_main(mogo_canvas_t *c) {
    pref_connection_header(c,T("蓝牙翻页器","Bluetooth page turner"));
    text(c,42,179,440,24,T("启用蓝牙","Enable Bluetooth"));
    pref_toggle(c,570,182,enabled);
    pref_connection_card(c,222,142);
    status_radio_icon(c,75,260,true);
    const char *title=!enabled?T("蓝牙已关闭","Bluetooth off"):!radio.ready?T("蓝牙启动中…","Starting Bluetooth…"):
        radio.connected?radio.current.name:radio.connecting?T("正在连接翻页器…","Connecting…"):T("尚未连接翻页器","No page turner connected");
    ui_line_px(c,104,258,radio.connected?380:512,44,ui_px(27),title,ALIGN_LEFT,0,15,UI_VALUE);
    if (radio.connected) pref_button(c,501,237,123,56,T("断开","Disconnect"),false);
    text(c,64,300,534,21,!enabled?T("已配对的设备会保留","Paired devices are retained"):radio.connected?T("已连接 · 可以翻页","Connected · Ready"):
        radio.connecting?T("请保持设备靠近墨水屏","Keep the device nearby"):T("添加设备，开始遥控翻页","Add a remote to turn pages"));
    text(c,64,338,556,19,notice?notice:!enabled?T("打开上方开关即可使用","Turn on Bluetooth above"):
        radio.error?T("连接或搜索失败，请重试","Connection or scan failed. Retry."):radio.connected?
        T("支持翻页、返回、前光、锁屏、全刷、截屏","Pages, back, light, lock, refresh and capture"):
        T("请让翻页器进入配对模式","Put the remote in pairing mode"));
    char value[80];
    snprintf(value,sizeof value,T("已配对 %u","Paired %u"),saved.count);
    text(c,42,405,300,24,value);
    pref_button(c,482,380,166,52,T("添加设备","Add device"),enabled && radio.ready && !radio.connecting);
    pref_connection_card(c,448,88*(saved.count?saved.count:2));
    if (!saved.count) {
        status_radio_icon(c,342,491,true);
        ui_line(c,342,542,556,40,26,T("还没有配对的设备","No paired devices"),ALIGN_CENTER,0,15);
        ui_line(c,342,585,556,34,21,T("轻点「添加设备」搜索翻页器","Tap Add device to search"),ALIGN_CENTER,0,15);
    }
    for (unsigned i=0;i<saved.count;i++) {
        turner_peer_t *peer=&saved.entries[i].peer;
        pref_connection_row(c,448,i,peer->name,!enabled?T("已配对 · 蓝牙已关闭","Paired · Bluetooth off"):
            radio.connected && turner_same(&radio.current,peer)?T("已连接","Connected"):T("已配对 · 未连接","Paired · Disconnected"));
    }
    int y=keys_top();
    text(c,42,y-37,260,24,T("按键设置","Buttons"));
    if (!radio.connected) ui_line(c,642,y-37,310,36,20,T("连接后可设置","Connect to configure"),ALIGN_RIGHT,0,15);
    pref_connection_card(c,y,96);
    text(c,64,y+32,476,26,T("自定义按键","Customize buttons"));
    int n=index_of(&radio.current);
    unsigned learned=0;
    if (n>=0) for (unsigned j=0;j<TURNER_KEYS;j++) learned+=saved.entries[n].key[j]!=0;
    snprintf(value,sizeof value,T("已学习 %u/3 · 轻点设置","Learned %u/3 · Tap to edit"),learned);
    text(c,64,y+70,482,20,radio.connected?value:T("支持 3 个自定义按键","Three customizable buttons"));
    ui_draw_icon(c,608,y+48,26,UI_ICON_CHEVRON_RIGHT,0);
    text(c,42,y+132,600,20,T("上下、左右及 PageUp / PageDown 均可翻页","Use arrows or Page Up / Page Down to turn pages"));
}
static void draw_scan(mogo_canvas_t *c) {
    pref_connection_header(c,T("添加翻页器","Add page turner"));
    pref_connection_card(c,174,172);
    status_radio_icon(c,76,216,true);
    text(c,108,215,512,27,T("让翻页器进入配对模式","Enable pairing mode"));
    text(c,64,267,556,21,T("保持设备靠近墨水屏","Keep the remote nearby"));
    text(c,64,310,556,20,notice?notice:T("搜索期间，当前翻页器会断开","Your current remote will disconnect"));
    text(c,42,393,300,24,T("附近设备","Nearby devices"));
    ui_line(c,648,393,234,38,21,radio.scanning?T("正在搜索…","Scanning…"):T("搜索结束","Scan complete"),ALIGN_RIGHT,0,15);
    pref_connection_card(c,430,528);
    if (!radio.count) {
        ui_line(c,342,683,556,44,27,T("暂未发现设备","No devices found"),ALIGN_CENTER,0,15);
        ui_line(c,342,737,556,38,22,T("确认翻页器已进入配对模式","Check pairing mode"),ALIGN_CENTER,0,15);
    }
    char info[84];
    for (unsigned i=0;i<6 && page*6+i<radio.count;i++) {
        const turner_peer_t *p=radio.peers+page*6+i;
        snprintf(info,sizeof info,"%s · %s",pref_signal(english,p->rssi),index_of(p)<0?T("未配对","Not paired"):T("已配对","Paired"));
        pref_connection_row(c,430,i,p->name,info);
    }
    snprintf(info,sizeof info,T("已发现 %u 台 · %u/%u","Found %u · %u/%u"),radio.count,page+1,radio.count?(radio.count+5)/6:1);
    pref_pager(c,radio.scanning?info:T("重新搜索","Rescan"),!radio.scanning);
    ui_line(c,342,1077,600,32,20,T("仅支持 BLE 设备，轻点名称连接","BLE only. Tap a name to connect."),ALIGN_CENTER,0,15);
}
static void draw_detail(mogo_canvas_t *c) {
    bool connected=live();
    pref_connection_header(c,T("设备详情","Device details"));
    pref_connection_card(c,196,170);
    status_radio_icon(c,76,243,true);
    ui_line_px(c,110,244,510,48,ui_px(29),selected.name,ALIGN_LEFT,0,15,UI_VALUE);
    text(c,64,300,556,22,connected?T("已连接 · 可以翻页","Connected · Ready"):radio.connecting?T("正在连接…","Connecting…"):T("已配对 · 未连接","Paired · Disconnected"));
    char addr[64];
    const uint8_t *a=selected.addr;
    snprintf(addr,sizeof addr,"%s  %02X:%02X:%02X:%02X:%02X:%02X",T("地址","Address"),a[5],a[4],a[3],a[2],a[1],a[0]);
    text(c,64,340,556,19,addr);
    pref_button(c,36,410,612,76,connected?T("断开连接","Disconnect"):T("连接","Connect"),!connected);
    pref_button(c,36,510,612,76,T("遗忘设备","Forget device"),false);
    text(c,42,639,600,21,notice?notice:radio.error?T("连接失败，请重试","Could not connect. Retry."):
        T("遗忘会清除配对与自定义按键","Forgetting removes pairing and custom buttons"));
}
static void draw_confirm(mogo_canvas_t *c) {
    bool forget=view==FORGET;
    pref_connection_header(c,forget?T("遗忘设备","Forget device"):T("添加翻页器","Add page turner"));
    pref_connection_card(c,222,260);
    ui_line(c,342,277,556,56,29,forget?T("遗忘这台翻页器？","Forget this remote?"):T("断开当前翻页器？","Disconnect current remote?"),ALIGN_CENTER,0,15);
    ui_line_px(c,342,347,556,48,ui_px(27),forget?selected.name:radio.current.name,ALIGN_CENTER,0,15,UI_VALUE);
    ui_line(c,342,410,556,38,21,forget?T("配对与自定义按键将被清除","Pairing and custom buttons will be removed"):
        T("添加设备需要先断开当前连接","Disconnect before searching"),ALIGN_CENTER,0,15);
    ui_line(c,342,450,556,30,20,forget?T("下次使用时需要重新配对","Pair again before next use"):
        T("已配对的设备和按键设置会保留","Pairing and buttons will be retained"),ALIGN_CENTER,0,15);
    pref_button(c,36,540,294,76,forget?T("确认遗忘","Forget"):T("继续搜索","Continue"),true);
    pref_button(c,354,540,294,76,T("取消","Cancel"),false);
}
static int key_y(int i) { return 274+i*150+(learn>=0 && learn<i?46:0); }
static void draw_keys(mogo_canvas_t *c,const binding_t *b) {
    char title[48];
    if (view==ACTIONS) {
        snprintf(title,sizeof title,T("按键 %d 功能","Button %d action"),slot+1);
        pref_connection_header(c,title);
        text(c,42,178,600,21,T("选择按下此键时执行的功能","Choose an action for this button"));
        pref_connection_card(c,212,8*96);
        for (int i=0;i<=BT_NONE;i++) {
            int y=212+i*96;
            if (i) mogo_fill(c,(mogo_rect_t){64,y,556,1},9);
            text(c,64,y+48,510,26,action_name(i));
            if (b->action[slot]==i) pref_check(c,606,y+48);
        }
        text(c,42,1022,600,20,notice?notice:T("更改后会立即保存到当前翻页器","Changes are saved for this remote"));
        return;
    }
    pref_connection_header(c,T("按键设置","Buttons"));
    text(c,64,190,556,26,b->peer.name);
    text(c,64,229,556,19,T("轻点左侧改功能，右侧学习按键","Choose an action below or tap Learn"));
    pref_connection_card(c,274,key_y(3)-274);
    for (int i=0;i<3;i++) {
        int y=key_y(i);
        if (i) mogo_fill(c,(mogo_rect_t){64,y,556,2},0);
        snprintf(title,sizeof title,T("按键 %d","Button %d"),i+1);
        text(c,64,y+31,400,26,title);
        text(c,64,y+66,410,20,learn==i?T("请按翻页器上要用的键","Press the remote button"):b->key[i]?
             T("已学习 · 自定义按键","Learned"):i<2?T("未学习 · 内置按键","Built-in button"):T("未学习","Not learned"));
        pref_button(c,501,y+18,123,56,learn==i?T("取消","Cancel"):b->key[i]?T("重学","Relearn"):T("学习","Learn"),learn!=i);
        text(c,64,y+118,160,22,T("功能","Action"));
        ui_line(c,584,y+118,340,40,24,action_name(b->action[i]),ALIGN_RIGHT,0,15);
        ui_draw_icon(c,609,y+118,24,UI_ICON_CHEVRON_RIGHT,0);
        if (learn==i) text(c,108,y+168,490,21,T("正在等待按键…","Waiting for a button…"));
    }
    text(c,42,key_y(3)+42,600,20,notice?notice:T("修改功能立即生效，已学按键无需重学","Actions apply immediately without relearning"));
}
void bluetooth_draw(mogo_canvas_t *c,bool en) {
    english=en;
    capture();
    shown_revision=radio.revision;
    int n=index_of(&radio.current);
    if (view==SCAN) draw_scan(c);
    else if (view==DETAIL) draw_detail(c);
    else if (view==FORGET || view==DROP) draw_confirm(c);
    else if ((view==KEYS || view==ACTIONS) && n>=0) draw_keys(c,&saved.entries[n]);
    else draw_main(c);
}
static int hit(point_t p) {
    int x=p.x,y=p.y;
    if (x<36 || x>=648) return -1;
    switch (view) {
    case MAIN:
        if (y>=150 && y<210) return 0;
        if (y>=237 && y<293 && x>=501 && x<624 && radio.connected) return 1;
        if (x>=482 && y>=380 && y<432) return 2;
        if (y>=keys_top() && y<keys_top()+96) return 3;
        if (y>=448 && y<448+(int)saved.count*88) return 4+(y-448)/88;
        break;
    case SCAN:
        if (y>=430 && y<958) return (y-430)/88;
        if (y>=990 && y<1056) return x<100?6:x>=584?7:x>=112 && x<572?8:-1;
        break;
    case DETAIL:
        if (y>=410 && y<486) return 0;
        if (y>=510 && y<586) return 1;
        break;
    case DROP: case FORGET:
        if (y>=540 && y<616) return x<330?0:x>=354?1:-1;
        break;
    case KEYS:
        for (int i=0;i<3;i++) {
            int dy=y-key_y(i);
            if (x>=501 && x<624 && dy>=18 && dy<74) return i;
            if (dy>=88 && dy<150) return i+3;
        }
        break;
    case ACTIONS:
        if (y>=212 && y<980) return (y-212)/96;
        break;
    }
    return -1;
}
static void start_scan(void) {
    if (turner_scan()) { view=SCAN; page=0; }
    else notice=T("搜索失败，请重试","Could not scan. Retry.");
}
void bluetooth_tap(point_t first,point_t last) {
    int i=hit(last);
    if (i<0 || i!=hit(first)) return;
    notice=NULL;
    int n=index_of(&radio.current);
    switch (view) {
    case MAIN:
        if (!i) {
            if (!ui_settings_cycle(UI_SETTING_BLUETOOTH)) notice=T("无法切换蓝牙","Cannot toggle Bluetooth");
        } else if (i==1) turner_stop();
        else if (i==2 && enabled && radio.ready && !radio.connecting) {
            if (radio.connected) view=DROP;
            else start_scan();
        } else if (i==3 && radio.connected && n>=0) view=KEYS;
        else if (i>=4) { selected=saved.entries[i-4].peer; view=DETAIL; }
        break;
    case SCAN:
        if (i==6 && page) page--;
        else if (i==7 && page*6+6<radio.count) page++;
        else if (i==8 && !radio.scanning) start_scan();
        else if (i<6 && page*6+i<radio.count) {
            turner_peer_t *peer=&radio.peers[page*6+i];
            if (index_of(peer)<0 && saved.count==TURNER_PAIRED) notice=T("请先遗忘一台设备","Forget a device first");
            else if (turner_connect(peer)) view=MAIN;
            else notice=T("连接失败，请重试","Could not connect. Retry.");
        }
        break;
    case DETAIL:
        if (radio.connecting) return;
        if (i==1) view=FORGET;
        else if (live()) turner_stop();
        else if (!turner_connect(&selected)) notice=T("请开启蓝牙并断开其他翻页器","Enable Bluetooth and disconnect other remotes");
        break;
    case DROP:
        if (i) { bluetooth_back(); break; }
        turner_stop();
        scan_after_drop=true;
        view=SCAN;
        page=0;
        break;
    case FORGET: {
        if (i) { bluetooth_back(); break; }
        int pos=index_of(&selected);
        if (pos<0) break;
        if (live()) turner_stop();
        if (!turner_forget(&selected)) { view=DETAIL; notice=T("遗忘失败，请重试","Could not forget device"); break; }
        bindings_t next=saved;
        next.count--;
        memmove(next.entries+pos,next.entries+pos+1,(next.count-pos)*sizeof(binding_t));
        next.entries[next.count]=(binding_t){0};
        view=commit(&next)?MAIN:DETAIL;
        break;
    }
    case KEYS:
        if (i<3) learn=learn==i?-1:i;
        else { slot=i-3; learn=-1; view=ACTIONS; }
        break;
    case ACTIONS:
        if (n>=0 && radio.connected) {
            bindings_t next=saved;
            next.entries[n].action[slot]=i;
            if (commit(&next)) view=KEYS;
        }
        break;
    }
}
