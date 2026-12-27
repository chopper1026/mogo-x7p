// SPDX-License-Identifier: GPL-3.0-only
#include <assert.h>
#include <unistd.h>
#include "storage.h"
#undef STORAGE_FLASH_ROOT
#define STORAGE_FLASH_ROOT "energy"
#include "../../src/mogo/services/power_history.c"
#include "app/power_usage.h"
#include "app/log_view.h"
#include "app/upgrade_view.h"
typedef uint32_t rt_tick_t;
typedef int rt_err_t;
enum { RT_TICK_PER_SECOND=1000 };
#include "power_samples.h"

static bool refuse;
static unsigned writes;
bool storage_file_replace(const char *path,const void *p,size_t n) {
    assert(!strcmp(path,paths[0]) || !strcmp(path,paths[1]));
    if (refuse) return false;
    FILE *f=fopen(path,"wb");
    assert(f && fwrite(p,1,n,f)==n && !fclose(f));
    writes++;
    return true;
}
static void restart(void) {
    mogo_free(history);
    history=NULL;
    loaded=dirty=false;
    last_valid_ms=last_utc=last_flush=0;
    active=-1;
    power_history_break();
}
static void overnight_history(uint32_t utc) {
    battery_snapshot_t b={.running=true,.voltage_valid=true,.percentage_valid=true,
        .charge_valid=true,.percentage=99,.voltage_mv=4130};
    const uint32_t start=UINT32_MAX-31000u;
    b.last_success_tick=start;
    assert(history_level(&b,start+65000)==99 && history_level(&b,start+65001)==-1);
    b.usb_present=true;
    assert(history_level(&b,start+30000)==99 && history_level(&b,start+30001)==-1);
    b.usb_present=false;
    b.voltage_mv=3600;
    assert(history_level(&b,start+35000)==99 && history_level(&b,start+35001)==-1);
    b.voltage_valid=false;
    assert(history_level(&b,start)==-1);
    b.voltage_valid=true;
    b.voltage_mv=4130;
    // Empty in-memory history, independent of the recovery fixtures on disk.
    history=mogo_calloc(1,sizeof *history);
    assert(history);
    loaded=true;
    last_flush=start;
    for (unsigned s=0;s<=7*3600;s++) {
        uint32_t now=start+s*1000;
        if (s%60==0) {
            b.last_success_tick=now;
            b.percentage=99-(int)(s/4200);
        }
        power_history_sample(now,utc+s,history_level(&b,now),false);
    }
    power_view_t view;
    power_history_view(&view,false,utc+7*3600,0);
    assert(view.level==93 && view.used==6 && !view.has_gap && view.length==85);
    power_history_break();
    power_history_sample(start+14*3600000u,utc+14*3600,87,false);
    power_history_view(&view,false,utc+14*3600,0);
    assert(view.used==6 && view.has_gap && view.period[23].gap_delta==-6);
    restart();
}
static void graphs(const power_view_t *v) {
    static uint8_t bits[MOGO_PIXELS/2],reference[MOGO_PIXELS/2];
    mogo_canvas_t c;
    assert(mogo_canvas_init(&c,bits,sizeof bits));
    for (int en=0;en<=1;en++) {
        memset(bits,255,sizeof bits);
        ui_power_usage_draw(&c,v,v->count-1,false,en);
        memcpy(reference,bits,sizeof bits);
        assert(mogo_gray(&c,0,0)==15 && mogo_gray(&c,340,1200)==15);
        c.dirty=(mogo_rect_t){0};
        mogo_fill(&c,(mogo_rect_t){0,428,MOGO_WIDTH,656},15);
        ui_power_usage_draw(&c,v,0,true,en);
        for (int x=0;x<MOGO_WIDTH;x++)
            assert(!memcmp(bits+x*MOGO_HEIGHT/2,reference+x*MOGO_HEIGHT/2,UI_POWER_USAGE_CHARTS_TOP/2));
        assert(c.dirty.h && c.dirty.y>=428 && c.dirty.y+c.dirty.h<=1084);
        memcpy(reference,bits,sizeof bits);
        memset(bits,255,sizeof bits);
        ui_power_usage_draw(&c,v,0,false,en);
        assert(!memcmp(reference,bits,sizeof bits));
    }
}
static void diagnostics(void) {
    assert(log_view_hit(35,245)==LOG_NONE && log_view_hit(36,244)==LOG_TOGGLE);
    assert(log_view_hit(647,357)==LOG_TOGGLE && log_view_hit(648,357)==LOG_NONE);
    assert(log_view_hit(200,358)==LOG_NONE && log_view_hit(200,529)==LOG_SEND);
    assert(log_view_hit(36,530)==LOG_CLEAR && log_view_hit(647,607)==LOG_CLEAR);
    assert(log_view_hit(36,608)==LOG_NONE);
    log_send_view_t prompt={.phase=SEND_CONFIRM,.session=3,.size=600};
    device_log_status_t changed={.ready=true,.session=3,.bytes=701};
    assert(!log_confirm_current(&prompt,&changed));
    assert(prompt.phase==SEND_CONFIRM && prompt.size==701 && prompt.size_updated);
    assert(log_confirm_current(&prompt,&changed));
    changed.bytes=0;
    assert(!log_confirm_current(&prompt,&changed) && prompt.phase==SEND_EMPTY);
    prompt.phase=SEND_CONFIRM;
    changed.session++;
    assert(!log_confirm_current(&prompt,&changed) && prompt.phase==SEND_CARD);
    assert(!log_confirm_current(&prompt,&changed));
    assert(log_send_hit(SEND_CONFIRM,36,822)==LOG_ACCEPT);
    assert(log_send_hit(SEND_CONFIRM,648,822)==LOG_NONE);
    assert(log_send_hit(SEND_CONFIRM,36,900)==LOG_NONE);
    assert(log_send_hit(SEND_ACTIVE,36,822)==LOG_NONE);
    assert(log_send_hit(SEND_ACTIVE,647,1015)==LOG_CLOSE);
    static uint8_t bits[MOGO_PIXELS/2],ref[MOGO_PIXELS/2];
    mogo_canvas_t canvas;
    assert(mogo_canvas_init(&canvas,bits,sizeof bits));
    for (int en=0;en<=1;en++) {
        device_log_status_t state={0};
        memset(bits,255,sizeof bits);
        log_view_draw(&canvas,&state,false,en,false,NULL);
        assert(mogo_gray(&canvas,568,301)==0 && mogo_gray(&canvas,600,301)==15);
        assert(mogo_gray(&canvas,580,284)==15);
        memcpy(ref,bits,sizeof ref);
        memset(bits,255,sizeof bits);
        state=(device_log_status_t){.enabled=true,.ready=true,.lines=23456,.errors=2,.dropped=1};
        log_view_draw(&canvas,&state,true,en,true,NULL);
        assert(mogo_gray(&canvas,568,301)==0 && mogo_gray(&canvas,600,301)==15);
        assert(mogo_gray(&canvas,580,284)==0);
        assert(memcmp(ref,bits,sizeof ref)!=0);
        for (int i=SEND_CONFIRM;i<=SEND_FULL;i++) {
            log_send_view_t task={.phase=i,.sent=8388608,.size=8388608,.code="2345-X7PA"};
            memset(bits,255,sizeof bits);
            log_view_draw(&canvas,&state,false,en,true,&task);
            assert(mogo_gray(&canvas,342,938)==0);
        }
    }
}
void energy_regression(void) {
    diagnostics();
    upgrade_consent_t token={7,42};
    epd_ota_snapshot_t offer={.state=EPD_OTA_DOWNLOADING,.offer.release_id=7};
    assert(!upgrade_take_install(&token,&offer,42) && token.release);
    offer.state=EPD_OTA_VERIFYING;
    assert(!upgrade_take_install(&token,&offer,42) && token.release);
    offer.state=EPD_OTA_READY_TO_INSTALL;
    assert(upgrade_take_install(&token,&offer,42));
    assert(!upgrade_take_install(&token,&offer,42));
    token=(upgrade_consent_t){7,42};
    assert(!upgrade_take_install(&token,&offer,43) && !token.release);
    token=(upgrade_consent_t){8,42};
    assert(!upgrade_take_install(&token,&offer,42) && !token.release);
    for (int state=EPD_OTA_IDLE;state<=EPD_OTA_ERROR;state++) {
        if (state==EPD_OTA_READY_TO_INSTALL) continue;
        offer.state=state;
        token=(upgrade_consent_t){7,42};
        assert(!upgrade_take_install(&token,&offer,42));
        assert(!!token.release==(state==EPD_OTA_VERIFYING || state==EPD_OTA_DOWNLOADING));
    }
    assert(upgrade_hit(EPD_OTA_IDLE,UPGRADE_VIEW_MAIN,true,false,162,418)==UPGRADE_CHECK);
    assert(upgrade_hit(EPD_OTA_IDLE,UPGRADE_VIEW_MAIN,true,false,522,418)==UPGRADE_NONE);
    assert(upgrade_hit(EPD_OTA_IDLE,UPGRADE_VIEW_MAIN,false,false,342,450)==UPGRADE_NONE);
    assert(upgrade_hit(EPD_OTA_AVAILABLE,UPGRADE_VIEW_MAIN,true,false,342,450)==UPGRADE_CONFIRM);
    assert(upgrade_hit(EPD_OTA_VERIFYING,UPGRADE_VIEW_MAIN,true,false,342,450)==UPGRADE_NONE);
    assert(upgrade_hit(EPD_OTA_DOWNLOADING,UPGRADE_VIEW_MAIN,true,false,500,560)==UPGRADE_PAUSE);
    assert(upgrade_hit(EPD_OTA_DOWNLOADING,UPGRADE_VIEW_MAIN,true,false,120,560)==UPGRADE_NONE);
    assert(upgrade_hit(EPD_OTA_READY_TO_INSTALL,UPGRADE_VIEW_MAIN,true,false,342,450)==UPGRADE_CONFIRM);
    assert(upgrade_hit(EPD_OTA_READY_TO_INSTALL,UPGRADE_VIEW_MAIN,true,false,400,920)==UPGRADE_TOGGLE);
    assert(upgrade_hit(EPD_OTA_READY_TO_INSTALL,UPGRADE_VIEW_CONFIRM,true,false,364,896)==UPGRADE_DOWNLOAD);
    assert(upgrade_hit(EPD_OTA_READY_TO_INSTALL,UPGRADE_VIEW_CONFIRM,true,false,363,896)==UPGRADE_NONE);
    assert(upgrade_hit(EPD_OTA_READY_TO_INSTALL,UPGRADE_VIEW_CONFIRM,true,false,60,950)==UPGRADE_LATER);
    assert(upgrade_hit(EPD_OTA_AVAILABLE,UPGRADE_VIEW_CONFIRM,true,false,364,896)==UPGRADE_DOWNLOAD);
    assert(upgrade_hit(EPD_OTA_IDLE,UPGRADE_VIEW_MAIN,true,false,44,896)==UPGRADE_TOGGLE);
    assert(upgrade_hit(EPD_OTA_DOWNLOADING,UPGRADE_VIEW_MAIN,true,false,44,932)==UPGRADE_TOGGLE);
    assert(upgrade_hit(EPD_OTA_IDLE,UPGRADE_VIEW_MAIN,true,false,300,700)==UPGRADE_NONE);
    assert(upgrade_hit(EPD_OTA_IDLE,UPGRADE_VIEW_MAIN,true,true,300,700)==UPGRADE_HISTORY);
    assert(upgrade_hit(EPD_OTA_IDLE,UPGRADE_VIEW_MAIN,false,true,300,700)==UPGRADE_HISTORY);
    assert(upgrade_hit(EPD_OTA_DOWNLOADING,UPGRADE_VIEW_MAIN,true,true,300,760)==UPGRADE_HISTORY);
    assert(upgrade_hit(EPD_OTA_IDLE,UPGRADE_VIEW_HISTORY,true,true,342,950)==UPGRADE_CLOSE_HISTORY);
    assert(upgrade_hit(EPD_OTA_IDLE,UPGRADE_VIEW_HISTORY,true,true,100,950)==UPGRADE_NONE);
    static uint8_t frame[MOGO_PIXELS/2];
    mogo_canvas_t view;
    assert(mogo_canvas_init(&view,frame,sizeof(frame)));
    epd_ota_history_t last={.valid=true,.version_code=10134,.version_name="0.1.1-beta.4",
        .date="2026-12-27",.changelog="优化系统升级界面并支持查看最近一次更新日志。"};
    for (int en=0;en<=1;en++) for (int state=0;state<=EPD_OTA_ERROR;state++) {
        memset(frame,255,sizeof(frame));
        epd_ota_snapshot_t info={.state=state,.progress_pct=100,.has_offer=true};
        upgrade_draw(&view,&info,&last,"0.1.1-beta.4","2026-12-27",true,true,UPGRADE_VIEW_MAIN,en);
        if (state==EPD_OTA_AVAILABLE || state==EPD_OTA_READY_TO_INSTALL) {
            memset(frame,255,sizeof(frame));
            upgrade_draw(&view,&info,&last,"0.1.1-beta.4","2026-12-27",true,true,UPGRADE_VIEW_CONFIRM,en);
            assert(mogo_gray(&view,400,930)==0);
        }
    }
    memset(frame,255,sizeof(frame));
    upgrade_draw(&view,&(epd_ota_snapshot_t){.state=EPD_OTA_UP_TO_DATE},&last,"0.1.1-beta.4",
                 "2026-12-27",true,true,UPGRADE_VIEW_HISTORY,false);
    assert(mogo_gray(&view,550,260)==0);
    assert(upgrade_hit(EPD_OTA_AVAILABLE,UPGRADE_VIEW_CONFIRM,true,false,60,950)==UPGRADE_LATER);
    assert(upgrade_hit(EPD_OTA_PAUSED,UPGRADE_VIEW_MAIN,true,false,342,450)==UPGRADE_DOWNLOAD);
    assert(!upgrade_progress_due(5,10,4999) && !upgrade_progress_due(5,9,5000));
    assert(upgrade_progress_due(5,10,5000) && upgrade_progress_due(50,0,0));
    static uint8_t expected[MOGO_PIXELS/2];
    epd_ota_snapshot_t downloading={.state=EPD_OTA_DOWNLOADING,.progress_pct=20,
        .downloaded_bytes=800000,.total_bytes=4000000};
    memset(frame,255,sizeof(frame));
    upgrade_draw(&view,&downloading,&last,"0.1.1-beta.4","2026-12-27",true,true,UPGRADE_VIEW_MAIN,false);
    view.dirty=(mogo_rect_t){0};
    upgrade_progress_delta(&view,20,57,2280000,4000000);
    assert(view.dirty.y>=436 && view.dirty.y+view.dirty.h<=584);
    memcpy(expected,frame,sizeof(frame));
    downloading.progress_pct=57;
    downloading.downloaded_bytes=2280000;
    memset(frame,255,sizeof(frame));
    upgrade_draw(&view,&downloading,&last,"0.1.1-beta.4","2026-12-27",true,true,UPGRADE_VIEW_MAIN,false);
    assert(!memcmp(frame,expected,sizeof(frame)));
    const uint32_t t=1797868800u; // 00:00 in UTC+8
    assert((t+8*3600)%86400==0);
    uint32_t ms=UINT32_MAX-32000u;
    power_view_t v;
    power_history_sample(ms,0,70,false);
    power_history_view(&v,false,0,480);
    assert(!v.period[0].start && !history && v.level==70);
    graphs(&v);
    power_history_sample(ms,t-120,80,false);
    power_history_sample(ms+60000,t-60,76,false);
    power_history_sample(ms+61000,t-59,76,true);
    power_history_sample(ms+180000,t+60,81,true);
    power_history_sample(ms+181000,t+61,81,false);
    power_history_sample(ms+240000,t+120,79,false);
    power_history_view(&v,true,t+120,480);
    assert(v.count==7 && v.period[6].start==t && v.level==79);
    assert(v.period[5].used==4 && v.period[6].used==2 && v.period[6].gained==5 && v.used==6);
    assert(v.measured && !v.has_gap && !writes);
    graphs(&v);
    power_history_flush(ms+240000);
    assert(active==0 && writes==1 && !dirty && history->points[history->count-1].level==79);
    power_history_flush(ms+240000); assert(writes==1);
    power_history_break();
    power_history_sample(ms+260000,t+140,68,false);
    power_history_view(&v,false,t+140,480);
    assert(v.count==24 && v.period[0].start==t+140-86400 && v.has_gap && v.used==6);
    assert(v.period[23].gap_delta==-11);
    graphs(&v);
    power_history_sample(ms+261000,t+141,-1,false);
    power_history_view(&v,false,t+141,480); assert(v.level==-1);
    power_history_sample(ms+262000,t+142,67,false);
    power_history_sample(ms+263000,t+200,65,false);
    power_history_view(&v,false,t+200,480);
    assert(v.used==6 && v.period[23].gap_delta==-14);
    refuse=true;
    power_history_flush(ms+263000); assert(dirty && active==0 && history->sequence==1);
    refuse=false;
    power_history_flush(ms+264000); assert(!dirty && active==1 && history->sequence==2);
    restart();
    power_history_sample(0,t+210,62,false);
    power_history_view(&v,true,t+210,-300);
    assert(v.period[6].start==t-11*3600 && v.used==6 && v.period[6].gap_delta==-17);
    assert(active==1);
    restart();
    FILE *f=fopen(paths[1],"r+b"); assert(f);
    int first=fgetc(f); rewind(f); assert(fputc(first^1,f)>=0 && !fclose(f));
    power_history_sample(0,t+210,61,false);
    assert(active==0 && history->sequence==1);
    power_history_view(&v,false,t+210,480);
    assert(v.used==6 && v.period[23].gap_delta==-18);
    power_history_sample(1000,t-130,90,false);
    assert(history->count==1 && history->points[0].gap);
    power_history_sample(3600000,t+3470,70,false);
    assert(!dirty && active==1 && history->points[1].gap);
    power_history_sample(3601000,t+WEEK+4000,40,false);
    assert(history->count==1 && history->points[0].gap);
    for (unsigned i=1;i<=CAPACITY;i++)
        power_history_sample(3601000+i*1000,t+WEEK+4000+i,40,i%2);
    assert(history->count==CAPACITY && history->points[0].utc==t+WEEK+4001);
    restart();
    unsigned before=writes;
    power_history_sample(0,t+WEEK+10000,95,false);
    power_history_sample(60000,t+WEEK+10060,90,false);
    power_history_break();
    assert(writes==before && dirty && history->points[history->count-1].level==90);
    power_history_sample(180000,t+WEEK+10180,84,false);
    power_history_view(&v,false,t+WEEK+10180,480);
    assert(v.used==5 && v.period[23].gap_delta==-6 && writes==before);
    restart();
    overnight_history(t);
    power_diagnostic_t d={0};
    board_pm_stats_t start={.deep_sleep_ms=73000,.deep_returns=UINT32_MAX-5,.timer_wakes=211};
    board_pm_stats_t end={.deep_sleep_ms=253000,.deep_returns=4,.timer_wakes=9};
    power_record_sleep(&d,&start,&end);
    assert(d.sleep_s==180 && d.deep_returns==10 && d.timer_wakes==9);
    assert(ui_power_diagnostic_hit(36,274) && ui_power_diagnostic_hit(647,417));
    assert(!ui_power_diagnostic_hit(35,274) && !ui_power_diagnostic_hit(36,418));
    ui_power_selection_t s={false,23};
    assert(!ui_power_usage_tap(&s,35,220) && !ui_power_usage_tap(&s,341,220));
    assert(ui_power_usage_tap(&s,342,220) && s.week && s.selected==6);
    assert(!ui_power_usage_tap(&s,600,960));
    assert(ui_power_usage_tap(&s,118,510) && !s.selected);
    assert(!ui_power_usage_tap(&s,70,940));
    assert(ui_power_usage_tap(&s,600,940) && s.selected==1);
    assert(ui_power_usage_tap(&s,120,220) && !s.week && s.selected==23);
    assert(ui_power_usage_tap(&s,119,810) && !s.selected);
    assert(ui_power_usage_tap(&s,619,810) && s.selected==23);
    puts("PASS native battery history: local days, rolling hours, gaps, clock jumps, charge changes, dual slots and chart damage");
}
