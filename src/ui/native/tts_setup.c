// The UI owns verification, HTTP only publishes a versioned card event.
#include "tts_setup.h"
#include "lock_view.h"
#include "app/reader_tts_ui.h"
#include "services/tts_key.h"
#include "app/home_header.h"
#include "net/wlan_service.h"
#include "portal/portal.h"
#include "portal/portal_http.h"
#include "storage.h"
#include <string.h>

static struct {
    bool book,verify,web,configured,sd,wifi,ready,failed;
    uint32_t book_card,card,deadline,revision,started;
    unsigned event;
    char mask[TTS_KEY_MASK_BYTES],ssid[33];
    const char *message;
    wlan_lease_t lease;
    portal_snapshot_t portal;
} setup;

static void read_status(void) {
    setup.card=storage_card_session();
    setup.sd=storage_card_io_available();
    setup.configured=setup.sd && tts_key_configured(setup.mask);
    setup.wifi=wlan_service_has_saved_network();
}
void tts_setup_start(bool book) {
    setup.book=book;
    setup.book_card=storage_card_session();
    native_open(N_TTS_SETUP);
}
void tts_setup_enter(void) {
    setup.message="";
    memset(&setup.portal,0,sizeof setup.portal);
    setup.event=tts_web_event();
    setup.deadline=0;
    setup.started=native_ms();
    setup.revision=UINT32_MAX;
    setup.ready=setup.failed=false;
    setup.ssid[0]=0;
    read_status();
    if (setup.wifi && wlan_service_lease_acquire(&setup.lease)!=RT_EOK)
        setup.message="启动 Wi-Fi 服务失败，可切换或重连";
}
void tts_setup_leave(void) {
    if (setup.verify) tts_stop();
    unsigned current=tts_web_event();
    if ((current&15u)==TTS_WEB_PENDING || (current&15u)==TTS_WEB_RUNNING)
        tts_web_update(current,TTS_WEB_FAILED);
    setup.verify=setup.web=false;
    setup.deadline=0;
    wlan_service_lease_release(&setup.lease);
}
void tts_setup_back(void) {
    if (!portal_http_files_idle()) return;
    bool book=setup.book;
    read_status();
    native_open(book?N_HOME_VIEW:N_SETTINGS);
    if (book && setup.configured && setup.book_card==setup.card)
        home_tts_resume_book(setup.card);
}
static unsigned result(void) {
    tts_state_t state=tts_state();
    if (state==TTS_DONE) return TTS_WEB_OK;
    if (state==TTS_KEY_ERROR) return TTS_WEB_KEY;
    if (state==TTS_LIMIT_ERROR) return TTS_WEB_LIMIT;
    if (state==TTS_TIMEOUT) return TTS_WEB_TIMEOUT;
    return state==TTS_AUDIO_ERROR || state>=TTS_AMP_ERROR?TTS_WEB_AUDIO:TTS_WEB_FAILED;
}
static void verify(bool web) {
    setup.deadline=0;
    setup.web=web;
    setup.verify=true;
    setup.message=tts_verify_result_text(TTS_WEB_RUNNING);
    tts_start_verify();
}
bool tts_setup_tick(native_page_t page) {
    bool dedicated=page==N_TTS_SETUP;
    if (!dedicated && page!=N_WIFI_TRANSFER && page!=N_HOTSPOT) return false;
    bool change=false;
    unsigned event=tts_web_event();
    if (event!=setup.event) {
        setup.event=event;
        setup.deadline=0;
        if (setup.verify) tts_stop();
        setup.verify=setup.web=false;
        read_status();
        change=true;
        if (setup.card!=tts_web_card()) {
            if ((event&15u)==TTS_WEB_PENDING) tts_web_update(event,TTS_WEB_FAILED);
        } else if ((event&15u)==TTS_WEB_SAVED) {
            setup.message="密钥已保存到 TF 卡";
            if (dedicated && setup.book && setup.configured) setup.deadline=native_ms()+1400;
        } else if ((event&15u)==TTS_WEB_DELETED) setup.message="已删除 TF 卡中的小米密钥";
    }
    if (setup.card!=storage_card_session() || setup.sd!=storage_card_io_available()) {
        if (setup.verify) {
            tts_stop();
            if (setup.web) tts_web_update(setup.event,TTS_WEB_FAILED);
            setup.web=setup.verify=false;
        }
        setup.deadline=0;
        read_status();
        setup.message=setup.sd?"":"TF 卡已拔出，无法保存密钥";
        change=true;
    }
    if ((setup.event&15u)==TTS_WEB_PENDING && !tts_busy()) {
        if (!setup.configured || setup.card!=tts_web_card()) {
            tts_web_update(setup.event,TTS_WEB_FAILED);
        } else if (tts_web_update(setup.event,TTS_WEB_RUNNING)) {
            setup.event=(setup.event&~15u)|TTS_WEB_RUNNING;
            verify(true);
        }
        change=true;
    }
    if (setup.verify && !tts_busy() && setup.event==tts_web_event()) {
        unsigned code=result();
        if (setup.web && tts_web_update(setup.event,code)) {
            setup.event=(setup.event&~15u)|code;
            if (dedicated && setup.book && code==TTS_WEB_OK) setup.deadline=native_ms()+1600;
        }
        if (setup.sd) setup.message=tts_verify_result_text(code);
        setup.verify=setup.web=false;
        change=true;
    }
    if (!dedicated) return false;
    portal_snapshot(&setup.portal);
    size_t n=strlen(setup.portal.lan_url);
    if (n && setup.portal.lan_url[n-1]=='/') setup.portal.lan_url[n-1]=0;
    bool ready=setup.portal.phase==PORTAL_ON && setup.portal.lan && !setup.portal.hotspot_requested &&
               setup.portal.lan_available && *setup.portal.lan_url;
    bool failed=setup.portal.phase==PORTAL_ERROR || (!ready && native_elapsed(setup.started)>45000);
    if (setup.revision!=setup.portal.revision || setup.ready!=ready || setup.failed!=failed) {
        setup.revision=setup.portal.revision;
        setup.ready=ready;
        setup.failed=failed;
        wlan_snapshot_t snapshot={0};
        if (wlan_service_snapshot(&snapshot)==RT_EOK) {
            if (snapshot.connected) {
                memcpy(setup.ssid,snapshot.current.id.ssid,sizeof setup.ssid-1);
                setup.ssid[sizeof setup.ssid-1]=0;
                if (!ready && !*setup.message) setup.message="Wi-Fi 已连接，正在开启配置网页…";
            }
            wlan_service_snapshot_free(&snapshot);
        }
        if ((ready || failed) && (!strcmp(setup.message,"Wi-Fi 已连接，正在开启配置网页…") ||
            !strcmp(setup.message,"正在重新连接 Wi-Fi…"))) setup.message="";
        if (failed && !*setup.message) setup.message="启动 Wi-Fi 服务失败，可切换或重连";
        change=true;
    }
    if (setup.deadline && !setup.verify && (int32_t)(native_ms()-setup.deadline)>=0 && setup.event==tts_web_event())
        tts_setup_back();
    return change;
}
void tts_setup_paint(mogo_canvas_t *canvas) {
    tts_setup_view_t view={setup.sd,setup.wifi,setup.failed,setup.ready,setup.configured,
                           setup.portal.lan_url,setup.ssid,setup.mask,setup.message};
    tts_setup_draw(canvas,&view);
    home_status_draw(canvas,native_status_sample());
}
bool tts_setup_input(point_t first,point_t last) {
    int hit=tts_setup_hit(last.x,last.y,setup.configured);
    if (hit<0 || hit!=tts_setup_hit(first.x,first.y,setup.configured) || !portal_http_files_idle()) return false;
    if (hit==3) { tts_setup_back(); return true; }
    setup.deadline=0;
    if (hit==1 || (hit==0 && setup.sd && !setup.wifi)) native_open(N_WIFI);
    else if (!setup.sd) read_status();
    else if (hit==2) {
        if (setup.verify) tts_stop();
        setup.verify=false;
        if (tts_key_delete_for(setup.card)) {
            tts_web_publish(setup.card,TTS_WEB_DELETED);
            setup.event=tts_web_event();
            setup.message="已清除 TF 卡中的小米密钥";
        }
        read_status();
    } else if (setup.configured) {
        if (!tts_busy() && setup.card==storage_card_session()) verify(false);
    } else {
        tts_setup_leave();
        tts_setup_enter();
        setup.message="正在重新连接 Wi-Fi…";
    }
    return true;
}
