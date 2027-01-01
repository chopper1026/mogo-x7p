// SPDX-License-Identifier: GPL-3.0-only
#include "transfer_screen.h"
#include "tts_setup.h"
#include "services/tts_key.h"
#include "app/reader_tts_ui.h"
#include "app/reader_input.h"
#include <stdatomic.h>
#include <unistd.h>
#include "ui_scale.h"
#include "app/transfer_view.h"
#include "app/file_hub.h"
#include "lock_view.h"
#include "net/wlan_service.h"
#include "services/device_log.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static portal_snapshot_t network;
static portal_upload_t progress;
static usb_card_reader_status_t usb;
static unsigned starts,stops,exports,lease_acquires,lease_releases,lease_active;
static bool fail_start,fail_lease;
static wlan_radio_status_t radio={.connected=true};
static int last_rc,last_phase,wireless_events;
extern uint32_t test_ui_ms;
void device_log_event(device_event_t event,int page,int phase,int rc) {
    assert(event==LOG_WIRELESS && (page==N_WIFI || page==N_HOTSPOT || page==N_WIFI_TRANSFER));
    assert(phase>=0);
    last_rc=rc;
    last_phase=phase;
    wireless_events++;
}
rt_err_t wlan_service_radio_status(wlan_radio_status_t *s) { *s=radio; return RT_EOK; }

rt_err_t wlan_service_lease_acquire(wlan_lease_t *lease) {
    if (!lease) return -1;
    lease->active=false;
    if (fail_lease) return -1;
    lease->active=true;
    lease_acquires++;
    lease_active++;
    return RT_EOK;
}
void wlan_service_lease_release(wlan_lease_t *lease) {
    if (!lease || !lease->active) return;
    lease->active=false;
    assert(lease_active>0);
    lease_releases++;
    lease_active--;
}

void portal_snapshot(portal_snapshot_t *s) { *s=network; }
void portal_upload_snapshot(portal_upload_t *s) { *s=progress; }
bool portal_http_files_idle(void) { return !progress.active; }
rt_err_t portal_start(void) {
    starts++;
    network.hotspot_requested=!fail_start;
    return fail_start?-1:RT_EOK;
}
void portal_stop(void) { stops++; network.hotspot_requested=false; }
void usb_card_reader_status(usb_card_reader_status_t *s) { *s=usb; }
bool usb_card_reader_set_enabled(bool enable) {
    if (enable) { assert(usb.connected); exports++; }
    usb.enabled=enable;
    return true;
}
bool card_present=true;
bool storage_card_io_available(void) { return card_present; }
uint32_t storage_revision(void) { return 1; }
bool storage_info(storage_volume_t volume,storage_info_t *s) {
    assert(volume==STORAGE_SD);
    *s=(storage_info_t){true,32ull<<30,7ull<<30};
    return true;
}
static unsigned event,returns;
extern atomic_bool test_configured;
bool wlan_service_has_saved_network(void) { return true; }
void home_tts_resume_book(uint32_t session) { assert(session==2); returns++; }
bool tts_key_delete_for(uint32_t session) { assert(session==2); test_configured=false; return true; }
unsigned tts_web_event(void) { return event; }
uint32_t tts_web_card(void) { return 2; }
bool tts_web_update(unsigned previous,unsigned status) {
    if (previous!=event) return false;
    event=(event&~15u)|status;
    return true;
}
void tts_web_publish(uint32_t session,unsigned status) {
    assert(session==2);
    event=((event&~15u)+16)|status;
}
static void render_frame(mogo_canvas_t *c,const char *name,bool english,bool large) {
    mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
    if (!strcmp(name,"files")) {
        home_status_draw(c,native_status_sample());
        file_hub_draw(c,&(file_hub_t){32ull<<30,7ull<<30,true},english);
        home_nav_draw(c,2);
    } else if (!strcmp(name,"tts-key")) tts_setup_paint(c);
    else if (!strncmp(name,"tts-",4)) {
        reader_tts_view_t v={.book_title="测试书籍",.chapter_title="第一章",.page_num=2,.page_count=18,
            .progress_pct=15,.state=TTS_PLAYING,.busy=true,.volume_pct=40,.speed_pct=100,
            .voice_label=tts_voice_label(0),.speed_label="1.0×",.key_configured=true,
            .timer_mode=READER_TTS_TIMER_15M,.timer_remaining_min=12};
        if (!strcmp(name,"tts-voice")) v.subsheet=READER_TTS_SHEET_VOICE;
        if (!strcmp(name,"tts-speed")) v.subsheet=READER_TTS_SHEET_SPEED;
        if (!strcmp(name,"tts-timer")) v.subsheet=READER_TTS_SHEET_TIMER;
        if (!strcmp(name,"tts-lock")) reader_tts_draw_standby(c,&v);
        else reader_tts_draw_player(c,&v);
        home_status_draw(c,native_status_sample());
    } else transfer_screen_draw(c,english);
    const char *dir=getenv("MOGO_TRANSFER_PREVIEW");
    if (!dir) return;
    char path[1024];
    snprintf(path,sizeof path,"%s/%s%s-%s.pgm",dir,name,large?"-large":"",english?"en":"zh");
    FILE *f=fopen(path,"wb");
    assert(f);
    fprintf(f,"P5\n684 1216\n255\n");
    for (int y=0;y<1216;y++) for (int x=0;x<684;x++) fputc(mogo_gray(c,x,y)*17,f);
    assert(!fclose(f));
}
static unsigned area_hash(const mogo_canvas_t *c,int x,int y,int w,int h) {
    unsigned sum=1;
    for (int j=0;j<h;j++) for (int i=0;i<w;i++) sum=sum*31+mogo_gray(c,x+i,y+j);
    return sum;
}
static void transfer_frame(mogo_canvas_t *c,const char *name,bool english) {
    ui_scale_apply(UI_SCALE_COUNT-1);
    render_frame(c,name,english,true);
    if (!strcmp(name,"join") || !strcmp(name,"web")) {
        /* At 200% glyphs reach the old probe point. Sample the inner padding. */
        int selected=!strcmp(name,"web");
        assert(mogo_gray(c,43+selected*316,636)<6 && mogo_gray(c,359-selected*316,636)==15);
    }
    unsigned title=area_hash(c,36,82,612,72);
    unsigned qr=area_hash(c,222,330,240,240);
    ui_scale_apply(UI_SCALE_STANDARD);
    render_frame(c,name,english,false);
    assert(title!=area_hash(c,36,82,612,72));
    if (!strcmp(name,"wifi") || !strcmp(name,"join") || !strcmp(name,"web"))
        assert(qr==area_hash(c,222,330,240,240));
}
static bool press(int x,int y) {
    return transfer_screen_input((point_t){x,y},(point_t){x,y},false,false);
}
void test_transfer(mogo_canvas_t *c) {
    transfer_view_t stale={.network={.phase=PORTAL_ON,.lan=true,.url="http://192.168.1.12/"}};
    assert(!transfer_ready(&stale));
    stale.connected=true;
    assert(transfer_ready(&stale));
    stale.network.hotspot_requested=true;
    assert(!transfer_ready(&stale));
    stale.hotspot=true;
    assert(!transfer_ready(&stale));
    assert(transfer_hit(36,608,true)==TRANSFER_JOIN && transfer_hit(332,610,true)==TRANSFER_NONE);
    assert(transfer_hit(352,608,false)==TRANSFER_NONE && transfer_hit(647,663,true)==TRANSFER_WEB);
    assert(transfer_hit(36,976,false)==TRANSFER_ACTION && transfer_hit(647,1052,true)==TRANSFER_NONE);
    for (int en=0;en<2;en++) {
        transfer_frame(c,"files",en);
        starts=stops=exports=lease_acquires=lease_releases=lease_active=0;
        fail_lease=false;
        network=(portal_snapshot_t){.lan=true,.phase=PORTAL_ON,.url="http://192.168.1.12/"};
        progress=(portal_upload_t){0};
        transfer_screen_open(N_WIFI_TRANSFER);
        assert(lease_acquires==1 && lease_active==1);
        transfer_frame(c,"wifi",en);
        assert(!press(115,636) && !starts && !press(140,915));
        progress=(portal_upload_t){.active=true,.total=16<<20,.received=8<<20,.revision=1,
            .name="一段很长的文件名称，用于核对进度与文件名不会重叠.epub"};
        assert(transfer_screen_changed());
        transfer_frame(c,"upload",en);
        assert(!mogo_gray(c,340,830) && mogo_gray(c,350,830)>0);
        progress=(portal_upload_t){0};
        assert(press(340,1014) && !stops && lease_active==0 && lease_releases==1);
        /* Lock / unlock round-trip re-acquires and releases the Wi-Fi transfer lease. */
        transfer_screen_open(N_WIFI_TRANSFER);
        assert(lease_active==1);
        transfer_screen_close();
        assert(lease_active==0);
        transfer_screen_resume();
        assert(lease_active==1);
        assert(transfer_screen_back(en) && lease_active==0);
        network=(portal_snapshot_t){0};
        radio=(wlan_radio_status_t){0};
        test_ui_ms=UINT32_MAX-500;
        transfer_screen_open(N_WIFI_TRANSFER);
        render_frame(c,"connecting",en,false);
        int events=wireless_events;
        assert(!transfer_screen_changed());
        radio.join_error=-1;
        assert(transfer_screen_changed());
        render_frame(c,"failed-wifi",en,false);
        assert(last_rc==-1 && !transfer_screen_changed());
        render_frame(c,"failed-wifi",en,false);
        assert(wireless_events==events+1);
        radio.busy=true;
        assert(transfer_screen_changed());
        render_frame(c,"joining",en,false);
        test_ui_ms+=44999;
        assert(!transfer_screen_changed());
        ++test_ui_ms;
        assert(transfer_screen_changed());
        render_frame(c,"timeout",en,false);
        assert(last_rc==-RT_ETIMEOUT && !transfer_screen_changed());
        radio=(wlan_radio_status_t){.connected=true};
        assert(transfer_screen_changed());
        render_frame(c,"recovered",en,false);
        assert(last_rc==0 && !transfer_screen_changed());
        transfer_screen_close();
        test_ui_ms=1;
        /* Active hotspot prevents Wi-Fi transfer from acquiring an STA lease. */
        network=(portal_snapshot_t){.phase=PORTAL_ON,.hotspot_requested=true,.url="http://192.168.4.1/"};
        unsigned before_ap=lease_acquires;
        transfer_screen_open(N_WIFI_TRANSFER);
        assert(lease_acquires==before_ap && lease_active==0);
        transfer_screen_close();
        fail_start=true;
        network=(portal_snapshot_t){.phase=PORTAL_ERROR};
        transfer_screen_open(N_HOTSPOT);
        assert(lease_active==0);
        transfer_frame(c,"retry",en);
        fail_start=false;
        assert(press(340,1014) && starts==2);
        network=(portal_snapshot_t){.phase=PORTAL_ERROR,.failure=PORTAL_FAIL_HTTP,.error=-7,
                                    .hotspot_requested=true,.revision=2};
        render_frame(c,"failed-listener",en,false);
        assert(last_rc==-7 && last_phase==PORTAL_FAIL_HTTP && press(340,1014) && starts==3);
        network=(portal_snapshot_t){.phase=PORTAL_ON,.hotspot_requested=true,.clients=1,
            .ssid="EPD-1234",.password="12345678",.url="http://192.168.4.1/"};
        transfer_frame(c,"join",en);
        assert(mogo_gray(c,70,636)<6 && mogo_gray(c,370,636)==15);
        assert(press(450,636));
        transfer_frame(c,"web",en);
        assert(mogo_gray(c,70,636)==15 && mogo_gray(c,370,636)<6);
        assert(transfer_screen_input((point_t){120,400},(point_t){450,410},false,en));
        assert(!press(140,636) && press(63,110) && stops==1);
        usb=(usb_card_reader_status_t){.supported=true};
        transfer_screen_open(N_USB);
        transfer_frame(c,"waiting",en);
        assert(!exports && !press(100,636));
        usb.connected=true;
        assert(transfer_screen_changed() && exports==1);
        usb.ready=true;
        assert(transfer_screen_changed());
        transfer_frame(c,"usb",en);
        usb.enabled=usb.ready=false;
        assert(transfer_screen_changed() && exports==1);
        assert(press(342,1014) && !usb.enabled);
    }
    network=(portal_snapshot_t){.lan=true,.lan_available=true,.phase=PORTAL_ON,
        .lan_url="http://192.168.1.12/",.url="http://192.168.1.12/"};
    card_present=true;
    progress.active=false;
    test_configured=false;
    tts_setup_start(true);
    tts_setup_enter();
    assert(tts_setup_tick(N_TTS_SETUP));
    const char *frames[]={"tts-key","tts-player","tts-lock","tts-voice","tts-speed","tts-timer"};
    mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
    page_back_icon(c);
    unsigned back=area_hash(c,34,90,48,48);
    for (int i=0;i<6;i++) {
        render_frame(c,frames[i],false,false);
        if (i<2) assert(area_hash(c,34,90,48,48)==back);
    }
    test_configured=true;
    tts_web_publish(2,TTS_WEB_SAVED);
    assert(tts_setup_tick(N_TTS_SETUP));
    test_ui_ms+=1399;
    tts_setup_tick(N_TTS_SETUP);
    assert(!returns);
    ++test_ui_ms;
    tts_setup_tick(N_TTS_SETUP);
    assert(returns==1);
    tts_setup_leave();
    extern atomic_uint test_probes;
    extern atomic_int test_http;
    tts_setup_start(true);
    tts_setup_enter();
    test_http=401;
    tts_web_publish(2,TTS_WEB_PENDING);
    assert(tts_setup_tick(N_TTS_SETUP));
    for (int i=0;i<1000 && tts_busy();i++) usleep(1000);
    tts_setup_tick(N_TTS_SETUP);
    assert((event&15u)==TTS_WEB_KEY && test_probes==1);
    test_ui_ms+=2000;
    tts_setup_tick(N_TTS_SETUP);
    assert(returns==1);
    test_http=200;
    tts_web_publish(2,TTS_WEB_PENDING);
    assert(tts_setup_tick(N_TTS_SETUP));
    for (int i=0;i<1000 && tts_busy();i++) usleep(1000);
    tts_setup_tick(N_TTS_SETUP);
    assert((event&15u)==TTS_WEB_OK && test_probes==2);
    test_ui_ms+=1599;
    tts_setup_tick(N_TTS_SETUP);
    assert(returns==1);
    test_ui_ms++;
    tts_setup_tick(N_TTS_SETUP);
    assert(returns==2);
    tts_setup_leave();
    tts_setup_start(false);
    tts_setup_enter();
    assert(tts_setup_input((point_t){450,1112},(point_t){450,1112}) && !test_configured);
    tts_setup_leave();
    puts("PASS MiMo GRAY4 player, sheets, standby, key setup, delayed book return and deletion");
    puts("PASS transfer layouts, direct access, progress, QR tabs, AP retry and single USB export per entry");
}
