// SPDX-License-Identifier: GPL-3.0-only
/* Replay debounced board callbacks through the production input queue and UI poll. */
#include <assert.h>
#include <string.h>
#include "mogo_native.h"
#include "app/reader_input.h"
#include "../../src/boards/controls/buttons.h"
typedef int rt_err_t,rt_base_t;
typedef size_t rt_size_t;
typedef void *rt_device_t;
#define RT_NULL NULL
enum { RT_EOK,RT_DEVICE_FLAG_RDONLY,RT_IPC_FLAG_FIFO,RT_IPC_CMD_RESET,
       TOUCH_EVENT_DOWN,TOUCH_EVENT_MOVE,TOUCH_EVENT_UP };
struct touch_message { unsigned x,y,event; };
struct rt_messagequeue { rc_press_t event[8]; unsigned entry; };
static rt_device_t rt_device_find(const char *name) { return (void *)name; }
static int rt_device_open(void *p,int flag) { assert(p && flag==RT_DEVICE_FLAG_RDONLY); return 0; }
static struct touch_message sample;
static bool available;
static rt_err_t (*notify_touch)(void *,size_t);
static int rt_device_set_rx_indicate(void *p,rt_err_t (*cb)(void *,size_t)) {
    notify_touch=cb;
    sample=(struct touch_message){0,0,TOUCH_EVENT_UP};
    available=true;
    return cb(p,1);
}
static int rt_device_read(void *p,int pos,void *buf,int n) {
    assert(p && !pos && buf && n==1);
    if (!available) return 0;
    available=false;
    memcpy(buf,&sample,sizeof sample);
    return 1;
}
static int rt_mq_init(struct rt_messagequeue *q,const char *name,void *buf,size_t bytes,size_t cap,int flag) {
    assert(q && name && buf && bytes==sizeof(rc_press_t) && cap>=8*bytes && flag==RT_IPC_FLAG_FIFO);
    return 0;
}
static void rt_mq_control(struct rt_messagequeue *q,int mode,void *ctx) {
    assert(mode==RT_IPC_CMD_RESET && !ctx); q->entry=0;
}
static int rt_mq_send(struct rt_messagequeue *q,void *p,size_t bytes) {
    assert(bytes==sizeof(rc_press_t) && q->entry<8);
    memcpy(q->event+q->entry++,p,bytes);
    return RT_EOK;
}
static int rt_mq_recv(struct rt_messagequeue *q,void *p,size_t bytes,int timeout) {
    assert(!timeout && bytes==sizeof(rc_press_t));
    if (!q->entry) return -1;
    memcpy(p,q->event,bytes);
    memmove(q->event,q->event+1,--q->entry*bytes);
    return 0;
}
static rt_base_t rt_hw_interrupt_disable(void) { return 1; }
static void rt_hw_interrupt_enable(rt_base_t value) { assert(value==1); }
static unsigned calls,last_gesture;
static int last_key;
static bool waking;
static buttons_callback_t keys_cb;
void buttons_init(buttons_callback_t cb) { keys_cb=cb; }
bool buttons_ready(void) { return keys_cb!=NULL; }
bool buttons_pressed(void) { return false; }
void epd_power_notify(void) {}
void epd_power_activity(void) {}
static unsigned wake_requests;
bool epd_power_transitioning(void) { return waking; }
void native_power_confirm_wake(void) { assert(waking); wake_requests++; }
static touch_scope_t mocked;
static bool use_mock,forward,inject_up;
static void emit_touch(int x,int y,unsigned event) {
    assert(!available);
    available=true;
    sample=(struct touch_message){(unsigned)x,(unsigned)y,event};
    assert(notify_touch((void *)"touch",1)==RT_EOK);
}
static unsigned touch_log[5],tab_calls;
static int swipe_count;
bool native_replay_settings_swipe(point_t a,point_t b) {
    int dx=b.x-a.x,dy=b.y-a.y;
    if (dx<0) dx=-dx;
    if (dy<0) dy=-dy;
    if (dx<=65 || dx<=dy) return false;
    assert(mocked.tab==3 && !mocked.capture && !mocked.blocked);
    swipe_count+=b.x<a.x?1:-1;
    return true;
}
static int tab_choice;
touch_scope_t native_touch_scope(void) { return use_mock?mocked:home_touch_scope(); }
void native_select_tab(int tab) { tab_choice=tab; tab_calls++; }
void native_touch(touch_event_t event,point_t p) {
    touch_log[event]++;
    if (inject_up && event==N_DOWN) emit_touch(0,0,TOUCH_EVENT_UP);
    if (forward) home_touch(event,p);
}
static uint32_t key_at;
void native_key(int key,unsigned gesture,uint32_t released) { key_at=released; calls++; last_key=key; last_gesture=gesture; }
#include "../../src/ui/native/input.c"

static void release_key(uint32_t *clock,buttons_key_t key,unsigned duration) {
    keys_cb(key,true);
    *clock+=duration;
    keys_cb(key,false);
}
void inject_reader_key(uint32_t *clock) { release_key(clock,BUTTONS_KEY3,40); }
void input_driver_regression(uint32_t *clock) {
    assert(home_reader_active() && home_reader_hold(2) && !home_reader_hold(3));
    assert(native_input_init());
    assert(!available && head-tail==1 && fifo[tail%SAMPLES].x==LIFT);
    native_input_clear();
    /* KEY3 has hold unbound: fires RC_SINGLE immediately on press-down. */
    keys_cb(BUTTONS_KEY3,true);
    assert(native_input_pending() && native_input_delay(250)==1);
    native_poll();
    assert(calls==1 && last_key==3 && last_gesture==RC_SINGLE && !native_input_pending());
    *clock+=140; keys_cb(BUTTONS_KEY3,false); native_poll();
    assert(calls==1);
    /* KEY3 pressed and released before UI polls still delivers RC_SINGLE once. */
    release_key(clock,BUTTONS_KEY3,600);
    assert(native_input_pending() && native_input_delay(250)==1);
    native_poll();
    assert(calls==2 && last_key==3 && last_gesture==RC_SINGLE && !native_input_pending());
    /* KEY2 has hold bound: waits for release or 500 ms hold threshold, no double-click delay. */
    keys_cb(BUTTONS_KEY2,true);
    assert(native_input_pending() && native_input_delay(250)==250);
    *clock+=480; assert(native_input_delay(250)==20);
    *clock+=19; native_poll(); assert(calls==2);
    *clock+=1; native_poll(); assert(calls==3 && last_key==2 && last_gesture==RC_HOLD);
    *clock+=100; keys_cb(BUTTONS_KEY2,false); native_poll(); assert(calls==3);
    release_key(clock,BUTTONS_KEY2,50); native_poll();
    assert(calls==4 && last_key==2 && last_gesture==RC_SINGLE && !native_input_pending());
    release_key(clock,BUTTONS_KEY2,501); native_poll();
    assert(calls==5 && last_key==2 && last_gesture==RC_HOLD);
    /* Two queued releases dispatch back-to-back with delay==1. */
    release_key(clock,BUTTONS_KEY2,50); release_key(clock,BUTTONS_KEY3,50);
    native_poll(); assert(calls==6 && last_key==2 && native_input_delay(250)==1);
    native_poll(); assert(calls==7 && last_key==3 && !native_input_pending());
    release_key(clock,BUTTONS_KEY1,2999); native_poll(); assert(calls==8 && last_gesture==RC_SINGLE);
    release_key(clock,BUTTONS_KEY1,3000); native_poll(); assert(calls==9 && last_gesture==RC_HOLD);
    native_input_lock(true);
    for (int phase=0;phase<2;++phase) {
        waking=phase!=0;
        release_key(clock,BUTTONS_KEY2,490);
        release_key(clock,BUTTONS_KEY3,3100);
        emit_touch(314,880,TOUCH_EVENT_DOWN);
        emit_touch(314,380,TOUCH_EVENT_MOVE);
        emit_touch(0,0,TOUCH_EVENT_UP);
        native_poll();
        assert(!wake_requests && calls==9 && !native_input_pending());
        assert(!touch_log[N_DOWN] && !touch_log[N_MOVE] && !touch_log[N_UP]);
    }
    keys_cb(BUTTONS_KEY1,true);
    assert(wake_requests==1 && !native_input_pending());
    waking=false;
    native_input_lock(false);
    *clock+=3100;
    native_poll();
    keys_cb(BUTTONS_KEY1,false);
    native_poll();
    assert(calls==9 && wake_requests==1 && !native_input_pending());
    /* The next distinct press must be delivered normally. */
    release_key(clock,BUTTONS_KEY1,60); *clock+=240; native_poll();
    assert(*clock-key_at==240);
    assert(calls==10 && last_key==1 && last_gesture==RC_SINGLE);
    release_key(clock,BUTTONS_KEY2,40);
    native_input_clear(); *clock+=500; native_poll();
    assert(calls==10 && !native_input_pending());
}

void touch_sample(int x,int y) { emit_touch(x,y,TOUCH_EVENT_DOWN); }
void touch_lift(void) { emit_touch(0,0,TOUCH_EVENT_UP); }
void touch_step(int x,int y) { emit_touch(x,y,TOUCH_EVENT_MOVE); }
void touch_tap(int x,int y) { touch_sample(x,y); touch_lift(); }
void touch_bridge(bool on) {
    forward=on;
    use_mock=false;
    native_input_clear();
    native_input_frame(true,true);
}
static void reset_touch(uint32_t *clock) {
    use_mock=true;
    mocked=(touch_scope_t){.layer=1,.tab=-1};
    native_input_clear();
    native_input_frame(true,true);
    memset(touch_log,0,sizeof touch_log);
    tab_calls=0;
    (*clock)++;
}
/* Reproduce the six observed down / frame return / poll / lift timings.
 * Use synthetic tile centers, never the user's touch coordinates. */
static void tab_crossing_regression(uint32_t *clock) {
    static const struct { int from,to; unsigned before,poll,after; } cases[]={
        {0,1,80,9,43}, {1,0,91,9,36}, {1,2,65,10,53},
        {3,2,17,10,110}, {1,0,38,9,61}, {1,0,18,10,80}
    };
    uint32_t saved=*clock;
    for (unsigned i=0;i<sizeof cases/sizeof cases[0];i++) {
        *clock=i?1000:UINT32_MAX-30;
        reset_touch(clock);
        mocked.tab=(cases[i].from+1)%4;
        native_input_frame(true,true);
        ++*clock;
        int x=85+171*cases[i].to;
        touch_sample(x,1160);
        *clock+=cases[i].before;
        mocked.tab=cases[i].from;
        native_input_frame(true,true);
        *clock+=cases[i].poll;
        native_poll();
        assert(!tab_calls && !touch_log[N_DOWN]);
        touch_step(x+1,1161); native_poll();
        assert(!tab_calls && !touch_log[N_MOVE]);
        *clock+=cases[i].after-cases[i].poll;
        touch_lift(); native_poll(); native_poll();
        assert(tab_calls==1 && tab_choice==cases[i].to && !touch_log[N_UP]);
        assert(!native_input_pending());
    }
    enum { OUTSIDE,DRAG,BAD_POINT,HOLD,SESSION,OVERLAY,FAILURE,RESET,NEWER,OVERFLOW,
           LONG_LIFT,SHORT_LIFT,SAME_FRAME };
    for (int mode=OUTSIDE;mode<=SAME_FRAME;mode++) {
        reset_touch(clock);
        mocked.tab=1;
        native_input_frame(true,true);
        ++*clock;
        touch_sample(85,1160);
        *clock+=50;
        native_input_frame(true,true);
        native_poll();
        assert(native_input_pending() && !tab_calls && native_input_delay(250)==25);
        switch (mode) {
        case OUTSIDE: touch_step(90,1040); native_poll(); touch_step(85,1160); break;
        case DRAG: touch_step(110,1160); touch_step(85,1160); break;
        case BAD_POINT: touch_step(WIDTH,1160); native_poll(); break;
        case HOLD: *clock+=450; native_poll(); assert(!native_input_pending()); break;
        case SESSION: mocked.session++; native_input_frame(true,false); break;
        case OVERLAY:
            mocked.tab=-1; native_input_frame(true,false);
            mocked.tab=1; native_input_frame(true,false); break;
        case FAILURE: native_input_frame(false,true); native_input_frame(true,true); break;
        case RESET: native_input_clear(); break;
        case NEWER: touch_lift(); touch_sample(420,1160); break;
        case OVERFLOW: for (int i=0;i<513;i++) touch_step(86,1160); native_poll(); break;
        case LONG_LIFT: *clock+=450; break;
        case SHORT_LIFT: *clock+=449; break;
        case SAME_FRAME: native_input_frame(true,true); break;
        }
        touch_lift();
        if (mode==SHORT_LIFT) *clock+=300; /* sample age, not dispatch age */
        native_poll(); native_poll();
        if (mode==NEWER) assert(tab_calls==1 && tab_choice==2);
        else if (mode==SHORT_LIFT || mode==SAME_FRAME) assert(tab_calls==1 && tab_choice==0);
        else assert(!tab_calls);
        assert(!touch_log[N_DOWN] && !touch_log[N_UP] && !native_input_pending());
        unsigned count=tab_calls;
        ++*clock; touch_tap(600,1160); native_poll();
        assert(tab_calls==count+1 && tab_choice==3);
    }
    /* No rescue for a press starting in content, even if it ends on a tab. */
    reset_touch(clock);
    mocked.tab=0; native_input_frame(true,true); ++*clock;
    touch_sample(420,1095); ++*clock; native_input_frame(true,true); native_poll();
    touch_step(420,1100); touch_lift(); native_poll();
    assert(!tab_calls && !touch_log[N_DOWN] && !native_input_pending());
    *clock=saved;
}
static void settings_crossing_regression(uint32_t *clock) {
    uint32_t saved=*clock;
    enum { ACROSS,QUEUED,TAP,VERTICAL,SHORT_MOVE,HEADER,NAV,EXPIRED,HELD,FAULT,
           SESSION,OVERLAY,FAILURE,NEWER,CLEAR,ENTRY,REPEAT_FRAME,OVERFLOW };
    for (int mode=ACROSS;mode<=OVERFLOW;mode++) {
        *clock=mode==ACROSS?UINT32_MAX-4:10000;
        reset_touch(clock);
        swipe_count=0;
        mocked.tab=mode==ENTRY?0:3;
        native_input_frame(true,true);
        ++*clock;
        touch_sample(330,mode==HEADER?20:448);
        if (mode==QUEUED || mode==EXPIRED) {
            *clock+=100;
            touch_step(460,448); touch_lift();
            *clock+=mode==QUEUED?300:301;
        } else *clock+=6;
        mocked.tab=3; mocked.detail=1;
        native_input_frame(true,false);
        if (mode==QUEUED || mode==EXPIRED) {
            native_poll();
            assert(swipe_count==(mode==QUEUED?-1:0));
        } else {
            *clock+=10;
            native_poll();
            if (mode==ACROSS) assert(native_input_pending() && native_input_delay(250)==25);
            switch (mode) {
            case TAP: break;
            case VERTICAL: touch_step(110,690); break;
            case SHORT_MOVE: touch_step(265,448); break;
            case NAV: touch_step(210,1140); touch_step(110,448); break;
            case HELD: touch_step(110,448); *clock+=484; break;
            case FAULT: touch_step(WIDTH,440); touch_step(110,448); break;
            case SESSION: mocked.session++; native_input_frame(true,false); break;
            case OVERLAY: mocked.tab=-1; native_input_frame(true,false); break;
            case FAILURE: native_input_frame(false,false); break;
            case CLEAR: native_input_clear(); break;
            case REPEAT_FRAME: native_input_frame(true,true); break;
            case OVERFLOW: for (int i=0;i<520;i++) touch_step(110,448); break;
            default: touch_step(110,448); break;
            }
            if (mode==ACROSS) { native_poll(); *clock+=146; }
            touch_lift();
            if (mode==NEWER) touch_tap(90,1160);
            native_poll(); native_poll();
            assert(swipe_count==(mode==ACROSS?1:0));
            if (mode==NEWER) assert(tab_calls==1 && tab_choice==0);
        }
        assert(!touch_log[N_DOWN] && !touch_log[N_MOVE] && !touch_log[N_UP]);
        native_input_frame(true,true);
        ++*clock; touch_tap(200,350); native_poll();
        assert(touch_log[N_DOWN]==1 && touch_log[N_UP]==1 && !native_input_pending());
    }
    *clock=saved;
}
void replay_driver_regression(uint32_t *clock) {
    reset_touch(clock);
    assert(!native_background_busy());
    touch_sample(310,310);
    assert(native_background_busy());
    native_poll();
    assert(!native_input_pending() && native_background_busy());
    touch_lift();
    assert(native_background_busy());
    native_poll();
    assert(!native_background_busy());
    tab_crossing_regression(clock);
    settings_crossing_regression(clock);
    // Aged batches spend one ordinary contact, with inclusive limits.
    for (unsigned lag=100;lag<=301;lag+=lag==100?1:lag==101?199:1) {
        reset_touch(clock);
        touch_tap(280,420); touch_tap(300,420); *clock+=lag;
        assert(native_input_delay(250)==1);
        native_poll(); native_poll();
        unsigned want=lag<=100?2:lag<=300?1:0;
        assert(touch_log[N_DOWN]==want && touch_log[N_UP]==want && !native_input_pending());
    }
    reset_touch(clock);
    touch_sample(280,420); *clock+=301; native_poll();
    touch_step(301,421); touch_lift(); native_poll();
    assert(!touch_log[N_DOWN] && !touch_log[N_UP]);
    reset_touch(clock);
    touch_sample(300,510); native_poll();
    *clock+=499; touch_lift(); touch_tap(300,510); *clock+=310;
    native_poll(); native_poll();
    assert(touch_log[N_UP]==1 && !touch_log[N_HOLD]);
    reset_touch(clock);
    touch_sample(300,510); native_poll();
    *clock+=500; touch_lift(); *clock+=310; native_poll();
    assert(touch_log[N_CANCEL]==1 && !touch_log[N_UP] && !touch_log[N_HOLD]);
    reset_touch(clock);
    touch_sample(300,510); native_poll();
    *clock+=500; native_poll(); native_poll(); touch_lift(); native_poll();
    assert(touch_log[N_HOLD]==1 && touch_log[N_UP]==1);
    reset_touch(clock);
    touch_sample(300,510); native_poll();
    mocked.capture=true;
    *clock+=500; touch_step(600,510); touch_step(300,510); touch_lift();
    *clock+=320; native_input_frame(true,false); native_poll();
    assert(touch_log[N_MOVE]==2 && touch_log[N_UP]==1 && !touch_log[N_HOLD]);
    // The opening contact may continue after a confirmed quick panel without replaying a queued tap.
    reset_touch(clock);
    touch_sample(300,8); touch_step(300,110); native_poll();
    mocked.layer=2;
    touch_step(300,120); touch_lift(); touch_tap(300,156);
    native_input_continue_pull();
    native_poll(); native_poll();
    assert(touch_log[N_MOVE]==2 && touch_log[N_UP]==1 && !touch_log[N_CANCEL] && touch_log[N_DOWN]==1);
    // A synchronous callback can append a new frame. Keep it for the next poll.
    reset_touch(clock);
    inject_up=true; touch_sample(300,510); native_poll(); inject_up=false;
    assert(contact && !touch_log[N_UP]); native_poll();
    assert(!contact && touch_log[N_UP]==1);
    reset_touch(clock);
    touch_sample(280,420); native_poll();
    mocked.detail=2; native_input_frame(true,false);
    (*clock)++; touch_step(380,420); touch_lift(); native_poll();
    assert(touch_log[N_CANCEL]==1 && !touch_log[N_UP]);
    touch_tap(290,420); native_poll(); assert(touch_log[N_UP]==1);
    // A completed frame rejects downs through the cutoff, even on the same page.
    reset_touch(clock);
    touch_tap(310,310); native_input_frame(true,true); native_poll();
    touch_tap(310,310); native_poll(); assert(!touch_log[N_DOWN]);
    (*clock)++; touch_tap(310,310); native_poll(); assert(touch_log[N_UP]==1);
    native_input_frame(false,true); (*clock)++; touch_tap(290,320); native_poll();
    native_input_frame(true,true); assert(touch_log[N_UP]==1);
    mocked.blocked=true; (*clock)++; touch_sample(314,430); native_poll();
    mocked.blocked=false; native_input_frame(true,false);
    (*clock)++; touch_step(350,420); touch_lift(); native_poll();
    assert(touch_log[N_UP]==1);
    reset_touch(clock);
    mocked.keys_top=560; mocked.layout=3; native_input_frame(true,false); (*clock)++;
    touch_tap(270,270); touch_tap(352,700); touch_tap(290,790); touch_tap(270,270);
    *clock+=200;
    for (int i=0;i<4;i++) native_poll();
    assert(touch_log[N_UP]==3);
    touch_tap(390,710); mocked.layout++; native_input_frame(true,false); native_poll();
    assert(touch_log[N_UP]==3);
    (*clock)++;
    for (unsigned i=0;i<12;i++) touch_tap(390,750);
    for (unsigned i=0;i<12;i++) {
        *clock+=16;
        native_poll();
        native_input_frame(true,false);
    }
    assert(touch_log[N_UP]==15);
    touch_tap(390,750); mocked.password_visible=true;
    native_input_frame(true,false); native_poll();
    assert(touch_log[N_UP]==15);
    reset_touch(clock);
    mocked.tab=1; native_input_frame(true,true); (*clock)++;
    touch_tap(22,1160); touch_tap(600,1160); touch_tap(420,1160);
    *clock+=1500; mocked.tab=3; native_input_frame(true,true); native_poll();
    assert(tab_calls==1 && tab_choice==2 && !touch_log[N_DOWN]);
    (*clock)++; touch_tap(20,1160); touch_tap(600,1160); native_poll();
    assert(tab_calls==1);
    touch_tap(20,1160); *clock+=1501; native_poll(); assert(tab_calls==1);
    touch_sample(20,1160); touch_step(190,1160); touch_step(20,1160); touch_lift(); native_poll();
    assert(tab_calls==1);
    touch_tap(20,1160); touch_tap(400,505); *clock+=334; native_poll();
    assert(tab_calls==1 && !touch_log[N_DOWN]);
    touch_tap(20,1160); mocked.session++; native_input_frame(true,false); native_poll();
    assert(tab_calls==1);
    (*clock)++;
    touch_tap(20,1160); mocked.tab=-1; native_input_frame(true,false); (*clock)++;
    mocked.tab=3; native_input_frame(true,true); native_poll(); assert(tab_calls==1);
    reset_touch(clock);
    touch_sample(120,110); native_poll();
    for (int i=0;i<513;i++) touch_step(i%300,100);
    native_poll(); assert(touch_log[N_CANCEL]==1 && !touch_log[N_UP]);
    (*clock)++; touch_step(212,110); touch_lift(); native_poll();
    assert(touch_log[N_DOWN]==1 && !touch_log[N_UP]);
    touch_tap(120,110); native_poll(); assert(touch_log[N_UP]==1);
    touch_sample(120,111); touch_step(WIDTH,500); touch_step(121,112); touch_lift();
    native_poll(); assert(touch_log[N_CANCEL]==2 && touch_log[N_UP]==1);
    uint32_t saved=*clock;
    reset_touch(clock);
    *clock+=0x80000001u;
    touch_tap(222,333); native_poll();
    assert(touch_log[N_UP]==1);
    mocked.tab=0; native_input_frame(true,true);
    *clock+=0x80000001u;
    touch_tap(600,1160); native_poll();
    assert(tab_calls==1 && tab_choice==3);
    *clock=UINT32_MAX-100;
    reset_touch(clock);
    touch_tap(222,333); *clock+=300; native_poll();
    assert(touch_log[N_UP]==1);
    *clock=saved;
    touch_bridge(false);
}
