// SPDX-License-Identifier: GPL-3.0-only
#include <stdio.h>
#include "reader_input_driver.c"
#include "../../src/ui/native/touch_trace.c"

static uint32_t tick;
uint32_t native_ms(void) { return tick; }
static bool reading;
bool home_reader_active(void) { return reading; }
bool home_reader_hold(int key) { (void)key; return false; }
void home_touch(touch_event_t e,point_t p) { (void)e; (void)p; }
touch_scope_t home_touch_scope(void) { return mocked; }
int home_turn_intent(point_t a,point_t b,bool moved) {
    (void)b;
    return reading && !moved ? (a.x>300?1:-1) : 0;
}
bool home_replay_turn(int dir) { return reading && dir==1; }

#ifdef MOGO_READER_TOUCH_TRACE
static void body_down(int x) {
    touch_trace_irq();
    touch_trace_report(1,x,620,NULL);
    touch_sample(x,620);
}
static void body_up(void) {
    touch_trace_report(0,0,0,NULL);
    touch_lift();
}
static void reader_frame(uint32_t began) {
    native_input_frame(true,true);
    native_turn_window(1,began,tick,TURN_BATCH);
    tick+=8;
    native_poll();
}
static void complete_turn(int replay,int ok) {
    assert(reader_touch==serial);
    turn_begin(1,replay,1);
    turn_target(1,0);
    tab_mark(TT_PAINT); turn_mark(TT_BODY); turn_mark(TT_CONTENT);
    turn_mark(TT_PAPER); turn_submit(1,0,10);
    tab_mark(TT_SUBMIT); tab_mark(TT_PACK); tab_mark(TT_SEND);
    tab_mark(TT_COPY); tab_mark(TT_COPIED); tab_mark(TT_BUILD);
    tab_mark(TT_BUILT); tab_mark(TT_SCAN);
    tick+=400;
    tab_stats(32,36,0,400,tick,0,0);
    tab_finish(-1,ok);
    touch_trace_flush();
}
static void reader_cases(void) {
    reading=true;
    body_up(); /* terminate the preceding deliberately incomplete contact */
    reset_touch(&tick);
    touch_trace_flush();
    puts("READER CASES");
    tick=UINT32_MAX-80;
    reset_touch(&tick);
    uint32_t began=tick;
    tick+=40; body_down(510); tick+=50;
    reader_frame(began);
    assert(!touch_log[N_DOWN] && !reader_touch);
    tick+=62; body_up(); native_poll();
    assert(!touch_log[N_UP] && reader_touch==serial);
    complete_turn(1,1);

    /* Identical 120 ms contact, this time fully inside the window. */
    began=++tick;
    tick+=40; body_down(510); tick+=120; body_up(); tick+=10;
    reader_frame(began);
    assert(!touch_log[N_UP]);
    complete_turn(1,1);

    began=++tick;
    ++tick; body_down(510); tick+=70; body_up(); tick+=251;
    reader_frame(began);
    assert(!reader_touch);
    began=++tick;
    ++tick; body_down(80); tick+=70; body_up();
    reader_frame(began);
    assert(!reader_touch);

    began=++tick;
    for (int i=0;i<2;i++) { ++tick; body_down(510); tick+=60; body_up(); }
    reader_frame(began);
    complete_turn(1,1);

    ++tick; body_down(510); native_poll(); tick+=80; body_up(); native_poll();
    assert(touch_log[N_UP]==1);
    complete_turn(0,0);
    ++tick; body_down(510); tick+=70; body_up(); native_poll();
    turn_begin(0,0,1); turn_target(0,0);
    native_poll();
    assert(!reader_touch);
    turn_begin(1,0,1); turn_target(0,0); /* timer has no touch ID */
    ++tick; body_down(510); tick+=70; body_up(); native_poll();
    turn_begin(1,0,1); turn_target(1,1); tab_finish(-1,1);
    ++tick; body_down(510); tick+=70; body_up(); native_poll();
    complete_turn(0,1);

    /* A single fresh tap may finish on either side of the fence. */
    began=++tick;
    ++tick; body_down(510); tick+=127; body_up(); tick+=220;
    native_input_frame(true,true); native_turn_window(1,began,tick,TURN_SINGLE_TAP);
    tick+=8; native_poll(); complete_turn(1,1);
    native_poll(); assert(!reader_touch && !native_input_pending());
    began=++tick;
    ++tick; body_down(510); tick+=60;
    native_input_frame(true,true); native_turn_window(1,began,tick,TURN_SINGLE_TAP);
    ++tick; native_poll(); assert(native_input_pending() && !reader_touch);
    tick+=60; body_up(); native_poll(); complete_turn(1,1);

    /* #199 and #200 share a replayed frame. The second lift alone would
     * qualify at 223 ms, but the pair must not advance the book. */
    began=++tick;
    ++tick; body_down(510); tick+=107; body_up();
    tick+=145; body_down(510); tick+=135; body_up(); tick+=223;
    native_input_frame(true,true); native_turn_window(1,began,tick,TURN_SINGLE_TAP);
    tick+=10; native_poll(); assert(!reader_touch && !native_input_pending());
    began=++tick;
    ++tick; body_down(510); tick+=60; reader_frame(began);
    assert(native_input_pending());
    ++mocked.session; native_poll();
    tick+=50; body_up(); native_poll();
    assert(!reader_touch && !native_input_pending());
    began=++tick;
    ++tick; body_down(80); tick+=48;
    native_input_frame(true,true); native_turn_window(1,began,tick,TURN_SINGLE_TAP);
    tick+=8; native_poll(); tick+=84; body_up(); native_poll();
    assert(!reader_touch && !native_input_pending());
    began=++tick;
    for (int i=0;i<2;i++) { ++tick; body_down(510); tick+=60; body_up(); }
    tick+=201; reader_frame(began);
    assert(!reader_touch && !native_input_pending());
    began=++tick;
    ++tick; body_down(510); tick+=90; touch_step(350,620); tick+=30; body_up();
    native_input_frame(true,true); native_turn_window(1,began,tick,TURN_SINGLE_TAP);
    ++tick; native_poll(); assert(!reader_touch && !native_input_pending());
    /* #61: the previous turn went back. A forward tap starts 21 ms
     * before the fence and lifts 154 ms after it. */
    began=++tick;
    ++tick; body_down(510); tick+=21;
    native_input_frame(true,true); native_turn_window(-1,began,tick,TURN_BATCH);
    tick+=9; native_poll(); assert(!reader_touch && native_input_pending());
    tick+=145; body_up(); native_poll(); complete_turn(1,1);
    native_poll(); assert(!reader_touch && !native_input_pending());
    /* The worker can enqueue the release after the UI snapshot in the
     * same tick. Only a strictly later lift can reverse a turn. */
    began=++tick;
    ++tick; body_down(510); tick+=80;
    native_input_frame(true,true); native_turn_window(-1,began,tick,TURN_SINGLE_TAP);
    native_poll(); assert(native_input_pending());
    body_up(); native_poll(); assert(!reader_touch && !native_input_pending());
    /* Queued release across tick wrap, before the UI's first poll. */
    began=tick=UINT32_MAX-81;
    ++tick; body_down(510); tick+=80;
    native_input_frame(true,true); native_turn_window(-1,began,tick,TURN_SINGLE_TAP);
    ++tick; body_up(); tick+=8; native_poll(); complete_turn(1,1);
    native_poll(); assert(!reader_touch && !native_input_pending());
    /* Recorded lifts 49 and 206. Only a single tap gets the extended
     * window. The 321 ms case must still expire even on a long scan. */
    unsigned ages[]={265,310,321};
    for (unsigned i=0;i<3;i++) {
        began=++tick;
        tick+=360; body_down(510); tick+=110; body_up(); tick+=ages[i];
        reader_frame(began);
        if (i<2) complete_turn(1,1);
        else assert(!reader_touch && !native_input_pending());
    }
    /* TURN 102 had two taps separated by 1606 ms during a PNG load.
     * Retain at most one turn. A rapid pair or expired retry still fails. */
    for (unsigned trial=0;trial<3;trial++) {
        began=++tick;
        tick+=1295; body_down(510); tick+=120; body_up();
        tick+=trial==1?999:1606; body_down(510); tick+=117; body_up();
        tick+=trial==2?401:380;
        native_input_frame(true,true); native_turn_window(1,began,tick,TURN_SINGLE_TAP);
        tick+=8; native_poll();
        if (!trial) complete_turn(1,1);
        native_poll(); assert(!reader_touch && !native_input_pending());
    }
    /* TP 238 released 17 ms before the preceding turn returned.
     * Exercise the mirror direction, timeout and chapter protection. */
    for (unsigned trial=0;trial<3;trial++) {
        began=++tick;
        tick+=575; body_down(510); tick+=118; body_up();
        tick+=trial==1?61:17;
        native_input_frame(true,true);
        native_turn_window(-1,began,tick,trial==2?TURN_SINGLE_TAP:TURN_TAPS);
        tick+=24; native_poll();
        if (!trial) complete_turn(1,1);
        native_poll(); assert(!reader_touch && !native_input_pending());
    }
    for (unsigned pending=0;pending<2;pending++) {
        began=++tick;
        tick+=40; body_down(510); tick+=60; body_up();
        tick+=145; body_down(510); tick+=60;
        if (!pending) body_up();
        native_input_frame(true,true); native_turn_window(1,began,tick,TURN_TAPS);
        tick+=8; native_poll();
        if (pending) {
            assert(!reader_touch && native_input_pending());
            tick+=40; body_up(); native_poll();
        }
        complete_turn(1,1);
        native_poll(); assert(!reader_touch && !native_input_pending());
    }
    touch_trace_flush();
}
#endif

static void press(unsigned x) {
    touch_trace_irq();
    touch_trace_report(1,x,1160,NULL);
    touch_sample(x,1160);
}
static void release(unsigned x) {
    tick+=70;
    touch_trace_report(0,x,1160,NULL);
    touch_lift();
}
int main(void) {
    assert(native_input_init());
    tick=UINT32_MAX-42;
    reset_touch(&tick);
    mocked.tab=0;
    native_input_frame(true,true);
    ++tick;
    press(210);
    touch_trace_report(1,210,1160,NULL); /* SDK deduplicates this sample */
    native_poll();
    release(210);
    native_poll();
    tab_selected(1);
    tab_mark(TT_SUBMIT);
    tab_mark(TT_COPY);
    tab_mark(TT_SCAN);
    tick+=400;
    tab_stats(32,36,0,400,tick,0,0);
    tab_finish(1,1);
    mocked.tab=1;
    native_input_frame(true,true);
    ++tick;
    press(60); release(60);
    press(410); release(410);
    native_poll();
    tab_finish(2,0);
    press(55); tick+=50; native_input_frame(true,true); native_poll();
    assert(tab_calls==1);
    release(55); native_poll();
    assert(tab_calls==2 && tab_choice==0);
    tab_selected(0);
    tab_mark(TT_SUBMIT); tab_mark(TT_COPY); tab_mark(TT_SCAN);
    tick+=423;
    tab_stats(32,36,0,423,tick,0,0);
    tab_finish(0,1);
    press(55); release(55); tick+=1501; native_poll();
    press(55); native_poll(); release(55); native_poll();
    tab_check_pending();
    press(211); release(211); native_poll();
    /* Same finger and coordinates as the crossing case, but already lifted
     * at the first poll after the frame. This one is eligible for replay. */
    press(55); tick+=50; native_input_frame(true,true); release(55);
    native_poll(); tab_selected(0); tab_finish(0,1);
    /* Crossing a card/session boundary must still reject the same input. */
    press(55); tick+=50; mocked.session++; native_input_frame(true,true);
    native_poll(); release(55); native_poll();
    press(70);
    touch_trace_flush();
#ifdef MOGO_READER_TOUCH_TRACE
    reader_cases();
#endif
    for (int i=0;i<129;i++) touch_trace_event(0,"empty",0,0,0);
    touch_trace_flush();
    return 0;
}
