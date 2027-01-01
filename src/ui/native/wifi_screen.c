// SPDX-License-Identifier: GPL-3.0-only
#include "wifi_screen.h"
#include "app/ui_keyboard.h"
#include "net/wlan_service.h"
#include "ui_settings_internal.h"
#include "lock_view.h"
#include "services/device_log.h"

#define T(zh,en) (english?(en):(zh))
static enum { WIFI_LIST_VIEW, WIFI_DETAIL, WIFI_CONFIRM } view,previous;
static unsigned start,count;
static bool saved,more,valid,enabled,scanning,linked,reveal;
static uint32_t revision;
static int logged_op,logged_error;
static wlan_network_t rows[PREF_WIFI_ROWS],target,current;
static char password[WLAN_SERVICE_PASSWORD_BYTES+1];
static ui_text_edit_t edit;

void wifi_screen_scope(touch_scope_t *s) {
    s->detail=start*8+saved*4+view;
    s->layout=revision;
}
void wifi_screen_open(void) {
    logged_op=-1;
    view=WIFI_LIST_VIEW;
    saved=valid=false;
    start=count=0;
    wlan_snapshot_t net={0};
    if (wlan_service_snapshot(&net)==RT_EOK) {
        bool scan=net.enabled && !net.busy && !net.scanning && !net.hotspot.active;
        wlan_service_snapshot_free(&net);
        if (scan) wlan_service_scan();
    }
}
bool wifi_screen_back(void) {
    if (view==WIFI_LIST_VIEW) return false;
    view=view==WIFI_CONFIRM?previous:WIFI_LIST_VIEW;
    return true;
}
static const char *wifi_error(const wlan_snapshot_t *s,bool english) {
    if (!s->error || s->operation==WLAN_OP_CONNECT) return NULL;
    if (s->error==-RT_EBUSY) return T("无线网络忙，请稍后重试","Wi-Fi busy. Try again shortly");
    if (s->error==-RT_ETIMEOUT) return T("操作超时，请重试","Operation timed out. Retry");
    if (s->join_error && !s->connected)
        return T("连接失败，请重新扫描后重试","Connection failed. Scan and retry");
    return T("无线网络操作失败，请重试","Wi-Fi operation failed. Retry");
}
void wifi_screen_draw(mogo_canvas_t *c,bool english) {
    wlan_snapshot_t s={0};
    valid=wlan_service_snapshot(&s)==RT_EOK;
    if (!valid) {
        pref_connection_header(c,T("无线网络","Wi-Fi"));
        pref_row(c,206,0,T("网络不可用","Unavailable"),NULL,false);
        return;
    }
    revision=s.revision;
    int op=s.operation;
    if (op!=logged_op || logged_error!=s.error) {
        device_log_event(LOG_WIRELESS,N_WIFI,op,s.error);
        logged_op=op;
        logged_error=s.error;
    }
    enabled=s.enabled;
    scanning=s.scanning;
    linked=s.connected;
    if (view!=WIFI_LIST_VIEW) {
        bool confirm=view==WIFI_CONFIRM;
        pref_connection_header(c,confirm?T("遗忘网络","Forget network"):T("已保存网络","Saved network"));
        ui_line_px(c,42,confirm?350:230,600,60,ui_px(29),target.id.ssid,ALIGN_LEFT,0,15,UI_VALUE);
        target.connected=false;
        for (unsigned i=0;i<s.count;i++)
            if (wlan_network_id_equal(&s.networks[i].id,&target.id)) target.connected=s.networks[i].connected;
        if (confirm) {
            ui_line(c,36,168,612,40,20,T("仅清除 WiFi 连接信息，不影响图书","Only Wi-Fi credentials will be removed"),ALIGN_LEFT,0,15);
            pref_button(c,36,600,294,76,T("确认遗忘","Forget"),true);
            pref_button(c,354,600,294,76,T("取消","Cancel"),false);
        } else {
            pref_button(c,36,320,612,76,target.connected?T("断开","Disconnect"):T("连接","Connect"),true);
            pref_button(c,36,432,612,76,T("修改密码","Change password"),false);
            pref_button(c,36,544,612,76,T("遗忘网络","Forget network"),false);
        }
        if (!enabled) ui_line(c,42,704,600,48,21,T("请先打开 Wi-Fi","Turn on Wi-Fi first"),ALIGN_LEFT,0,15);
        wlan_service_snapshot_free(&s);
        return;
    }
    pref_wifi_t v={.enabled=enabled,.error=wifi_error(&s,english),.scanning=scanning,.saved=saved,
        .connected=s.ready,.linked=linked,.connecting=(linked && !s.ready) || s.operation==WLAN_OP_CONNECT};
    current=linked?s.current:(wlan_network_t){0};
    for (unsigned i=0;i<s.count;i++) {
        const wlan_network_t *n=s.networks+i;
        v.known+=n->saved;
        v.total+=n->available || n->connected;
        if (n->connected || (!current.id.ssid_length && n->saved)) current=*n;
    }
    if (current.id.ssid_length) v.current=current.id.ssid;
    v.can_forget=enabled && current.saved;
    unsigned total=saved?v.known:v.total;
    if (start>=total) start=0;
    v.start=start;
    count=0;
    for (unsigned i=0,skip=start;i<s.count && count<PREF_WIFI_ROWS;i++) {
        const wlan_network_t *n=s.networks+i;
        if (saved?!n->saved:(!n->available && !n->connected)) continue;
        if (skip) { skip--; continue; }
        rows[count]=*n;
        v.rows[count++]=(pref_network_t){n->id.ssid,n->connected,n->saved,n->secure,n->rssi};
    }
    v.count=count;
    more=start+count<total;
    pref_wifi(c,english,&v);
    wlan_service_snapshot_free(&s);
}
static int hit(point_t p) {
    if (view==WIFI_LIST_VIEW) return pref_wifi_hit(p.x,p.y);
    if (p.x<36 || p.x>=648) return -1;
    if (view==WIFI_CONFIRM) {
        if (p.y<600 || p.y>=676) return -1;
        return p.x<330?0:p.x>=354?1:-1;
    }
    int dy=p.y-320;
    return dy>=0 && dy<336 && dy%112<76?dy/112:-1;
}
static void confirm(void) { previous=view; view=WIFI_CONFIRM; }
static bool connect_target(void) {
    if (!enabled) return false;
    rt_err_t status=target.connected?wlan_service_disconnect():
        wlan_service_connect(&target.id,target.saved?NULL:"");
    if (status==RT_EOK) view=WIFI_LIST_VIEW;
    return status==RT_EOK;
}
bool wifi_screen_tap(point_t first,point_t p) {
    int i=hit(p);
    if (!valid || i<0 || i!=hit(first)) return true;
    if (view==WIFI_CONFIRM) {
        if (i==1) return wifi_screen_back();
        if (!enabled || wlan_service_forget(&target.id)!=RT_EOK) return false;
        view=WIFI_LIST_VIEW;
    } else if (view==WIFI_DETAIL) {
        if (!enabled) return false;
        if (!i) return connect_target();
        if (i==1) native_open(N_PASSWORD);
        else confirm();
    } else if (i==WIFI_POWER) return ui_settings_cycle(UI_SETTING_WIFI);
    else if (i==WIFI_SCAN) {
        if (!saved && enabled && !scanning) { start=0; return wlan_service_scan()==RT_EOK; }
    } else if (i==WIFI_NEAR || i==WIFI_SAVED) {
        saved=i==WIFI_SAVED;
        start=0;
    } else if (i==WIFI_PREV && start>=PREF_WIFI_ROWS) start-=PREF_WIFI_ROWS;
    else if (i==WIFI_NEXT && more) start+=PREF_WIFI_ROWS;
    else if (i==WIFI_CONNECT && enabled && current.id.ssid_length) {
        target=current;
        target.connected=linked;
        return connect_target();
    } else if (i==WIFI_FORGET && enabled && current.saved) {
        target=current;
        confirm();
    } else if ((unsigned)i<count && (saved || !scanning)) {
        target=rows[i];
        if (saved || target.connected) view=WIFI_DETAIL;
        else if (!enabled) return false;
        else if (target.secure && !target.saved) native_open(N_PASSWORD);
        else return connect_target();
    }
    return true;
}
void wifi_password_open(void) {
    reveal=false;
    ui_text_edit_init(&edit,password,sizeof password);
    ui_keyboard_begin(&edit,true);
}
void wifi_password_scope(touch_scope_t *s) {
    s->keys_top=PREF_KEYS_Y;
    s->layout=ui_keyboard_layout_id();
    s->password_visible=reveal;
}
void wifi_password_close(void) {
    ui_keyboard_end();
    volatile char *s=password;
    for (size_t i=0;i<sizeof password;i++) s[i]=0;
    reveal=false;
}
void wifi_password_draw(mogo_canvas_t *c,bool english) {
    home_status_draw(c,native_status_sample());
    pref_password(c,english,target.id.ssid,&edit,reveal);
    painter_t painter={c,glyph};
    ui_keyboard_draw(&painter,PREF_KEYS_Y);
}
bool wifi_password_tap(point_t first,point_t p) {
    if (pref_password_tap(&edit,p.x,p.y,reveal)) return true;
    if (p.x>=500 && p.x<648 && p.y>=215 && p.y<273) reveal=!reveal;
    bool done=p.x>=330 && p.x<648 && p.y>=434 && p.y<502 &&
        first.x>=330 && first.x<648 && first.y>=434 && first.y<502;
    if (p.x>=36 && p.x<314 && p.y>=434 && p.y<502) native_open(N_WIFI);
    else if (ui_keyboard_contains(p.x,p.y,PREF_KEYS_Y))
        done=ui_keyboard_tap(p.x,p.y,PREF_KEYS_Y,native_ms())==UI_KEYBOARD_DONE;
    if (!done) return true;
    if (wlan_service_connect(&target.id,password)!=RT_EOK) return false;
    view=WIFI_LIST_VIEW;
    native_open(N_WIFI);
    return true;
}
