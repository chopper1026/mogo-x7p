/* UI thread only. The synthesizer receives owned text, never a book or layout handle. */
typedef struct { uint8_t voice, volume, speed; } listen_prefs_t;
static struct {
    bool active,player,locked,expanded,paused,starting,awaiting,more,auto_turn;
    bool contact,held,configured,chapter_preview;
    int hit,arg,key,minutes;
    uint32_t start_at,key_at,timer_at,blocked_at,save_at,notice_at,style,chapter_retry;
    unsigned blanks,voice;
    size_t skip,length,resume;
    reader_tts_timer_t timer;
    reader_tts_sheet_t sheet;
    mogo_position_t pos;
    tts_state_t last,error;
    const char *notice;
} listen_ui;
#define L listen_ui
#define LISTEN_FILE PRIVATE_ROOT "/tts.bin"
#define LISTEN_MAGIC 0x31535454u

static void listen_load(void) {
    listen_prefs_t p;
    if (storage_record_load(LISTEN_FILE,LISTEN_MAGIC,1,&p,sizeof p) &&
        p.voice<tts_voice_count() && p.volume<=100 && p.speed>=80 && p.speed<=200) {
        tts_set_defaults(p.voice,p.volume);
        tts_set_speed(p.speed);
    }
}
static void listen_save(void) {
    if (!L.save_at) return;
    listen_prefs_t p={L.voice,tts_volume(),tts_speed()};
    storage_lock();
    bool ok=storage_mkdirs(PRIVATE_ROOT) && storage_record_save(LISTEN_FILE,LISTEN_MAGIC,1,&p,sizeof p);
    storage_unlock();
    L.save_at=0;
    if (!ok) native_notice(home()->language_en?"Settings not saved":"设置未保存");
}
bool home_tts_locked(void) { return L.locked; }
bool home_tts_controls(void) { return L.player || L.locked; }
unsigned home_tts_wait(unsigned limit) {
    if (L.key && limit>20) return 20;
    return (tts_busy() || L.starting || L.awaiting) && limit>50?50:limit;
}
static bool listen_body(home_t *h) {
    return L.active && h->controls.panel==RC_BODY && !h->show_entry && !h->selection.active &&
        h->annotation.mode==AN_NONE && !h->engine.note_open;
}
static void listen_unlock(home_t *h) {
    if (!L.locked) return;
    L.locked=false;
    L.key=0;
    frontlight_set_locked(false);
    if (unshown_turns && h->book) {
        h->book->turn_pending=true;
        h->position_pending=true;
        h->remember=true;
    }
    h->dirty=true;
}
bool home_tts_power(void) {
    home_t *h=home();
    if (!L.active || !home_reader_active()) return false;
    if (L.locked) listen_unlock(h);
    else {
        if (L.paused || L.error || (!tts_busy() && !L.starting) || !listen_body(h)) return false;
        cancel_contact(h);
        L.sheet=READER_TTS_SHEET_NONE;
        L.key=0;
        L.contact=L.expanded=false;
        L.locked=true;
        frontlight_set_locked(true);
        h->dirty=true;
    }
    return true;
}
static void listen_close(home_t *h) {
    if (!L.active) return;
    if (!tts_busy() && tts_voice()!=L.voice) tts_select_voice(L.voice);
    tts_stop();
    listen_unlock(h);
    listen_save();
    memset(&L,0,sizeof L);
    h->dirty=true;
}
static void listen_mark(home_t *h) {
    L.pos=h->settings.books->pos;
    mogo_type_t t=book_type(h);
    L.style=reader_engine_style_sig(&t,&h->typography.current,h->font_gen);
}
static void listen_open(home_t *h) {
    h->controls.panel=RC_BODY;
    h->controls.timer=(rc_timer_t){0};
    if (!L.active) {
        if (!tts_key_configured(NULL)) { tts_setup_start(true); return; }
        tts_clear_state();
        L.active=L.paused=L.configured=true;
        L.voice=tts_voice();
        listen_mark(h);
    }
    L.player=true;
    L.expanded=false;
    L.key=0;
    const char *path=h->settings.books->path;
    if (!book_wallpaper_ready(&h->cover,path)) prepare_cover(h,path,true);
    h->dirty=true;
}
void home_tts_resume_book(uint32_t session) {
    if (!home_reader_active()) return;
    home_t *h=home();
    storage_lock();
    bool ok=session==h->session && storage_session_valid(STORAGE_SD,session) && reading_same_source(h->book);
    storage_unlock();
    if (ok) listen_open(h);
    else if (h->session==session) {
        close_book(h);
        h->view=SHELF;
        h->scan=h->dirty=true;
    }
}
static tts_state_t listen_state(void) {
    return L.error?L.error:L.starting?TTS_LOADING:tts_state();
}
static reader_tts_view_t listen_view(void) {
    return (reader_tts_view_t){.state=listen_state(),.paused=L.paused,.busy=tts_busy() || L.starting,
        .voice_index=L.voice,.volume_pct=tts_volume(),.speed_pct=tts_speed(),
        .voice_label=tts_voice_label(L.voice),.speed_label=tts_speed_current_label(),
        .timer_mode=L.timer,.timer_remaining_min=L.minutes,.subsheet=L.sheet,.key_configured=L.configured};
}
static void listen_draw(home_t *h) {
    if (!L.active) return;
    reader_tts_view_t v=listen_view();
    if (home_tts_controls()) {
        chrome_data_t d=bars_data(h,false);
        v.book_title=d.title;
        v.chapter_title=d.chapter;
        v.page_num=d.page;
        v.page_count=d.total;
        v.progress_pct=d.percent;
        v.contrast=100;
        if (book_wallpaper_ready(&h->cover,h->settings.books->path)) {
            v.cover_gray=h->cover.image.gray;
            v.cover_w=h->cover.image.width;
            v.cover_h=h->cover.image.height;
        }
        if (L.locked) reader_tts_draw_standby(&h->c,&v);
        else reader_tts_draw_player(&h->c,&v);
        home_status_draw(&h->c,native_status_sample());
    } else if (listen_body(h)) {
        reader_tts_draw_float(&h->c,WIDTH,HEIGHT,L.expanded,h->settings.dark,v.state,v.busy,v.paused);
    }
    if (L.notice && !L.locked) {
        mogo_fill(&h->c,(mogo_rect_t){24,924,WIDTH-48,76},0);
        ui_line(&h->c,WIDTH/2,962,WIDTH-60,68,24,L.notice,ALIGN_CENTER,15,0);
    }
}
static void listen_notice(const char *message) {
    L.notice=message;
    L.notice_at=native_ms();
}
static void listen_pause(void) {
    if (!L.starting && !L.awaiting && tts_busy()) L.resume=tts_resume_offset();
    else if (L.awaiting) L.resume=0;
    L.starting=L.awaiting=false;
    L.paused=true;
    L.chapter_retry=0;
    L.blocked_at=0;
    tts_pause();
}
static void listen_toggle(home_t *h) {
    if (!L.paused && !L.error && (tts_busy() || L.starting)) listen_pause();
    else {
        if (!L.configured) { tts_setup_start(true); return; }
        L.paused=false;
        L.error=TTS_IDLE;
        L.starting=true;
        L.start_at=native_ms();
        L.blanks=0;
    }
    L.notice=NULL;
    if (!L.locked) status_repaint(h);
}
static void listen_back(home_t *h) {
    L.key=0;
    if (L.locked) listen_unlock(h);
    else if (L.sheet) L.sheet=READER_TTS_SHEET_NONE;
    else L.player=L.expanded=false;
    h->dirty=true;
}
static void listen_restart(home_t *h,unsigned delay) {
    bool playing=!L.paused && !L.error && (tts_busy() || L.starting);
    tts_stop();
    L.starting=playing;
    L.awaiting=L.chapter_preview=false;
    L.chapter_retry=0;
    L.error=TTS_IDLE;
    L.paused=!playing;
    L.skip=L.resume=L.blanks=L.blocked_at=0;
    L.start_at=native_ms()+delay;
    listen_mark(h);
}
static void listen_volume(home_t *h,bool up) {
    tts_adjust_volume(up);
    L.save_at=native_ms()+500;
    if (!L.locked) status_repaint(h);
}
/* The ADC sends one event per release. Defer the first click so a double
 * click cannot change the volume, even briefly. Holds are consumed by the
 * reader (otherwise the input driver would emit a click on key-down). */
enum { LISTEN_DOUBLE_MS=260 };
static void listen_key(home_t *h,int key,unsigned gesture,uint32_t released) {
    if (gesture!=RC_SINGLE) return;
    if (L.key==key && released-L.key_at<=LISTEN_DOUBLE_MS) {
        L.key=0;
        return;
    }
    if (L.key) listen_volume(h,L.key==2);
    L.key=key;
    L.key_at=released;
}
static void listen_timer(int mode) {
    static const unsigned minutes[]={0,15,30,60,0};
    if ((unsigned)mode>=READER_TTS_TIMER_COUNT) return;
    L.timer=mode;
    L.minutes=minutes[mode];
    L.timer_at=native_ms()+60000u*L.minutes;
}
static void listen_timeout(home_t *h,bool chapter) {
    listen_pause();
    listen_timer(0);
    if (!L.locked) listen_notice(chapter?"本章朗读完毕，已定时停止":"定时关闭已到，已暂停听书");
    listen_unlock(h);
    status_repaint(h);
}
static void listen_action(home_t *h,int hit,int arg) {
    if (!L.player) {
        switch (hit) {
        case READER_TTS_FLOAT_TOGGLE: L.expanded=!L.expanded; break;
        case READER_TTS_FLOAT_OUTSIDE: L.expanded=false; break;
        case READER_TTS_FLOAT_PLAY_PAUSE: listen_toggle(h); break;
        case READER_TTS_FLOAT_PLAYER: listen_open(h); break;
        case READER_TTS_FLOAT_CLOSE: listen_close(h); break;
        }
        status_repaint(h);
        return;
    }
    switch (hit) {
    case READER_TTS_HIT_BACK: case READER_TTS_HIT_CLOSE_SHEET: listen_back(h); return;
    case READER_TTS_HIT_PREV_PAGE: case READER_TTS_HIT_NEXT_PAGE:
        turn(h,hit==READER_TTS_HIT_NEXT_PAGE); return;
    case READER_TTS_HIT_PLAY_PAUSE: listen_toggle(h); return;
    case READER_TTS_HIT_VOL_DOWN: case READER_TTS_HIT_VOL_UP:
        listen_volume(h,hit==READER_TTS_HIT_VOL_UP); return;
    case READER_TTS_HIT_VOL_SET: tts_set_volume(arg); L.save_at=native_ms()+500; break;
    case READER_TTS_HIT_OPEN_VOICE: L.sheet=READER_TTS_SHEET_VOICE; break;
    case READER_TTS_HIT_OPEN_SPEED: L.sheet=READER_TTS_SHEET_SPEED; break;
    case READER_TTS_HIT_OPEN_TIMER: L.sheet=READER_TTS_SHEET_TIMER; break;
    case READER_TTS_HIT_OPEN_KEY: listen_close(h); tts_setup_start(true); return;
    case READER_TTS_HIT_CLOSE_TTS: listen_close(h); return;
    case READER_TTS_HIT_SELECT_VOICE:
        if ((unsigned)arg!=L.voice) {
            if (!L.paused && tts_busy() && !L.starting) {
                L.resume=tts_resume_offset();
                L.starting=true;
                L.awaiting=false;
                L.start_at=native_ms();
                tts_stop();
            }
            L.voice=arg;
            L.save_at=native_ms()+500;
        }
        L.sheet=0; break;
    case READER_TTS_HIT_SELECT_SPEED: tts_set_speed(arg); L.save_at=native_ms()+500; L.sheet=0; break;
    case READER_TTS_HIT_SELECT_TIMER: listen_timer(arg); L.sheet=0; break;
    default: return;
    }
    status_repaint(h);
}
static bool listen_touch(home_t *h,touch_event_t event,point_t p) {
    if (!L.active) return false;
    if (L.locked) return true;
    if (event==N_CANCEL) { L.contact=false; return false; }
    if (event!=N_DOWN && !L.contact) return L.player;
    if (event==N_DOWN && !L.player && !listen_body(h)) return false;
    int arg=0;
    reader_tts_view_t v=listen_view();
    int hit=L.player?(int)reader_tts_player_hit(&v,p.x,p.y,&arg):
                     (int)reader_tts_float_hit(WIDTH,HEIGHT,L.expanded,p.x,p.y);
    if (event==N_DOWN) {
        L.hit=hit;
        L.arg=arg;
        L.held=false;
        L.contact=L.player || hit;
        return L.contact;
    }
    if (event==N_HOLD && L.player && hit==L.hit && hit==READER_TTS_HIT_PLAY_PAUSE) {
        L.held=true;
        epd_wave_request_full();
        h->dirty=true;
    }
    if (event==N_UP) {
        L.contact=false;
        if (!L.held && hit && hit==L.hit && (arg==L.arg || (L.player && hit==READER_TTS_HIT_VOL_SET)) &&
            !h->position_pending) listen_action(h,hit,arg);
    }
    return true;
}

enum { LISTEN_BYTES=16384 };
static bool listen_text(home_t *h,char *buf,bool ahead,reader_text_t *text) {
    *text=(reader_text_t){.bytes=buf,.cap=LISTEN_BYTES,.skip=ahead?0:L.skip};
    mogo_type_t type=book_type(h);
    if (h->engine.valid) {
        return reader_engine_text(&h->engine,&type,&h->typography.current,ahead,text);
    }
    if (ahead && (!h->src.resident || !h->page.more || h->page.next.chapter!=L.pos.chapter)) return false;
    mogo_page_result_t r=reader_plain_text(&h->src,ahead?h->page.next:L.pos,type,reader_glyph,text);
    if (!ahead) h->page=r;
    return true;
}
static bool listen_match(home_t *h) {
    char *buf=mogo_alloc(2*LISTEN_BYTES);
    if (!buf) return false;
    reader_text_t text,next={0};
    bool ok=listen_text(h,buf,false,&text);
    if (ok && !text.more) listen_text(h,buf+LISTEN_BYTES,true,&next);
    ok=ok && tts_pages_match(buf,text.length,next.bytes,next.length);
    if (ok) L.more=text.more;
    mogo_free(buf);
    return ok;
}
static void listen_fail(home_t *h,tts_state_t error) {
    tts_stop();
    L.error=error;
    L.starting=L.awaiting=L.paused=false;
    listen_unlock(h);
    status_repaint(h);
}
/* In standby only advance the live cursor. Commit it with the first accepted
 * visible frame on wake. A failed or abandoned frame never advances history. */
static void listen_turned(home_t *h) {
    if (!L.active) return;
    h->admit_turn=false;
    if (!L.auto_turn) listen_restart(h,900);
    if (L.locked) {
        if (!h->backward) ++unshown_turns;
        else if (unshown_turns) --unshown_turns;
        h->dirty=h->position_pending=h->remember=h->backward=h->book->turn_pending=false;
        if (h->engine.valid)
            h->page=(mogo_page_result_t){reader_engine_next_pos(&h->engine,&h->src),reader_engine_has_next(&h->engine)};
    }
}
static void listen_step(home_t *h) {
    L.chapter_retry=0;
    bool next=h->engine.valid?reader_engine_has_next(&h->engine):h->page.more;
    if (!next) {
        if (L.timer==READER_TTS_TIMER_CHAPTER) listen_timeout(h,true);
        else if (tts_turn_due()) tts_finish_book();
        else listen_fail(h,TTS_BAD_TEXT);
        return;
    }
    unsigned chapter=L.pos.chapter;
    mogo_position_t old=L.pos;
    L.auto_turn=true;
    turn(h,true);
    L.auto_turn=false;
    listen_mark(h);
    if (old.chapter==L.pos.chapter && old.offset==L.pos.offset) {
        listen_pause();
        listen_unlock(h);
        status_repaint(h);
        return;
    }
    L.skip=L.resume=0;
    if (L.timer==READER_TTS_TIMER_CHAPTER && L.pos.chapter!=chapter) {
        listen_timeout(h,true);
        return;
    }
    L.awaiting=true;
    // Validate only the actual destination. Do not publish another page
    // or move persisted progress before the normal display acknowledgement.
    bool crossing=chapter!=L.pos.chapter && L.chapter_preview;
    if (crossing || (h->position_pending && !L.locked && chapter==L.pos.chapter &&
        tts_turn_due() && storage_session_valid(STORAGE_SD,h->session))) {
        bool matched=false;
        char *buf=mogo_alloc(LISTEN_BYTES);
        if (buf) {
            reader_text_t text;
            mogo_page_result_t saved=h->page;
            if (storage_session_valid(STORAGE_SD,h->session) &&
                listen_text(h,buf,false,&text) && !text.more)
                matched=tts_confirm_preview(buf,text.length);
            h->page=saved;
            mogo_free(buf);
        }
        // Cold layout may choose another landing page. Discard its queued
        // preview and resume from the actual destination, including in standby.
        if (crossing && !matched) listen_restart(h,0);
    }
}

static bool neighbor_interrupted(void *ctx);
static bool listen_chapter(home_t *h,char *buf,bool retry) {
    reader_engine_t *e=&h->engine;
    if (L.timer==READER_TTS_TIMER_CHAPTER || !e->valid || e->page_index+1!=e->page_count ||
        e->chapter_index+1>=e->chapter_count || re_chapter_pending(&e->chapter) ||
        (!e->is_txt && !e->is_epub) || e->font_gen!=h->font_gen) return false;
    // Allow one later attempt after a tap, a busy card or temporary PCM pressure.
    if (!retry) L.chapter_retry=native_ms()+1000u;
    if (neighbor_interrupted(h)) return false;
#ifdef MOGO_HOST
    storage_lock();
#else
    if (!storage_lock_for(0)) return false;
#endif
    reader_text_t next={.bytes=buf,.cap=LISTEN_BYTES};
    mogo_type_t type=book_type(h);
    bool ok=reading_same_source(h->book) &&
        reader_engine_chapter_text(e,&h->src,&type,&h->typography.current,&next,neighbor_interrupted,h);
    storage_unlock();
    if (!ok || neighbor_interrupted(h)) return false;
    L.chapter_retry=0;
    return !next.more && tts_text_speakable(buf,next.length) &&
        tts_prefetch_chapter(buf,next.length);
}
static void listen_supply(home_t *h) {
    char *buf=mogo_alloc(LISTEN_BYTES);
    if (!buf) { listen_fail(h,TTS_NO_MEMORY); return; }
    reader_text_t text;
    if (!listen_text(h,buf,false,&text)) {
        mogo_free(buf);
        listen_fail(h,TTS_BAD_TEXT);
        return;
    }
    L.more=text.more;
    L.length=text.length;
    if (!tts_text_speakable(buf,text.length)) {
        mogo_free(buf);
        if (text.more && text.length) { L.skip+=text.length; L.awaiting=true; }
        else if (++L.blanks>10) listen_fail(h,TTS_BAD_TEXT);
        else listen_step(h);
        return;
    }
    L.blanks=0;
    if (L.starting && !storage_session_valid(STORAGE_SD,h->session)) {
        mogo_free(buf);
        listen_close(h);
        return;
    }
    if (L.starting) tts_start_at(buf,text.length,L.resume);
    else tts_page_advanced(buf,text.length);
    L.starting=L.awaiting=false;
    L.resume=0;
    L.chapter_preview=false;
    L.chapter_retry=0;
    if (tts_busy() && !L.more && listen_text(h,buf,true,&text) && tts_text_speakable(buf,text.length))
        tts_prefetch_page(buf,text.length);
    else {
        // Let the current chapter start immediately, even on a cold card read.
        tts_prefetch_page(NULL,0);
        if (tts_busy() && !L.more) L.chapter_preview=listen_chapter(h,buf,false);
    }
    mogo_free(buf);
}
static void listen_tick(home_t *h) {
    if (!L.active) return;
    if (!home_reader_active() || !storage_card_io_available() || storage_card_session()!=h->session) {
        listen_close(h);
        return;
    }
    uint32_t now=native_ms();
    if (L.save_at && (int32_t)(now-L.save_at)>=0) listen_save();
    if (!tts_busy() && tts_voice()!=L.voice) tts_select_voice(L.voice);
    if (L.key && now-L.key_at>LISTEN_DOUBLE_MS && !native_input_pending()) {
        listen_volume(h,L.key==2);
        L.key=0;
    }
    if (L.minutes) {
        int32_t remaining=L.timer_at-now;
        if (remaining<=0) listen_timeout(h,false);
        else if (L.minutes!=(remaining+59999)/60000) {
            L.minutes=(remaining+59999)/60000;
            if (L.player && !L.locked) status_repaint(h);
        }
    }
    if (L.notice && native_elapsed(L.notice_at)>=2500) {
        L.notice=NULL;
        if (!L.locked) status_repaint(h);
    }
    mogo_position_t pos=h->settings.books->pos;
    mogo_type_t type=book_type(h);
    if (pos.chapter!=L.pos.chapter || pos.offset!=L.pos.offset) listen_restart(h,900);
    else if (L.style!=reader_engine_style_sig(&type,&h->typography.current,h->font_gen) && !h->dirty) {
        if (!listen_match(h)) listen_restart(h,400);
        else listen_mark(h);
    }
    tts_state_t state=listen_state();
    if (state!=L.last) {
        L.last=state;
        if (state==TTS_PAUSED && !L.paused) {
            L.paused=true;
            L.resume=tts_resume_offset();
            listen_unlock(h);
        }
        if (state==TTS_DONE || state>=TTS_BAD_TEXT) {
            if (state==TTS_DONE) L.skip=L.resume=0;
            else if (!L.error) L.resume=tts_resume_offset();
            listen_unlock(h);
            if (!L.player) listen_notice(reader_tts_status_text(state,false));
        }
        if (!L.locked) status_repaint(h);
    }
    if (L.chapter_retry && (int32_t)(now-L.chapter_retry)>=0 && !L.paused && !L.starting &&
        !L.awaiting && !tts_turn_due() && (state==TTS_LOADING || state==TTS_PLAYING) &&
        !h->dirty && !h->position_pending && !h->pressed && !h->action && !L.contact &&
        !h->failed && !h->display_failed && native_reader_clear() && !neighbor_interrupted(h)) {
        L.chapter_retry=0;
        char *buf=mogo_alloc(LISTEN_BYTES);
        if (buf) {
            L.chapter_preview=listen_chapter(h,buf,true);
            mogo_free(buf);
        }
    }
    if (L.paused || (!L.starting && !tts_turn_due())) return;
    if (L.starting && h->controls.timer.active) h->controls.timer=(rc_timer_t){0};
    if (L.starting && (tts_busy() || (int32_t)(now-L.start_at)<0)) return;
    if (h->position_pending || h->pressed || h->action || L.contact || h->display_failed ||
        h->failed || !h->available || !native_reader_clear() || (!home_tts_controls() && !listen_body(h)) ||
        (h->engine.valid && h->engine.page_index+1>=h->engine.page_count && re_chapter_pending(&h->engine.chapter))) {
        if (!L.blocked_at) L.blocked_at=now;
        else if (native_elapsed(L.blocked_at)>=30000) {
            listen_pause();
            listen_unlock(h);
            status_repaint(h);
        }
        return;
    }
    L.blocked_at=0;
    if (!L.starting && !L.awaiting) {
        if (!L.more) { listen_step(h); return; }
        L.skip+=L.length;
    }
    listen_supply(h);
}
#undef L
