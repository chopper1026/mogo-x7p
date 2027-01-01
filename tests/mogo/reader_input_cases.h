// SPDX-License-Identifier: GPL-3.0-only
void input_driver_regression(uint32_t *clock);
static void tick_reader(unsigned ms) {
    while (ms) {
        unsigned step=ms>250?250:ms;
        now+=step;
        home_process();
        ms-=step;
    }
}
static void reader_input_regression(void) {
    assert(rc_click_event((rc_press_t){2,401,499},true,true)==RC_SINGLE);
    assert(rc_click_event((rc_press_t){2,402,500},true,true)==RC_HOLD);
    assert(rc_click_event((rc_press_t){2,402,600},true,false)==RC_SINGLE);
    assert(rc_click_event((rc_press_t){1,403,500},true,true)==RC_SINGLE);
    assert(rc_click_event((rc_press_t){1,404,3000},true,false)==RC_HOLD);
    assert(rc_click_event((rc_press_t){2,701,600},false,true)==RC_SINGLE);
    assert(rc_click_event((rc_press_t){2,702,3000},false,false)==RC_HOLD);
    rc_input_t d=rc_input_default(true);
    assert(rc_input_valid(&d) && d.keys[0][0]==RC_NEXT && d.keys[1][0]==RC_PREVIOUS);
    assert(d.keys[0][RC_DOUBLE]==RC_NONE && d.keys[1][RC_DOUBLE]==RC_NONE);
    assert(d.keys[0][RC_HOLD]==RC_BACK && d.keys[1][RC_HOLD]==RC_BACK);
    d.keys[0][RC_DOUBLE]=RC_TOUCH; assert(!rc_input_valid(&d));
    d.keys[0][RC_DOUBLE]=RC_NONE;
    d.keys[0][RC_HOLD]=RC_INHERIT; assert(!rc_input_valid(&d));
    d.keys[0][RC_HOLD]=RC_BACK;
    assert(rc_binding_choice(12)==RC_TTS && rc_binding_choice(13)==RC_NONE);
    assert(rc_hit(RC_BIND,482,1100)==RC_ROW+13 && rc_hit(RC_SETTINGS,342,1150)==RC_ROW+7);
    assert(rc_hit(RC_KEYS,210,830)==RC_NONE);
    d.locked=1; assert(!rc_input_valid(&d));
    d.keys[1][RC_HOLD]=RC_TOUCH; assert(rc_input_valid(&d));
    d.keys[0][0]=7; assert(!rc_input_valid(&d));
    for (int i=0;i<5;i++) {
        unsigned seconds=rc_interval(i);
        rc_timer_t timer={.active=true};
        uint32_t initial=UINT32_MAX-4100;
        for (unsigned j=0;j<seconds;j++) {
            assert(!rc_due(&timer,seconds,initial+j*1000,true));
            assert(rc_turn_delay(&timer,seconds,initial+j*1000)==(seconds-j)*1000);
        }
        assert(rc_due(&timer,seconds,initial+seconds*1000,true) && !timer.armed);
    }
    assert(!mkdir("reader-input",0700) && !chdir("reader-input"));
    assert(storage_mkdirs(BOOK_ROOT));
    FILE *f=fopen(BOOK_ROOT "/timer.txt","wb");
    for (int i=0;i<120;i++) assert(fputs("Reader controls and auto turn. ",f)>=0);
    assert(!fclose(f));
    has_recent=has_days=has_layout=has_art=has_walls=fail_save=fail_display=exporting=parked=false;
    memset(&legacy,0,sizeof legacy);
    has_prefs=true; persisted=rc_defaults(); persisted.reverse_keys=1;
    assert(home_create()); home_process();
    assert(load(active,BOOK_ROOT "/timer.txt",(mogo_position_t){0},true)); home_process();
    rc_state_t *s=&active->controls;
    assert(home_reader_active() && !home_reader_locked() && s->input.keys[1][0]==RC_PREVIOUS);
    assert(s->input.seconds==10 && !s->timer.active);
    drag(342,1190,342,960); tap(475,1150); assert(s->panel==RC_SETTINGS);
    extern atomic_uint test_requests;
    unsigned before=test_requests;
    tap(342,1140); assert(listen_ui.player && listen_ui.paused && !tts_busy());
    unsigned level=tts_volume();
    assert(level==40 && home_reader_hold(2) && home_reader_hold(3));
    assert(home_reader_gesture(2,RC_SINGLE,now));
    tick_reader(260); assert(tts_volume()==level);
    tick_reader(1); assert(tts_volume()==level+10);
    assert(home_reader_gesture(3,RC_SINGLE,now));
    tick_reader(261); assert(tts_volume()==level);
    for (int key=2;key<=3;key++) {
        assert(home_reader_gesture(key,RC_SINGLE,now));
        tick_reader(150);
        assert(home_reader_gesture(key,RC_SINGLE,now));
        tick_reader(300);
        assert(home_reader_gesture(key,RC_HOLD,now));
        tick_reader(300);
        assert(tts_volume()==level && listen_ui.player && listen_ui.paused && !listen_ui.key);
        assert(!active->settings.books->pos.offset && !active->action);
    }
    tap(96,1130); assert(listen_ui.sheet==READER_TTS_SHEET_VOICE);
    assert(home_reader_gesture(3,RC_HOLD,now));
    assert(home_reader_gesture(2,RC_SINGLE,now));
    tick_reader(80);
    assert(home_reader_gesture(3,RC_SINGLE,now) && tts_volume()==level+10);
    tick_reader(300);
    assert(tts_volume()==level && listen_ui.sheet==READER_TTS_SHEET_VOICE);
    tap(248,752); home_process(); assert(tts_voice()==1 && !listen_ui.sheet);
    tap(218,1130); tap(525,880); assert(tts_speed()==tts_speed_value(2));
    tap(342,1130); tap(202,852); assert(listen_ui.minutes==15);
    assert(test_requests==before);
    now+=900001; home_process(); assert(listen_ui.paused && !listen_ui.minutes && listen_ui.notice);
    tap(64,110); assert(!listen_ui.player && listen_ui.active);
    mogo_rect_t tab=reader_tts_float_tab_rect(WIDTH,HEIGHT);
    tap(tab.x+8,tab.y+20); assert(listen_ui.expanded);
    mogo_rect_t cap=reader_tts_float_capsule_rect(WIDTH,HEIGHT);
    tap(cap.x+cap.w/2,cap.y+cap.h/2); assert(listen_ui.player);
    tap(592,1130); assert(!listen_ui.active && !tts_busy() && test_requests==before);
    tts_select_voice(0); tts_set_speed(100);
    /* Real TXT and page engine, mocked HTTPS and speaker. Keep the lock frame
     * unchanged across an audio boundary, then commit on wake. */
    extern atomic_int test_http;
    test_http=-1;
    control(active,RC_TTS); home_process();
    assert(listen_ui.player && listen_ui.paused);
    tap(342,900); home_process();
    for (int i=0;i<1000 && test_requests==before;i++) { usleep(1000); tick_reader(10); }
    assert(tts_busy() && test_requests>before);
    // Cross the two-minute statistics deadline with the real reader loop.
    // Every tick records reading time. This must not cause repeated flash writes.
    active->days_attempt=active->stats_flushed_at=now-119950u;
    active->book->activity=active->last_input=active->book->frame=now-3000u;
    active->book->elapsed_dirty=0;
    unsigned saved=day_writes;
    uint64_t elapsed=active->days.total_ms;
    for (int i=0;i<100;i++) tick_reader(50);
    assert(active->days.total_ms>=elapsed+4950 && active->days_dirty && day_writes==saved);
    assert(now-active->stats_flushed_at<5000u);
    assert(home_tts_power()); home_process();
    assert(home_tts_locked());
    unsigned locked_frames=frames;
    for (int key=2;key<=3;key++) {
        assert(home_reader_gesture(key,RC_SINGLE,now));
        tick_reader(261);
        assert(tts_volume()==(key==2?level+10:level));
        assert(home_reader_gesture(key,RC_SINGLE,now));
        tick_reader(120);
        assert(home_reader_gesture(key,RC_SINGLE,now));
        assert(home_reader_gesture(key,RC_HOLD,now));
        tick_reader(300);
        assert(tts_volume()==(key==2?level+10:level) && home_tts_locked() && !listen_ui.paused && frames==locked_frames);
    }
    assert(home_tts_power()); home_process();
    tap(342,900);
    for (int i=0;i<1000 && tts_busy();i++) usleep(1000);
    assert(!tts_busy() && listen_ui.paused);
    for (int i=0;i<100;i++) tick_reader(50);
    assert(day_writes==saved+1 && saved_days.total_ms>=elapsed+4950);
    collect_journal(active,true);
    // When reading normally, an expired timer must allow one write only.
    active->days_attempt=active->stats_flushed_at=now-119950u;
    for (int i=0;i<100;i++) tick_reader(50);
    assert(day_writes==saved+2 && now-active->stats_flushed_at<5000u);
    test_http=200;
    tap(342,900);
    assert(home_tts_power()); home_process();
    unsigned shown=frames;
    for (int i=0;i<1000 && !unshown_turns;i++) { usleep(1000); tick_reader(10); }
    assert(unshown_turns==1 && home_tts_locked() && frames==shown);
    assert(active->settings.books->pos.offset && !active->book->progress.pos.offset);
    assert(home_tts_power()); home_process();
    assert(!home_tts_locked() && !unshown_turns && active->book->progress.pos.offset);
    listen_close(active);
    for (int i=0;i<1000 && tts_busy();i++) usleep(1000);
    assert(!tts_busy());
    turn(active,false); home_process();
    assert(!active->book->progress.pos.offset);
    unsigned heard=active->session_turns;
    assert(heard==2);
    puts("PASS MiMo reader, paused entry, voice/speed/timer, floating tab, side keys and deferred lock frame");
    drag(342,1190,342,960); tap(475,1150); assert(s->panel==RC_SETTINGS);
    tap(340,900); assert(!home_reader_locked() && s->panel==RC_SETTINGS);
    tap(340,780); tap(210,745);
    assert(s->panel==RC_BIND && s->binding==2);
    fail_save=true; tap(482,985);
    assert(s->input.keys[0][RC_HOLD]==RC_BACK && s->panel==RC_BIND);
    fail_save=false; tap(482,985);
    assert(home_reader_hold(2) && s->input.keys[0][RC_HOLD]==RC_TOUCH);
    /* Unbind KEY3 hold so driver regression tests both hold-bound and press-down paths. */
    tap(466,470); tap(210,745); assert(s->panel==RC_BIND && s->binding==5);
    tap(482,1120); assert(!home_reader_hold(3) && s->input.keys[1][RC_HOLD]==RC_NONE);
    input_driver_regression(&now);
    tap(64,354); tap(340,910); assert(home_reader_locked() && s->panel==RC_BODY);
    tap(570,520); tap(610, 1150); assert(!active->book->progress.pos.offset && s->panel==RC_BODY);
    rc_input_t bad=s->input;
    bad.keys[0][RC_HOLD]=RC_NONE;
    assert(!save_input(active,bad));
    assert(!home_reader_gesture(2,RC_DOUBLE,now));
    assert(home_reader_gesture(2,RC_HOLD,now)); home_process(); assert(!home_reader_locked());
    drag(342,1190,342,960); tap(475,1150);
    tap(546,544); tap(340,670); assert(full_count==1);
    tap(123,555); tap(290,1012); assert(s->panel==RC_AUTO);
    fail_save=true; tap(70,990); assert(s->input.seconds==10);
    fail_save=false;
    for (int i=4;i>=0;i--) { tap(70+i*124,990); assert(s->input.seconds==rc_interval(i)); }
    tap(600,810); tap(350,282); assert(s->timer.active && s->panel==RC_BODY);
    home_process();
    /* With no earlier service, input or lock deadline, count the waits of
     * one complete interval. Wrap the clock in every configuration. */
    uint32_t saved_now=now;
    rc_timer_t saved_timer=s->timer;
    uint8_t saved_seconds=s->input.seconds;
    for (unsigned i=0;i<5;i++) {
        now=UINT32_MAX-2100;
        s->input.seconds=rc_interval(i);
        s->timer=(rc_timer_t){.active=true,.interacted=now};
        assert(!rc_due(&s->timer,s->input.seconds,now,true));
        unsigned waits=0,ms=s->input.seconds*1000u;
        do {
            uint32_t delay=home_reader_wait();
            assert(delay && delay<=4000 && ++waits<=8);
            now+=delay;
            home_reader_waited(delay);
        } while (!rc_due(&s->timer,s->input.seconds,now,true));
        assert(now-s->timer.interacted==ms && waits==(ms+3999)/4000);
    }
    now=saved_now;
    s->timer=saved_timer;
    s->input.seconds=saved_seconds;
    uint32_t human=s->timer.interacted;
    uint64_t read_before=active->book->progress.read_ms;
    assert(home_reader_wait()==4000);
    /* A pending service can shorten a sleep, without moving the deadline. */
    now+=1350; home_reader_waited(1350); home_process();
    assert(home_reader_wait()==3650);
    now+=2650; home_reader_waited(2650); home_process();
    assert(home_reader_wait()==1000 && s->timer.interacted==human);
    assert(active->book->progress.read_ms==read_before+4000);
    tick_reader(300);
    overlay=true; assert(!home_reader_wait()); tick_reader(300);
    overlay=false; tick_reader(4250);
    assert(!active->book->progress.pos.offset && home_reader_timing());
    now+=1100; home_process();
    tick_reader(4800);
    assert(!active->book->progress.pos.offset);
    fail_display=true;
    tick_reader(200);
    assert(active->position_pending && !active->book->progress.pos.offset && active->session_turns==heard);
    tick_reader(1600);
    fail_display=false; home_process();
    unsigned pos=active->book->progress.pos.offset;
    assert(pos && active->session_turns==heard+1 && s->timer.interacted==human);
    tick_reader(3000);
    assert(home_reader_gesture(3,RC_SINGLE,now)); home_process();
    assert(!active->book->progress.pos.offset);
    tick_reader(4000);
    assert(!active->book->progress.pos.offset);
    drag(342,1190,342,960); tick_reader(6000); assert(s->panel==RC_TOOLS && !active->book->progress.pos.offset);
    tap(310,310);
    touch(N_DOWN,550,600); tick_reader(5500);
    assert(!active->book->progress.pos.offset);
    touch(N_CANCEL,550,600);
    tick_reader(5500); assert(active->book->progress.pos.offset==pos);
    home_process();
    s->timer.interacted=now-RC_UNATTENDED_MS+25;
    assert(home_reader_wait()==25);
    now+=25; home_process();
    assert(!s->timer.active && !home_reader_wait() && active->book->progress.pos.offset==pos);
    s->timer=(rc_timer_t){.active=true,.interacted=now};
    home_pause(); assert(!s->timer.active);
    home_resume(); home_process(); tick_reader(6000); assert(active->book->progress.pos.offset==pos);
    rc_input_t binds=s->input;
    binds.keys[0][RC_HOLD]=RC_CAPTURE; binds.keys[1][RC_HOLD]=RC_LIGHT;
    assert(save_input(active,binds));
    unsigned captured=shots,lit=lights;
    assert(home_reader_gesture(2,RC_HOLD,now) && shots==captured+1);
    assert(home_reader_gesture(3,RC_HOLD,now) && lights==lit+1);
    s->prefs.mode=RC_CUSTOM; s->prefs.cells[4]=RC_CAPTURE;
    tap(342,610); assert(shots==captured+2);
    s->timer.active=true;
    for (int i=0;i<30 && s->timer.active;i++) tick_reader(5500);
    assert(!s->timer.active && !active->page.more && !active->failed);
    binds.keys[0][RC_HOLD]=RC_TOUCH;
    assert(save_input(active,binds));
    toggle_touch(active); assert(home_reader_locked());
    close_home();
    assert(home_create()); home_process();
    assert(!home_reader_locked());
    assert(load(active,BOOK_ROOT "/timer.txt",(mogo_position_t){0},true)); home_process();
    assert(home_reader_locked() && active->controls.input.seconds==5 && !active->controls.timer.active);
    assert(home_reader_gesture(2,RC_HOLD,now)); home_process();
    active->controls.timer.active=true;
    session++; home_process();
    assert(!active->controls.timer.active && !home_reader_active());
    /* RC_RETURN navigates directly to DASHBOARD even when opened from SHELF. */
    assert(load(active,BOOK_ROOT "/timer.txt",(mogo_position_t){0},true)); home_process();
    binds.keys[0][RC_HOLD]=RC_RETURN;
    assert(save_input(active,binds));
    active->opened_from=SHELF;
    assert(home_reader_gesture(2,RC_HOLD,now)); home_process();
    assert(active->view==DASHBOARD && !home_reader_active());
    rc_input_t valid=binds;
    valid.keys[0][RC_HOLD]=RC_TTS;
    assert(save_input(active,valid));
    close_home();
    assert(home_create() && active->controls.input.keys[0][RC_HOLD]==RC_TTS);
    assert(save_input(active,binds));
    /* Legacy saved RC_INHERIT migrates to RC_BACK and retired RC_DOUBLE clears to RC_NONE. */
    rc_input_t legacy_in=binds;
    legacy_in.seconds=15;
    legacy_in.keys[0][RC_DOUBLE]=RC_LIGHT;
    legacy_in.keys[1][RC_DOUBLE]=RC_TOUCH;
    legacy_in.keys[0][RC_HOLD]=RC_INHERIT;
    legacy_in.keys[1][RC_HOLD]=RC_INHERIT;
    close_home();
    assert(storage_record_save(INPUT_FILE,INPUT_MAGIC,1,&legacy_in,sizeof legacy_in));
    assert(home_create() && active->controls.input.seconds==15 &&
           active->controls.input.keys[0][RC_DOUBLE]==RC_NONE &&
           active->controls.input.keys[1][RC_DOUBLE]==RC_NONE &&
           active->controls.input.keys[0][RC_HOLD]==RC_BACK &&
           active->controls.input.keys[1][RC_HOLD]==RC_BACK);
    close_home();
    assert(storage_record_save(INPUT_FILE,INPUT_MAGIC,1,&bad,sizeof bad));
    assert(home_create() && !active->controls.input.locked && active->controls.input.seconds==10);
    close_home();
    puts("PASS reader input: auto turn, confirmed frames, recovery binding, lock, handoff and gestures");
}
