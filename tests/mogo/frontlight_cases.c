// SPDX-License-Identifier: GPL-3.0-only
/* Run the actual light service and native slider against a fake AW99703 and
 * busy LCD. No flash writes or display waits are allowed during preview. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "quick.h"
#include "frontlight_store.h"
typedef uint32_t rt_tick_t;
typedef int rt_device_t,rt_err_t;
#define RTM_EXPORT(name)
enum {RT_NULL=0,RT_EOK=0,RT_TICK_PER_SECOND=1000,RT_DEVICE_OFLAG_RDWR=1,
      RTGRAPHIC_CTRL_GET_BUSY,RTGRAPHIC_CTRL_GET_BRIGHTNESS,RTGRAPHIC_CTRL_SET_BRIGHTNESS};
void test_aw_init(void);
uint16_t test_aw_read(void);
unsigned test_aw_sample(uint16_t q8,frontlight_mode_t mode);
unsigned test_aw_output(uint8_t percent,frontlight_mode_t mode);
static unsigned current,level_changes;
static uint8_t output,recorded;
static frontlight_mode_t channel;
static unsigned saves,previews,transfers,stops;
static bool reject,blocked,cold,busy,owned,emergency,fail_sample;
static rt_tick_t rt_tick_get(void) { return native_ms(); }
static int rt_tick_from_millisecond(int t) { return t; }
static int rt_device_find(const char *s) { return !strcmp(s,"lcdlight")?1:2; }
static int rt_device_open(int dev,int flags) { assert(dev==1 && flags==1); if (owned) return -1; owned=true; return 0; }
static int rt_device_close(int dev) { assert(dev==1 && owned); owned=false; return 0; }
static int rt_device_write(int dev,int pos,uint8_t *v,int n) {
    assert(owned && dev==1 && pos==0 && n==1);
    unsigned next=test_aw_output(*v,channel);
    assert(*v>output ? next>=current : next<=current);
    level_changes+=next!=current;
    current=next;
    output=*v;
    previews++;
    return 1;
}
static int rt_device_control(int dev,int cmd,void *p) {
    assert(dev==(cmd>=FRONTLIGHT_CTRL_GET_MODE?1:2));
    switch(cmd) {
    case FRONTLIGHT_CTRL_GET_MODE: *(frontlight_mode_t *)p=channel; break;
    case FRONTLIGHT_CTRL_SET_MODE:
        channel=*(frontlight_mode_t *)p;
        current=test_aw_sample(test_aw_read(),channel);
        break;
    case FRONTLIGHT_CTRL_GET_Q8: assert(owned); *(uint16_t *)p=test_aw_read(); break;
    case FRONTLIGHT_CTRL_SET_Q8: {
        assert(owned);
        if (fail_sample) return -1;
        uint16_t old=test_aw_read(),q8=*(uint16_t *)p;
        unsigned next=test_aw_sample(q8,channel);
        assert(q8>old ? next>=current : next<=current);
        level_changes+=next!=current;
        current=next;
        output=frontlight_percent_from_q8(q8);
        previews++;
        break;
    }
    case RTGRAPHIC_CTRL_GET_BUSY: *(bool *)p=busy; break;
    case RTGRAPHIC_CTRL_GET_BRIGHTNESS: *(uint8_t *)p=recorded; break;
    case RTGRAPHIC_CTRL_SET_BRIGHTNESS: assert(!owned); recorded=*(uint8_t *)p; break;
    default: assert(0);
    }
    return 0;
}
#include "../../src/services/frontlight.c"
bool epd_panel_idle(void) { return !busy; }
bool board_power_pending(void) { return emergency; }
bool board_power_shutdown_low_battery(void) { return emergency; }
bool system_reset_blocks_apps(void) { return false; }
bool storage_changing(void) { return false; }
bool storage_release_requested(void) { return blocked; }
bool frontlight_store_load(void) { return true; }
void frontlight_store_get(frontlight_store_snapshot_t *s) {
    *s=(frontlight_store_snapshot_t){.status=FRONTLIGHT_STORE_READY,.percent=30,.revision=1,.load_revision=1};
}
bool frontlight_store_save(uint8_t v,frontlight_mode_t mode) {
    assert((output==v || (fade.active && fade.to==v)) && mode==channel);
    saves++;
    return !reject;
}
static uint8_t pixels[MOGO_PIXELS/2];
static mogo_rect_t strip;
unsigned test_slider_transfers(void) { return transfers; }
unsigned test_slider_stops(void) { return stops; }
mogo_rect_t test_slider_strip(void) { return strip; }
void test_slider_set_cold(bool value) { cold=value; }
uint8_t *native_slider_buffer(mogo_rect_t r) {
    assert(r.x>=0 && r.y>=0 && r.w>0 && r.h>0 && r.x+r.w<=WIDTH && r.y+r.h<=HEIGHT &&
           (size_t)r.w*(size_t)r.h<=sizeof pixels);
    strip=r;
    return pixels;
}
bool native_slider_send(mogo_rect_t r) {
    assert(r.y==strip.y);
    if (cold) return false;
    busy=true;
    transfers++;
    return true;
}
void native_slider_stop(void) { busy=false; stops++; }

static void advance_light(uint32_t *clock,unsigned count) {
    while (count--) {
        uint8_t prev=output;
        *clock+=fade_delay_ms(fade.step);
        assert(fade.active && owned);
        bool up=fade.to*FRONTLIGHT_Q8_ONE>fade.last_q8;
        unsigned next=fade_step();
        assert(next==(fade.active ? fade_delay_ms(fade.step) : 0));
        assert(up ? output>=prev && output-prev<=4 : output<=prev && prev-output<=4);
        if (fade.active) assert(rt_device_open(1,1)!=RT_EOK); /* LCD restore blocked */
    }
}
static void finish_light(uint32_t *clock) {
    for (unsigned n=0;fade.active;n++) { assert(n<FADE_STEPS); advance_light(clock,1); }
    *clock+=100;
    frontlight_process();
    assert(!fade.active && !owned);
}
void frontlight_cases(uint32_t *clock) {
    test_aw_init();
    for (unsigned a=0;a<=100;a++) for (unsigned b=0;b<=100;b++) {
        uint16_t from=a*256,last=from;
        for (unsigned n=0;n<=FADE_STEPS;n++) {
            uint16_t q=fade_sample(from,b,n);
            assert(a<=b ? q>=last && q<=b*256 : q<=last && q>=b*256);
            if (n && n<FADE_STEPS && (a||b)) assert(q>=128);
            last=q;
        }
        assert(last==b*256);
    }
    frontlight_init();
    frontlight_process();
    assert(!output && state.output_pending && state.desired_percent==30);
    *clock+=900; /* A blocked UI cannot consume steps before dispatch. */
    advance_light(clock,16);
    assert(output==17 && !recorded);
    finish_light(clock);
    assert(output==30 && recorded==30 && !saves && level_changes>=20);
    quick_status_t m={.layout=QUICK_DEFAULT,.frontlight=true,.light=true,.mode_available=true,.shown_height=620};
    light_drag_t drag={0};
    uint8_t previous=30;
    light_drag_start(&drag,&m,Q_BRIGHTNESS,48);
    drag.x=120;
    drag.x=342;
    unsigned before=previews;
    assert(light_drag_process(&drag) && output==50 && previews==before+1 && !saves);
    assert(recorded==30 && state.output_pending);
    assert(transfers==1 && strip.y==392 && pixels[32*588+280]==255 && pixels[32*588+320]==0);
    *clock+=10;
    drag.x=636;
    assert(light_drag_process(&drag) && output==100 && transfers==1 && !saves);
    *clock+=12;
    assert(light_drag_process(&drag) && transfers==2 && pixels[32*588+320]==255);
    *clock+=22;
    assert(light_drag_process(&drag) && transfers==2 && previews==before+2);
    drag.x=48;
    assert(light_drag_finish(&drag,true,&previous) && previous==1 && output==1 && saves==1 && stops==1);
    assert(light_drag_finish(&drag,true,&previous) && saves==1);
    *clock+=100;
    frontlight_process();
    assert(recorded==1 && !state.output_pending);
    unsigned tone_transfers=transfers;
    light_drag_start(&drag,&m,Q_TEMPERATURE,50);
    assert(light_drag_process(&drag) && channel==FRONTLIGHT_COOL && transfers==tone_transfers && saves==1);
    *clock+=110;
    frontlight_process();
    assert(channel==FRONTLIGHT_COOL && state.mode==FRONTLIGHT_MIXED);
    drag.x=243;
    assert(light_drag_process(&drag) && channel==FRONTLIGHT_COOL && transfers==tone_transfers);
    drag.x=244;
    assert(light_drag_process(&drag) && channel==FRONTLIGHT_MIXED && transfers==tone_transfers);
    drag.x=439;
    assert(light_drag_process(&drag) && channel==FRONTLIGHT_MIXED && transfers==tone_transfers);
    drag.x=440;
    assert(light_drag_process(&drag) && channel==FRONTLIGHT_WARM && output==1 && transfers==tone_transfers);
    assert(light_drag_finish(&drag,false,&previous) && channel==FRONTLIGHT_MIXED && saves==1);
    light_drag_start(&drag,&m,Q_TEMPERATURE,636);
    assert(light_drag_process(&drag) && light_drag_finish(&drag,true,&previous));
    assert(channel==FRONTLIGHT_WARM && saves==2);
    light_drag_start(&drag,&m,Q_TEMPERATURE,48);
    assert(light_drag_process(&drag) && channel==FRONTLIGHT_COOL);
    reject=true;
    assert(!light_drag_finish(&drag,true,&previous) && channel==FRONTLIGHT_WARM && saves==3);
    reject=false;
    cold=true;
    light_drag_start(&drag,NULL,Q_BRIGHTNESS,642);
    assert(light_drag_process(&drag) && output==100 && !busy && strip.y==316);
    assert(drag.fallback);
    *clock+=23;
    drag.x=342;
    assert(light_drag_process(&drag) && output==50 && !busy);
    blocked=true;
    assert(!light_drag_finish(&drag,true,&previous) && output==1 && saves==3);
    blocked=false;
    light_drag_start(&drag,NULL,Q_BRIGHTNESS,42);
    assert(light_drag_finish(&drag,true,&previous) && saves==4);
    finish_light(clock);
    assert(!output);
    m.light=false; m.expanded=true;
    light_drag_start(&drag,&m,Q_BRIGHTNESS,342);
    assert(light_drag_process(&drag) && !output);
    assert(light_drag_finish(&drag,true,&previous) && previous==50 && !output && saves==4);
    cold=false;

    *clock=UINT32_MAX-90;
    assert(frontlight_commit(80) && state.committed_percent==80 && saves==5);
    busy=true;
    advance_light(clock,16);
    uint16_t reversal=test_aw_read();
    assert(output==44 && reversal%256 && frontlight_commit(0) && state.committed_percent==0);
    assert(fade.from_q8==reversal);
    advance_light(clock,16);
    assert(output==20 && frontlight_commit(80));
    advance_light(clock,16);
    assert(output==53);
    finish_light(clock);
    assert(output==80 && state.output_pending && saves==7);
    busy=false;
    frontlight_set_locked(true);
    assert(fade.active && state.desired_percent==0 && output==80);
    advance_light(clock,16);
    assert(output==36);
    frontlight_set_suspended(true);
    assert(fade.active && output==36);
    finish_light(clock);
    assert(!output && !recorded);
    frontlight_set_suspended(false);
    assert(!fade.active && !output);
    frontlight_set_locked(false);
    advance_light(clock,16);
    assert(output==44);
    finish_light(clock);
    assert(frontlight_preview(24) && output==24);
    assert(frontlight_preview(0) && fade.active && output==24);
    finish_light(clock);
    assert(!output && frontlight_preview(60) && fade.active);
    advance_light(clock,16);
    assert(output==33);
    frontlight_cancel_preview();
    finish_light(clock);
    assert(output==80 && recorded==80 && saves==7);
    reject=true;
    assert(!frontlight_commit(0) && !fade_step() && output==80);
    reject=false;
    frontlight_set_suspended(true);
    advance_light(clock,8);
    assert(output==63);
    frontlight_set_suspended(false);
    finish_light(clock);
    frontlight_set_locked(true);
    finish_light(clock);
    frontlight_wake();
    finish_light(clock);
    assert(output==80 && light_window);
    *clock+=3001;
    frontlight_process();
    assert(fade.active && !light_window);
    finish_light(clock);
    frontlight_wake();
    advance_light(clock,16);
    assert(output==44);
    frontlight_set_locked(false);
    finish_light(clock);
    assert(output==80);
    emergency=true;
    frontlight_set_suspended(true);
    assert(!fade.active && !output && !owned);
    emergency=false;
    threaded=false; /* UI fallback must also keep the steps. */
    frontlight_set_suspended(false);
    uint32_t started=*clock;
    for (unsigned n=0;n<FADE_STEPS;n++) {
        uint32_t delay=frontlight_next_delay(1000);
        assert(n ? (delay==9 || delay==10) : delay==0);
        *clock+=delay;
        frontlight_process();
        if (n==15) assert(output==44);
    }
    assert(*clock-started==300);
    assert(!owned && output==80 && !fade.active);
    threaded=true;
    assert(frontlight_preview(0));
    advance_light(clock,4);
    assert(frontlight_preview(56) && !fade.active && test_aw_read()==56*256);
    frontlight_cancel_preview();
    assert(output==80 && frontlight_preview(0));
    fail_sample=true;
    assert(!fade_step() && !fade.active);
    fail_sample=false;
    *clock+=100;
    frontlight_process();
    assert(fade.active && fade.from_q8==80*256);
    frontlight_cancel_preview();
    assert(output==80 && !owned);
    for (unsigned mode=0;mode<FRONTLIGHT_MODE_COUNT;mode++) {
        assert(frontlight_set_mode((frontlight_mode_t)mode));
        level_changes=0;
        assert(frontlight_commit(0));
        started=*clock;
        advance_light(clock,FADE_STEPS);
        assert(!fade.active && *clock-started==300);
        finish_light(clock);
        assert(!current && level_changes>=30);
        level_changes=0;
        assert(frontlight_commit(80));
        started=*clock;
        advance_light(clock,FADE_STEPS);
        assert(!fade.active && *clock-started==300);
        finish_light(clock);
        assert(level_changes>=30 && current==(mode==FRONTLIGHT_MIXED?339u:627u));
    }
    puts("PASS AW99703: 30+ distinct current transitions per 80% toggle in all three modes");
    puts("PASS light: delayed dispatch, UI fallback, SDK exclusion, lock, wake, suspend, slider and reversal");
}
