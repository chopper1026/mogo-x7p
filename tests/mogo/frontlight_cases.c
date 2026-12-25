// SPDX-License-Identifier: GPL-3.0-only
/* Run the actual light service and native slider against a fake AW99703 and
 * busy LCD. No flash writes or display waits are allowed during preview. */
#include <assert.h>
#include <string.h>
#include "quick.h"
#include "frontlight_store.h"
typedef uint32_t rt_tick_t;
typedef int rt_device_t,rt_err_t;
#define RTM_EXPORT(name)
enum {RT_NULL=0,RT_EOK=0,RT_TICK_PER_SECOND=1000,RT_DEVICE_OFLAG_RDWR=1,
      RTGRAPHIC_CTRL_GET_BUSY,RTGRAPHIC_CTRL_GET_BRIGHTNESS,RTGRAPHIC_CTRL_SET_BRIGHTNESS};
static uint8_t output,recorded;
static frontlight_mode_t channel;
static unsigned saves,previews,transfers,stops;
static bool reject,blocked,cold,busy;
static rt_tick_t rt_tick_get(void) { return native_ms(); }
static int rt_tick_from_millisecond(int t) { return t; }
static int rt_device_find(const char *s) { return !strcmp(s,"lcdlight")?1:2; }
static int rt_device_open(int dev,int flags) { assert(dev==1 && flags==1); return 0; }
static int rt_device_close(int dev) { assert(dev==1); return 0; }
static int rt_device_read(int dev,int pos,uint8_t *v,int n) {
    assert(dev==1 && pos==0 && n==1); *v=output; return 1;
}
static int rt_device_write(int dev,int pos,uint8_t *v,int n) {
    assert(dev==1 && pos==0 && n==1); output=*v; previews++; return 1;
}
static int rt_device_control(int dev,int cmd,void *p) {
    assert(dev==(cmd>=FRONTLIGHT_CTRL_GET_MODE?1:2));
    switch(cmd) {
    case FRONTLIGHT_CTRL_GET_MODE: *(frontlight_mode_t *)p=channel; break;
    case FRONTLIGHT_CTRL_SET_MODE: channel=*(frontlight_mode_t *)p; break;
    case RTGRAPHIC_CTRL_GET_BUSY: *(bool *)p=busy; break;
    case RTGRAPHIC_CTRL_GET_BRIGHTNESS: *(uint8_t *)p=recorded; break;
    case RTGRAPHIC_CTRL_SET_BRIGHTNESS: recorded=*(uint8_t *)p; break;
    default: assert(0);
    }
    return 0;
}
#include "../../src/services/frontlight.c"
bool epd_panel_idle(void) { return !busy; }
bool board_power_pending(void) { return false; }
bool system_reset_blocks_apps(void) { return false; }
bool storage_changing(void) { return false; }
bool storage_release_requested(void) { return blocked; }
bool frontlight_store_load(void) { return true; }
void frontlight_store_get(frontlight_store_snapshot_t *s) {
    *s=(frontlight_store_snapshot_t){.status=FRONTLIGHT_STORE_READY,.percent=30,.revision=1,.load_revision=1};
}
bool frontlight_store_save(uint8_t v,frontlight_mode_t mode) {
    assert(output==v && mode==channel);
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

void frontlight_cases(uint32_t *clock) {
    frontlight_init();
    frontlight_process();
    assert(output==30 && !saves);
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
    light_drag_start(&drag,&m,Q_TEMPERATURE,50);
    assert(light_drag_process(&drag) && channel==FRONTLIGHT_COOL && strip.y==492 && saves==1);
    *clock+=110;
    frontlight_process();
    assert(channel==FRONTLIGHT_COOL && state.mode==FRONTLIGHT_MIXED);
    drag.x=400;
    assert(light_drag_process(&drag) && channel==FRONTLIGHT_MIXED && pixels[32*588+314]==255);
    drag.x=636;
    assert(light_drag_process(&drag) && channel==FRONTLIGHT_WARM && output==1);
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
    assert(light_drag_finish(&drag,true,&previous) && !output && saves==4);
    m.light=false; m.expanded=true;
    light_drag_start(&drag,&m,Q_BRIGHTNESS,342);
    assert(light_drag_process(&drag) && !output);
    assert(light_drag_finish(&drag,true,&previous) && previous==50 && !output && saves==4);
    cold=false;
}
