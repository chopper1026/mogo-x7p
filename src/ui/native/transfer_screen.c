// SPDX-License-Identifier: GPL-3.0-only
#include "transfer_screen.h"
#include "app/transfer_view.h"
#include "app/nav_theme.h"
#include "lock_view.h"
#include "net/wlan_service.h"
#include "portal/portal_http.h"
#include "services/device_log.h"
#include <stdlib.h>
#include <string.h>

static native_page_t mode;
static transfer_view_t view;
static usb_card_reader_status_t reader;
static bool waiting,usb_failed;
static uint64_t capacity;
static uint32_t card_revision;
static wlan_lease_t wifi_lease;
static uint32_t wifi_since;
static int last_phase,last_error;
static rt_err_t start_error;

static void report(int phase,int error) {
    if (phase==last_phase && error==last_error) return;
    last_phase=phase;
    last_error=error;
    device_log_event(LOG_WIRELESS,mode,phase,error);
}

static void acquire_wifi(void) {
    if (wifi_lease.active) return;
    portal_snapshot_t s;
    portal_snapshot(&s);
    wifi_since=native_ms();
    start_error=s.hotspot_requested?RT_EOK:wlan_service_lease_acquire(&wifi_lease);
}
void transfer_screen_close(void) {
    wlan_service_lease_release(&wifi_lease);
}
void transfer_screen_resume(void) {
    if (mode==N_WIFI_TRANSFER) acquire_wifi();
}

static void poll_usb(void) {
    usb_card_reader_status(&reader);
    // Arm once per explicit entry. Eject or unplug must never re-export the card.
    if (waiting && reader.connected && !reader.busy) {
        waiting=false;
        storage_info_t info;
        capacity=storage_info(STORAGE_SD,&info)?info.total:0;
        usb_failed=!portal_http_files_idle() || !usb_card_reader_set_enabled(true);
        usb_card_reader_status(&reader);
    }
    if (usb_failed) reader.error=-1;
}
static void start_ap(void) {
    view.show_url=false;
    start_error=portal_http_files_idle()?portal_start():-RT_EBUSY;
    view.failed=start_error!=RT_EOK;
}
void transfer_screen_open(native_page_t page) {
    transfer_screen_close();
    mode=page;
    last_phase=-1;
    view=(transfer_view_t){.hotspot=page==N_HOTSPOT};
    if (page==N_USB) {
        usb_card_reader_status(&reader);
        capacity=0;
        waiting=reader.supported && !reader.enabled;
        usb_failed=false;
        poll_usb();
        return;
    }
    if (view.hotspot) start_ap();
    else acquire_wifi();
}
static int wifi_error(wlan_radio_status_t radio) {
    if (!wifi_lease.active || radio.connected) return RT_EOK;
    if (native_elapsed(wifi_since)>=45000) return -RT_ETIMEOUT;
    return radio.busy?RT_EOK:radio.join_error;
}
static void sample_network(void) {
    portal_snapshot(&view.network);
    portal_upload_snapshot(&view.upload);
    int error=start_error?start_error:view.network.error;
    if (view.hotspot) {
        view.failed=start_error || !view.network.hotspot_requested || view.network.phase==PORTAL_ERROR;
        view.timed_out=view.failed && error==-RT_ETIMEOUT;
    }
    if (!view.hotspot) {
        wlan_snapshot_t s={0};
        wlan_radio_status_t radio={0};
        wlan_service_radio_status(&radio);
        if (view.connected && !radio.connected) wifi_since=native_ms();
        view.connected=radio.connected;
        int join=wifi_error(radio);
        if (join) error=join;
        view.failed=join || (view.connected && view.network.phase==PORTAL_ERROR);
        view.timed_out=join==-RT_ETIMEOUT;
        view.connecting=wifi_lease.active && !view.connected && !view.failed;
        view.station[0]=0;
        if (wlan_service_snapshot(&s)==RT_EOK) {
            if (s.connected) memcpy(view.station,s.current.id.ssid,sizeof view.station);
            wlan_service_snapshot_free(&s);
        }
    }
    report(view.hotspot && view.network.failure?(int)view.network.failure:(int)view.network.phase,error);
    if (!transfer_ready(&view))
        view.upload=(portal_upload_t){.revision=view.upload.revision};
    card_revision=storage_revision();
    if (!storage_card_io_available()) view.card=(storage_info_t){0};
    else if (!view.upload.active || !view.card.mounted) storage_info(STORAGE_SD,&view.card);
}
void transfer_screen_draw(mogo_canvas_t *c,bool english) {
    home_status_draw(c,native_status_sample());
    if (mode==N_USB) {
        poll_usb();
        transfer_usb_draw(c,reader,capacity,waiting,english);
    } else {
        sample_network();
        transfer_network_draw(c,&view,english);
        home_nav_draw(c,2);
    }
}
bool transfer_screen_changed(void) {
    if (mode==N_USB) {
        usb_card_reader_status_t old=reader;
        poll_usb();
        return old.enabled!=reader.enabled || old.ready!=reader.ready || old.busy!=reader.busy ||
               old.error!=reader.error || old.connected!=reader.connected;
    }
    portal_snapshot_t s;
    portal_upload_t u;
    portal_snapshot(&s);
    portal_upload_snapshot(&u);
    wlan_radio_status_t radio={0};
    if (!view.hotspot) wlan_service_radio_status(&radio);
    int join=wifi_error(radio);
    bool connecting=wifi_lease.active && !radio.connected && !join;
    return s.revision!=view.network.revision || u.revision!=view.upload.revision ||
           storage_revision()!=card_revision ||
           (!view.hotspot && (view.connected!=radio.connected || view.connecting!=connecting ||
            view.timed_out!=(join==-RT_ETIMEOUT)));
}
bool transfer_screen_input(point_t from,point_t to,bool back,bool english) {
    int tab=back || mode==N_USB?-1:nav_tab(from.x,from.y,to.x,to.y);
    transfer_control_t hit=back?TRANSFER_BACK:transfer_hit(to.x,to.y,view.hotspot);
    if (!back && tab<0) {
        int dx=to.x-from.x,dy=to.y-from.y;
        if (view.hotspot && from.y>=160 && from.y<UI_NAV_TOUCH_TOP && to.y<UI_NAV_TOUCH_TOP &&
            abs(dx)>65 && abs(dx)>abs(dy)) hit=dx<0?TRANSFER_WEB:TRANSFER_JOIN;
        else if (abs(dx)>=28 || abs(dy)>=28 || hit!=transfer_hit(from.x,from.y,view.hotspot)) return false;
    }
    bool action=hit==TRANSFER_ACTION;
    if (mode==N_USB) {
        if (hit!=TRANSFER_BACK && !action) return false;
        waiting=false;
        if (!usb_card_reader_set_enabled(false)) {
            native_notice(english?"Eject the drive and try again":"请安全弹出后重试");
            return true;
        }
    } else {
        if (hit==TRANSFER_JOIN || hit==TRANSFER_WEB) {
            bool url=hit==TRANSFER_WEB;
            if (url==view.show_url) return false;
            view.show_url=url;
            return true;
        }
        if (tab<0 && !action && hit!=TRANSFER_BACK) return false;
        if (!portal_http_files_idle()) {
            native_notice(english?"Wait for transfer to finish":"请等待传输完成");
            return true;
        }
        if (action && view.hotspot && view.failed) { start_ap(); return true; }
        if (action && !view.hotspot && view.network.hotspot_requested) {
            transfer_screen_close();
            native_open(N_HOTSPOT);
            return true;
        }
        if (action && !view.hotspot && !view.connected) {
            transfer_screen_close();
            native_open(N_WIFI);
            return true;
        }
        if (view.hotspot && !start_error) portal_stop();
    }
    transfer_screen_close();
    native_open(N_HOME_VIEW);
    if (tab>=0) home_select_tab(tab);
    return true;
}
bool transfer_screen_back(bool english) {
    if (mode==N_USB) {
        waiting=false;
        if (!usb_card_reader_set_enabled(false)) {
            native_notice(english?"Eject the drive and try again":"请安全弹出后重试");
            return false;
        }
    } else {
        if (!portal_http_files_idle()) {
            native_notice(english?"Wait for transfer to finish":"请等待传输完成");
            return false;
        }
        if (view.hotspot && !start_error) portal_stop();
    }
    transfer_screen_close();
    native_open(N_HOME_VIEW);
    return true;
}
