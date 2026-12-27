// SPDX-License-Identifier: GPL-3.0-only
void replay_driver_regression(uint32_t *);
void touch_sample(int,int);
void touch_step(int,int);
void touch_lift(void);
void touch_tap(int,int);
void touch_bridge(bool);
void inject_reader_key(uint32_t *);
enum { BUFFER_NEXT=1,BUFFER_BACK,BUFFER_MIXED,BUFFER_OLD,BUFFER_HOLD,BUFFER_EDGE,
       BUFFER_OPEN,BUFFER_SWIPE,BUFFER_LONG,BUFFER_IDLE };
static int buffered;
static void while_drawing(void) {
    now+=20;
    if (buffered==BUFFER_IDLE) return;
    if (buffered==BUFFER_BACK) touch_tap(110,512);
    else if (buffered==BUFFER_SWIPE || buffered==BUFFER_EDGE) {
        touch_sample(560,buffered==BUFFER_EDGE?1170:430);
        touch_step(buffered==BUFFER_EDGE?560:220,buffered==BUFFER_EDGE?816:430);
        touch_lift();
    } else {
        touch_sample(540,440);
        if (buffered==BUFFER_OPEN) return;
        if (buffered==BUFFER_LONG) now+=500;
        touch_lift();
        if (buffered==BUFFER_NEXT) { now+=25; touch_tap(580,480); touch_tap(502,430); }
        if (buffered==BUFFER_MIXED) touch_tap(130,470);
        if (buffered==BUFFER_HOLD) touch_sample(530,455);
    }
    now+=buffered==BUFFER_OLD?251:200;
}
static void busy_turn(int mode,bool next) {
    buffered=mode;
    ++now;
    touch_tap(next?554:160,498);
    native_poll(); home_process();
}
/* Relative to the input fence, in ms. Use a synthetic body point, never
 * actual touch positions. Negative lift means the tap is already complete. */
typedef struct { unsigned before,poll; int lift; } turn_timing_t;
static turn_timing_t cross_timing;
static int tap_x;
static void crossing_frame(void) {
    now+=20;
    touch_sample(tap_x,440);
    if (cross_timing.lift<0) {
        now+=cross_timing.before+cross_timing.lift;
        touch_lift();
        now-=cross_timing.lift;
    } else now+=cross_timing.before;
}
static void crossing_case(turn_timing_t t,bool next) {
    cross_timing=t;
    tap_x=next?540:110;
    during_frame=crossing_frame;
    reading_progress_t *p=&active->book->progress;
    unsigned before=p->turns;
    turn(active,next); home_process();
    assert(p->turns==before+1);
    during_frame=while_drawing;
    buffered=BUFFER_IDLE;
    now+=t.poll;
    native_poll(); home_process();
    if (t.lift>0) {
        assert(p->turns==before+1 && !active->pressed && native_input_pending());
        now+=(unsigned)t.lift-t.poll;
        touch_lift(); native_poll(); home_process();
    }
    assert(p->turns==before+2 && active->controls.panel==RC_BODY);
    native_poll(); home_process();
    assert(p->turns==before+2 && !native_input_pending());
}
/* #61: swipe one page, then tap back across the presentation fence.
 * Check the actual position as well as the number of submissions. */
static void reverse_crossing_case(bool next) {
    reading_progress_t *p=&active->book->progress;
    mogo_position_t origin=p->pos;
    unsigned turns=p->turns;
    cross_timing=(turn_timing_t){21,9,154};
    tap_x=next?110:540;
    during_frame=crossing_frame;
    ++now; touch_sample(next?540:110,440);
    touch_step(tap_x,440); touch_lift();
    native_poll(); home_process();
    assert(p->turns==turns+1 && (p->pos.chapter!=origin.chapter || p->pos.offset!=origin.offset));
    during_frame=while_drawing;
    buffered=BUFFER_IDLE;
    now+=9; native_poll(); home_process();
    assert(native_input_pending() && !active->pressed && p->turns==turns+1);
    now+=145; touch_lift(); native_poll(); home_process();
    assert(p->turns==turns+2 && p->pos.chapter==origin.chapter && p->pos.offset==origin.offset);
    now+=500; native_poll(); home_process();
    assert(p->turns==turns+2 && !native_input_pending() && active->controls.panel==RC_BODY);
}
static void crossing_constraints(bool reverse) {
    /* Never deliver old coordinates or let a cancelled press swallow the
     * next valid touch. A newer finger wins immediately. */
    enum { MOVE_OUT, BAD_POINT, HOLD_TIMEOUT, HOLD_UP, DELAYED, RESET, FAILED,
           NEW_FRAME, LOCK, KEY, OVERFLOW, NEW_FINGER, QUEUED_UP, LAST_SHORT };
    for (int mode=MOVE_OUT;mode<=LAST_SHORT;mode++) {
        reading_progress_t *p=&active->book->progress;
        unsigned before=p->turns;
        cross_timing=(turn_timing_t){47,7,110}; tap_x=reverse?110:540;
        during_frame=crossing_frame;
        turn(active,true); home_process();
        during_frame=while_drawing;
        buffered=BUFFER_IDLE;
        if (mode==QUEUED_UP) { now+=4; touch_lift(); }
        now+=8; native_poll();
        if (mode!=QUEUED_UP) {
            assert(native_input_pending() && native_input_delay(250)==25 && !active->pressed);
            switch (mode) {
            case MOVE_OUT: touch_step(tap_x+25,440); touch_step(tap_x,440); break;
            case BAD_POINT: touch_step(WIDTH,440); break;
            case HOLD_TIMEOUT: now+=445; native_poll(); break;
            case HOLD_UP: now+=445; break;
            case DELAYED: break;
            case RESET: native_input_clear(); break;
            case FAILED: native_input_frame(false,true); native_input_frame(true,true); break;
            case NEW_FRAME: native_input_frame(true,true); break;
            case LOCK: active->controls.input.locked=true; native_poll(); active->controls.input.locked=false; break;
            case KEY: inject_reader_key(&now); native_poll(); break;
            case OVERFLOW: for (int i=0;i<513;i++) touch_step(tap_x,440); native_poll(); break;
            case LAST_SHORT: now+=444; touch_step(tap_x+1,440); break;
            }
            touch_lift();
            if (mode==NEW_FINGER) { ++now; touch_tap(reverse?540:110,440); }
            if (mode==DELAYED) now+=301;
            native_poll();
        }
        home_process(); native_poll(); home_process();
        assert(p->turns==before+1+(mode>=NEW_FINGER));
        assert(!active->pressed && !native_input_pending());
    }
}
static void crossing_regression(void) {
    /* The remaining two observations use real chapter boundaries below
     * in reader_engine_cases.h. */
    const turn_timing_t same[]={
        {47,7,110},{42,7,108},{15,8,108},{88,9,69},{106,8,52},
        {66,8,69},{46,8,98},{42,8,120},{35,8,146},{168,8,14},
        {88,8,84},{128,8,37},{29,8,144},{92,8,78},{38,8,99}
    };
    for (unsigned i=0;i<sizeof same/sizeof *same;i++) crossing_case(same[i],true);
    crossing_case(same[0],false);
    reverse_crossing_case(false);
    reverse_crossing_case(true);
    crossing_constraints(false);
    crossing_constraints(true);
    puts("PASS reader reverse tap after swipe, both directions, queued lift and cancellation");
    puts("PASS reader same-chapter crossing timings, queued lift, cancellation and stale/held contact");
}
/* Start with an ordinary turn, then feed one new tap per replayed frame.
 * Each row is {down before fence, first poll after fence, lift vs fence}. */
static void replay_sequence(const turn_timing_t *timings,unsigned count,bool next,bool last_ok) {
    reading_progress_t *p=&active->book->progress;
    unsigned turns=p->turns;
    tap_x=next?540:110;
    during_frame=crossing_frame;
    cross_timing=(turn_timing_t){160,8,-40};
    turn(active,next); home_process();
    assert(p->turns==++turns);
    for (unsigned i=0;i<count;i++) {
        now+=cross_timing.poll;
        cross_timing=timings[i];
        uint32_t offset=p->pos.offset;
        native_poll(); home_process();
        assert(p->turns==++turns && (next?p->pos.offset>offset:p->pos.offset<offset));
    }
    during_frame=while_drawing;
    buffered=BUFFER_IDLE;
    now+=cross_timing.poll;
    native_poll(); home_process();
    assert(p->turns==turns+last_ok && active->controls.panel==RC_BODY);
    for (int i=0;i<3;i++) { now+=400; native_poll(); home_process(); }
    assert(p->turns==turns+last_ok && !native_input_pending() && !active->pressed);
}
static void replay_timing_regression(void) {
    /* #65 followed an ordinary full refresh, #127 a replayed full refresh.
     * Repeat #65 in the chain too, using synthetic same-direction taps. */
    crossing_case((turn_timing_t){377,9,-242},true);
    const turn_timing_t forward[]={
        {125,8,-26},{377,9,-242},{211,8,-67},{347,8,-220},{307,9,-171}
    };
    replay_sequence(forward,sizeof forward/sizeof *forward,true,true);
    replay_sequence(&(turn_timing_t){250,7,-115},1,false,true);
    replay_sequence(&(turn_timing_t){370,50,-250},1,true,true);
    replay_sequence(&(turn_timing_t){371,8,-251},1,true,false);
    replay_sequence(&(turn_timing_t){370,51,-250},1,true,false);
    replay_sequence(&(turn_timing_t){520,7,-403},1,true,false);
    replay_sequence(&(turn_timing_t){489,8,-371},1,true,false);
    puts("PASS fresh single taps during replay, forward/backward timing, stale input and no idle turns");
}
static void replay_regression(void) {
    replay_driver_regression(&now);
    assert(!mkdir("touch",0700) && !chdir("touch") && storage_mkdirs(BOOK_ROOT));
    FILE *f=fopen(BOOK_ROOT "/Input.txt","wb");
    assert(f);
    for (int i=0;i<5400;i++) assert(fputs("Short paragraphs to test buffered input. \n",f)>=0);
    assert(!fclose(f));
    has_recent=has_days=has_layout=has_art=has_walls=fail_save=fail_display=exporting=parked=false;
    memset(&legacy,0,sizeof legacy);
    has_prefs=true; persisted=rc_defaults();
    assert(home_create()); home_process();
    open_at(BOOK_ROOT "/Input.txt");
    touch_bridge(true);
    during_frame=while_drawing;
    buffered=BUFFER_IDLE;
    /* Reopen a saved range via the actual input fence. The menu replaces
     * the body scope while the original finger is still on the glass. */
    point_t first=cell(1),last=cell(3);
    unsigned before_menu=frames;
    ++now; touch_sample(first.x,first.y); native_poll(); home_process();
    now+=600; native_poll(); home_process();
    now+=30; touch_step(last.x,last.y); native_poll(); home_process();
    touch_lift(); native_poll(); home_process();
    assert(active->annotation.mode==AN_NEW && frames==before_menu);
    mogo_rect_t add=active->annotation.buttons[0];
    assert(active->annotation.commands[0]==AN_ADD);
    ++now; touch_tap(add.x+add.w/2,add.y+add.h/2); native_poll(); home_process();
    assert(active->annotation.mode==AN_SAVED);
    tap(260,700);
    assert(active->annotation.mode==AN_NONE);
    point_t word=cell(2);
    ++now; touch_sample(word.x,word.y); native_poll(); home_process();
    now+=600; native_poll(); home_process();
    assert(active->annotation.mode==AN_EXISTING);
    native_poll(); home_process();
    touch_lift(); native_poll(); home_process();
    assert(active->annotation.mode==AN_EXISTING && active->annotation.count==4);
    mogo_rect_t note=active->annotation.buttons[0];
    assert(active->annotation.commands[0]==AN_NOTE);
    ++now; touch_tap(note.x+note.w/2,note.y+note.h/2); native_poll(); home_process();
    assert(active->annotation.mode==AN_EDITOR);
    home_key(false,true); home_process();
    assert(active->annotation.mode==AN_NONE);
    reading_progress_t *p=&active->book->progress;
    unsigned turns=p->turns;
    busy_turn(BUFFER_NEXT,true);
    assert(p->turns==++turns && active->page.more);
    uint32_t second=p->pos.offset;
    now+=100; native_poll(); home_process();
    assert(p->turns==++turns && p->pos.offset>second);
    native_poll(); home_process(); assert(p->turns==turns);
    busy_turn(BUFFER_BACK,false); assert(p->turns==++turns && p->pos.offset==second);
    native_poll(); home_process(); assert(p->turns==++turns && !p->pos.offset);
    native_poll(); home_process(); assert(p->turns==turns);
    busy_turn(BUFFER_SWIPE,true); assert(p->turns==++turns);
    native_poll(); home_process(); assert(p->turns==++turns);
    native_poll(); home_process(); assert(p->turns==turns);
    for (int mode=BUFFER_MIXED;mode<=BUFFER_LONG;mode++) {
        if (mode==BUFFER_SWIPE) continue;
        busy_turn(mode,true);
        assert(p->turns==++turns);
        native_poll(); home_process();
        if (mode==BUFFER_HOLD || mode==BUFFER_OPEN) {
            buffered=BUFFER_IDLE;
            now++; touch_lift(); native_poll(); home_process();
            if (mode==BUFFER_OPEN) ++turns; /* only one finger crossing the fence */
        }
        assert(p->turns==turns && active->controls.panel==RC_BODY);
    }
    busy_turn(BUFFER_NEXT,true);
    now+=101; native_poll(); home_process();
    assert(p->turns==++turns);
    busy_turn(BUFFER_NEXT,true);
    now++; touch_tap(110,512); native_poll(); home_process();
    assert(p->turns==turns+2);
    turns+=2;
    native_poll(); home_process(); assert(p->turns==turns);
    fail_display=true;
    busy_turn(BUFFER_NEXT,true);
    assert(active->position_pending && p->turns==turns);
    fail_display=false; buffered=BUFFER_IDLE;
    native_poll(); home_process();
    native_poll(); home_process(); assert(!active->position_pending && p->turns==turns+1);
    crossing_regression();
    replay_timing_regression();
    // A captured seek must not be treated as a new tap after its partial preview.
    ++now; touch_sample(342,1190); touch_step(342,960); touch_lift(); native_poll(); home_process();
    ++now; touch_tap(342,1030); native_poll(); home_process();
    assert(active->controls.panel==RC_SEEK);
    ++now; touch_sample(148,1036); native_poll(); home_process();
    assert(active->controls.dragging);
    now+=610; touch_step(506,1036); touch_step(509,1036); touch_lift();
    now+=360; native_poll(); home_process();
    assert(!active->controls.dragging && active->controls.anchor==506 && active->controls.settled==91);
    assert(p->pos.offset==active->src.start+(active->src.end-active->src.start-1)*91/100);
    during_frame=NULL;
    touch_bridge(false);
    close_home();
    puts("PASS native touch replay: bounded taps, tabs, failure, stale input, drag, forward/backward reservations and retry");
}
