// SPDX-License-Identifier: GPL-3.0-only
#include "mogo_native.h"
#include "tab_trace.h"
#include "touch_trace.h"
#include "app/reader_input.h"
#include "app/nav_theme.h"
#include "app/ui_keyboard.h"
#include "platform/epd_power.h"
#include "boards/controls/buttons.h"
#include <rtdevice.h>
#include <rthw.h>
#include "drv_touch.h"
#include <stdlib.h>

static rt_device_t touch;
static bool contact, held, moved;
static point_t first, last;
static uint32_t start;
static struct rt_messagequeue keys;
static uint32_t key_pool[64];
static volatile unsigned down;
static volatile uint32_t pressed_at;
static volatile bool consumed,locked;

/* The factory touch worker notifies after releasing its FIFO mutex. Consume
 * that record here so a synchronous LCD transfer cannot fill the 15-entry
 * device queue. Only the UI thread may dispatch, inspect pages, or draw. */
enum { SAMPLES=512, LIFT=UINT16_MAX, GAP=LIFT-1, SLOW=100, STALE=300,
       TAB_AGE=1500, TURN_AGE=200, SINGLE_TAP_AGE=250, LONG_FRAME=650, LONG_TAP_AGE=320,
       LONG_DISPATCH_AGE=340, TOUCH_HOLD=500, STALLED_FRAME=1500, RETRY_GAP=1000,
       RETRY_AGE=400, RETRY_DISPATCH_AGE=430, REVERSE_AGE=60 };
typedef struct {
    uint32_t ms;
    uint16_t x,y;
#ifdef MOGO_TOUCH_TRACE
    unsigned id;
#endif
} sample_t;
#ifdef MOGO_TOUCH_TRACE
static unsigned active_id;
#endif
static sample_t fifo[SAMPLES];
static volatile uint32_t head,tail;
static volatile bool lost,physical;
static bool isolate,cancelled,cut,roots,failed,limited;
static uint32_t cutoff,root_at,limit;
static touch_scope_t shown;
static struct { int direction; uint32_t begin,end; turn_window_t mode; } reserve;
/* A single finger still down at the presentation fence. Never forward its
 * coordinates to native_touch, even if the candidate is later cancelled. */
static struct { int direction; bool reverse; sample_t first; } turn_press;
/* A bottom-bar press first seen after a frame, still waiting for lift.
 * Never dispatch its coordinates to the content of the new page. */
static struct { bool active; sample_t first; } bar;
/* Retain only the endpoints of a possible horizontal gesture. No old
 * contact is ever dispatched as a tap, drag or hold on the next tab. */
static struct {
    bool ready,window,active;
    uint32_t since;
    sample_t first,last;
} swipe;

/* Only the UI drains records during registration. The worker takes over
 * once the initial FIFO is empty, without racing a second reader. */
static volatile bool priming,notified;
static bool collect(rt_device_t dev) {
    struct touch_message m;
    uint32_t now=native_ms();
    if (rt_device_read(dev,0,&m,1)!=1) return false;
    sample_t f={.ms=now,.x=GAP};
    if (m.event==TOUCH_EVENT_UP) f.x=LIFT;
    else if ((m.event==TOUCH_EVENT_DOWN || m.event==TOUCH_EVENT_MOVE) && m.x<WIDTH && m.y<HEIGHT) {
        f.x=m.x;
        f.y=m.y;
    }
    rt_base_t level=rt_hw_interrupt_disable();
    if (locked) {
        rt_hw_interrupt_enable(level);
        return true;
    }
#ifdef MOGO_TOUCH_TRACE
    f.id=touch_trace_receive(f.x==LIFT,!physical);
    if (!lost && head-tail>=SAMPLES) touch_trace_event(f.id,"overflow",0,0,head-tail);
#endif
    physical=f.x!=LIFT;
    if (head-tail>=SAMPLES) lost=true;
    else {
        fifo[head%SAMPLES]=f;
        head++;
    }
    rt_hw_interrupt_enable(level);
    return true;
}
static rt_err_t ready(rt_device_t dev,rt_size_t count)
{
    if (count) {
        rt_base_t level=rt_hw_interrupt_disable();
        bool defer=priming;
        if (defer) notified=true;
        rt_hw_interrupt_enable(level);
        if (!defer) collect(dev);
    }
    epd_power_notify();
    return RT_EOK;
}
static bool changed(touch_scope_t a,touch_scope_t b) {
    return a.layer!=b.layer || a.detail!=b.detail || a.layout!=b.layout ||
           a.keys_top!=b.keys_top || a.session!=b.session || a.blocked!=b.blocked || a.tab!=b.tab ||
           a.password_visible!=b.password_visible;
}
static void cancel_bar(void) {
    if (!bar.active) return;
    touch_trace_event(bar.first.id,"cancel",shown.tab,-1,native_ms()-bar.first.ms);
    bar.active=false;
    isolate=true;
}
static void cancel_turn(void) {
    reserve.direction=0;
    if (!turn_press.direction) return;
    touch_trace_event(turn_press.first.id,"cancel",turn_press.direction,0,native_ms()-turn_press.first.ms);
    turn_press.direction=0;
    isolate=true;
}
static void fence(touch_scope_t s,bool ok) {
    cancel_turn();
    if (swipe.active) {
        touch_trace_event(swipe.first.id,"cancel",shown.tab,-1,native_ms()-swipe.first.ms);
        isolate=true;
    }
    swipe.active=swipe.ready=swipe.window=false;
    cutoff=native_ms();
    cut=true;
    if (!ok || s.tab<0 || shown.session!=s.session) roots=false;
    if (ok && s.tab>=0 && !roots) { roots=true; root_at=cutoff; }
    if (contact && (!ok || changed(shown,s))) cancelled=true;
    if (!ok || s.capture || changed(shown,s)) cancel_bar();
    shown=s;
}
void native_input_barrier(void) {
    cancel_bar();
    fence(native_touch_scope(),!failed);
    if (contact) cancelled=true;
}
// After a successful opening frame only the originating finger can continue the pull.
void native_input_continue_pull(void) {
    if (!failed && contact && !cancelled) shown=native_touch_scope();
    native_input_frame(!failed,true);
}
void native_input_frame(bool success,bool whole) {
    touch_scope_t s=native_touch_scope();
    if (!success || failed || whole || changed(shown,s)) {
        bool settings=success && s.tab==3 && !s.blocked && !s.capture;
        bool continuing=settings && swipe.ready && shown.layer==s.layer && shown.session==s.session;
        uint32_t since=cutoff;
        fence(s,success);
        swipe.ready=settings;
        swipe.window=continuing;
        swipe.since=since;
    }
    failed=!success;
}
void native_turn_window(int direction,uint32_t start_ms,uint32_t finish_ms,turn_window_t mode) {
    if (failed || shown.blocked || shown.capture || shown.tab>=0 || !direction) return;
    reserve.mode=mode;
    reserve.direction=direction;
    reserve.begin=start_ms;
    reserve.end=finish_ms;
}
static bool far(point_t a,point_t b) {
    int dx=a.x-b.x,dy=a.y-b.y;
    return dx*dx+dy*dy>RC_SLOP*RC_SLOP;
}
static void cancel_touch(void) {
    bool active=contact;
    cancelled=contact=false;
    if (active) { isolate=true; native_touch(N_CANCEL,last); }
}
static void discard(const char *reason) {
    cancel_bar();
#ifdef MOGO_TOUCH_TRACE
    unsigned previous=contact?active_id:0;
    if (previous) touch_trace_event(previous,reason,shown.tab,-1,native_ms()-start);
    /* Snapshot before releasing any slots. The worker may append more. */
    uint32_t end=head;
    for (uint32_t i=tail;i!=end;i++) {
        sample_t f=fifo[i%SAMPLES];
        if (f.id!=previous) touch_trace_event(f.id,reason,shown.tab,-1,native_ms()-f.ms);
        previous=f.id;
    }
#else
    (void)reason;
#endif
    rt_base_t level=rt_hw_interrupt_disable();
    tail=head;
    lost=false;
    bool pressed=physical;
    rt_hw_interrupt_enable(level);
    cancel_touch();
    limited=false;
    roots=false;
    native_input_barrier();
    /* The queue reset may already have consumed the cancelled finger's lift. */
    isolate=pressed;
}
static void advance(void) {
    tail++;
    if (limited && tail==limit) limited=false;
}

#ifdef MOGO_READER_TOUCH_TRACE
/* Rejection is for the entire snapshot. Normal dispatch still decides each
 * contact. On success the last lift supplies the one replayed turn. */
static void trace_batch(uint32_t end,int direction,const char *reason) {
    unsigned previous=0;
    if (!reason) reader_touch=fifo[(end-1)%SAMPLES].id;
    for (uint32_t i=tail;i!=end;i++) {
        unsigned id=fifo[i%SAMPLES].id;
        if (id && id!=previous)
            touch_trace_event(id,reason?reason:id==reader_touch?"batch_replay":"batch_merged",
                              direction,end-tail,cutoff);
        previous=id;
    }
}
#define REJECT_BATCH(reason) do { trace_batch(end,direction,reason); return false; } while (0)
#else
#define REJECT_BATCH(reason) return false
#endif

/* A fresh lift can confirm either direction. A lift arriving after the
 * queue snapshot but stamped on the fence must not undo the last turn. */
static bool finish_turn_press(uint32_t end,uint32_t now) {
    sample_t first_down=turn_press.first;
    point_t a={first_down.x,first_down.y};
    int direction=turn_press.direction;
    while (tail!=end) {
        sample_t f=fifo[tail%SAMPLES];
        advance();
        if (f.x==LIFT) {
            turn_press.direction=0;
            if (tail!=end || (turn_press.reverse && (int32_t)(f.ms-cutoff)<=0) ||
                f.ms-first_down.ms>=TOUCH_HOLD || now-f.ms>STALE ||
                home_turn_intent(a,a,false)!=direction || lost || head!=end ||
                !home_replay_turn(direction)) {
                touch_trace_event(first_down.id,"cancel",direction,0,now-first_down.ms);
                return false;
            }
#ifdef MOGO_READER_TOUCH_TRACE
            reader_touch=first_down.id;
            reader_event("turn_lift",direction,0,now-f.ms);
#endif
            turn_input(TURN_TAP,first_down.ms,f.ms);
            epd_power_activity();
            return true;
        }
        point_t p={f.x,f.y};
        if (f.x==GAP || far(a,p) || f.ms-first_down.ms>=TOUCH_HOLD ||
            home_turn_intent(a,p,false)!=direction) {
            cancel_turn();
            return false;
        }
    }
    if (now-first_down.ms>=TOUCH_HOLD) cancel_turn();
    return true;
}

static bool wait_turn_lift(sample_t initial,int direction,int intent,uint32_t end,uint32_t now) {
    turn_press.first=initial;
    turn_press.direction=intent;
    turn_press.reverse=intent!=direction;
    advance();
    touch_trace_event(initial.id,"turn_wait",direction,intent,cutoff);
    return finish_turn_press(end,now);
}

/* A turn can cross a presentation only as a direction. Never inject an old
 * coordinate into the newly rendered page. A new touch wins over this slot. */
static bool reserved_turn(uint32_t end,uint32_t now) {
    if (turn_press.direction) return finish_turn_press(end,now);
    int direction=reserve.direction;
    reserve.direction=0;
    if (!direction || tail==end) return false;
    if (contact || isolate || limited)
        REJECT_BATCH(contact?"batch_contact":isolate?"batch_isolate":"batch_limited");
    sample_t initial=fifo[tail%SAMPLES];
    /* Don't intercept an ordinary post-frame down, a multi-contact batch
     * or a completed swipe. The latter still uses the original replay path. */
    if (initial.x<GAP && (int32_t)(initial.ms-reserve.begin)>0 &&
        (int32_t)(initial.ms-cutoff)<=0) {
        sample_t final=fifo[(end-1)%SAMPLES];
        if (final.x!=LIFT || (int32_t)(final.ms-cutoff)>0) {
            uint32_t i=tail+1;
            while (i!=end && fifo[i%SAMPLES].x!=LIFT) i++;
            if (i==end || i+1==end) {
                point_t p={initial.x,initial.y};
                int intent=home_turn_intent(p,p,false);
                if (!intent) REJECT_BATCH("batch_no_intent");
                return wait_turn_lift(initial,direction,intent,end,now);
            }
        }
    }
    point_t a={0},b={0};
    bool pressed=false,drag=false,single=true,taps=true;
    /* A slow image may span an initial tap and a much later retry. Only
     * accept two independent, completed taps with the same book intent. */
    bool stalled=reserve.end-reserve.begin>=STALLED_FRAME;
    bool retry=false;
    uint32_t began=0,lift=0,last_down=tail;
    for (uint32_t i=tail;i!=end;i++) {
        sample_t f=fifo[i%SAMPLES];
        if (f.x==GAP) REJECT_BATCH("batch_gap");
        if ((int32_t)(f.ms-reserve.begin)<=0) REJECT_BATCH("batch_early");
        if ((int32_t)(f.ms-cutoff)>0 || (int32_t)(f.ms-reserve.end)>0) REJECT_BATCH("batch_late");
        if (f.x==LIFT) {
            if (!pressed) REJECT_BATCH("batch_no_down");
            if (drag || i+1!=end) {
                if (drag && reserve.mode!=TURN_BATCH) REJECT_BATCH("batch_swipe");
                if (reserve.mode==TURN_SINGLE_TAP && (!stalled || retry)) REJECT_BATCH("batch_multi");
                if (drag) taps=false;
                single=false;
            }
            if (f.ms-began>=TOUCH_HOLD) REJECT_BATCH("batch_long");
            int intent=home_turn_intent(a,b,drag);
            /* A single deliberate reversal may end just before a normal
             * same-chapter scan returns. Never reverse on a burst, stale
             * release, swipe, boundary frame or ambiguous fence tick. */
            if (intent==-direction && single && !drag && i+1==end &&
                (reserve.mode==TURN_BATCH || reserve.mode==TURN_TAPS) &&
                reserve.end-reserve.begin>=500 && f.ms-began>=50 &&
                reserve.end-f.ms>0 && reserve.end-f.ms<=REVERSE_AGE && now-f.ms<=90)
                direction=intent;
            if (intent!=direction) REJECT_BATCH(intent?"batch_reverse":"batch_no_intent");
            lift=f.ms;
            pressed=false;
        } else {
            b=(point_t){f.x,f.y};
            if (!pressed) {
                /* A replayed frame needs distinct press/release edges. */
                if (reserve.mode==TURN_TAPS && i!=tail && f.ms==lift)
                    REJECT_BATCH("batch_multi");
                if (i!=tail && reserve.mode==TURN_SINGLE_TAP) {
                    if (f.ms-lift<RETRY_GAP) REJECT_BATCH("batch_multi");
                    retry=true;
                }
                a=b; began=f.ms; last_down=i; drag=false; pressed=true;
            }
            drag|=far(a,b);
        }
    }
    if (pressed) {
        /* A second finger-down may straddle the fence after one or more
         * complete taps. Validate the prefix, then wait for the last lift.
         * No previous contact may independently trigger another turn. */
        sample_t last=fifo[last_down%SAMPLES];
        if (retry || last_down==tail || !taps || drag || began==lift || lost || head!=end ||
            now-began>=TOUCH_HOLD || home_turn_intent(a,b,false)!=direction)
            REJECT_BATCH("batch_pressed");
#ifdef MOGO_READER_TOUCH_TRACE
        trace_batch(last_down,direction,"batch_merged");
#endif
        tail=last_down;
        return wait_turn_lift(last,direction,direction,end,now);
    }
    /* Only a single tap inside a measured long frame gets extra time.
     * Preserve the shorter window for ordinary frames, swipes and bursts. */
    bool long_tap=single && reserve.end-reserve.begin>=LONG_FRAME;
    unsigned age=retry?RETRY_AGE:long_tap?LONG_TAP_AGE:single?SINGLE_TAP_AGE:TURN_AGE;
    if (reserve.end-lift>age) REJECT_BATCH("batch_expired");
    if (now-lift>(retry?RETRY_DISPATCH_AGE:long_tap?LONG_DISPATCH_AGE:STALE)) REJECT_BATCH("batch_stale");
    if (lost) REJECT_BATCH("batch_overflow");
    if (head!=end) REJECT_BATCH("batch_new_input");
    if (!home_replay_turn(direction)) REJECT_BATCH("batch_denied");
    turn_input(drag?TURN_SWIPE:TURN_TAP,began,lift);
#ifdef MOGO_READER_TOUCH_TRACE
    trace_batch(end,direction,NULL);
#endif
    tail=end;
    epd_power_activity();
    return true;
}

#undef REJECT_BATCH

/* Only the last completed tab choice survives a backlog. Intervening
 * non-tab contacts still pass through the ordinary admission checks. */
static bool root_choice(uint32_t end,uint32_t now,int current) {
    if (!roots || current<0 || isolate || contact || swipe.active || tail==end) return false;
    sample_t f=bar.active?bar.first:fifo[tail%SAMPLES];
    int tab=nav_tab(f.x,f.y,f.x,f.y);
#ifdef MOGO_TOUCH_TRACE
    int target=tab;
    const char *invalid="moved";
#endif
    if (tab<0) return false;
    for (uint32_t i=bar.active?tail:tail+1;i!=end;i++) {
        sample_t next=fifo[i%SAMPLES];
        if (next.x==LIFT) {
            bool final=i+1==end;
            bar.active=false;
            do { advance(); } while (tail!=i+1);
            if (final && tab>=0 && tab!=current && !lost && head==end &&
                now-f.ms<=TAB_AGE && now-f.ms<now-root_at && next.ms-f.ms<TOUCH_HOLD) {
                epd_power_activity();
                tab_touch(f.id);
                tab_begin(current,tab,f.ms,next.ms,1);
                native_select_tab(tab);
            }
#ifdef MOGO_TOUCH_TRACE
            else {
                const char *reason=!final?"superseded":tab<0?invalid:tab==current?"same":
                    lost?"overflow":head!=end?"new_input":now-f.ms>TAB_AGE?"expired":
                    now-f.ms>=now-root_at?"session":"long";
                touch_trace_event(f.id,reason,current,target,now-f.ms);
            }
#endif
            return true;
        }
#ifdef MOGO_TOUCH_TRACE
        if (next.x==GAP) invalid="gap";
        else if (tab>=0 && nav_tab(f.x,f.y,next.x,next.y)!=tab) invalid="outside";
#endif
        if (next.x==GAP || far((point_t){f.x,f.y},(point_t){next.x,next.y}) ||
            nav_tab(f.x,f.y,next.x,next.y)!=tab) tab=-1;
    }
    /* Only rescue a start that the ordinary frame cutoff would reject.
     * A live press after the frame still follows normal gesture handling. */
    if (!bar.active) {
        if (tab<0 || tab==current || !cut || now-f.ms<now-cutoff ||
            now-f.ms>=now-root_at || now-f.ms>=TOUCH_HOLD || lost || shown.capture)
            return false;
        bar.first=f;
        bar.active=true;
        touch_trace_event(f.id,"wait_lift",current,tab,now-f.ms);
    } else if (tab<0 || now-f.ms>=TOUCH_HOLD) {
        touch_trace_event(f.id,tab<0?invalid:"long",current,target,now-f.ms);
        bar.active=false;
        isolate=true;
    }
    while (tail!=end) advance();
    return true;
}
static bool key_point(touch_scope_t s,sample_t f) {
    if (!s.keys_top || f.y<s.keys_top) return false;
    if (s.keys_top==440) return f.x>=36 && f.x<636 && f.y<840;
    return ui_keyboard_contains(f.x,f.y,s.keys_top);
}
static bool swipe_area(sample_t f) {
    return f.x<WIDTH && f.y>=32 && f.y<UI_NAV_TOUCH_TOP;
}
static void poll_touch(void) {
    touch_scope_t scope=native_touch_scope();
    if (changed(shown,scope)) fence(scope,!failed);
    if (scope.capture || down) cancel_turn();
    if (cancelled) {
        touch_trace_event(active_id,"cancel",scope.tab,-1,native_ms()-start);
        cancel_touch();
    }
    if (lost || failed || scope.blocked) {
        if (lost || contact || tail!=head || reserve.direction) discard(lost?"overflow":failed?"frame_block":"blocked");
        return;
    }
    rt_base_t level=rt_hw_interrupt_disable();
    uint32_t end=head;
    rt_hw_interrupt_enable(level);
    uint32_t now=native_ms();
    if (swipe.active && tail==end && now-swipe.first.ms>=TOUCH_HOLD) {
        touch_trace_event(swipe.first.id,"long",3,-1,now-swipe.first.ms);
        swipe.active=false;
        isolate=true;
    }
    if (bar.active && tail==end && now-bar.first.ms>=TOUCH_HOLD) cancel_bar();
    if (reserved_turn(end,now)) return;
    bool admitted=contact;
    bool slow=tail!=end && now-fifo[tail%SAMPLES].ms>SLOW;
    if (admitted && slow) { limited=true; limit=end; }
    while (tail!=end) {
        if (lost) { discard("overflow"); return; }
        if (root_choice(end,now,scope.tab)) {
            if (tail==end) return;
            continue;
        }
        sample_t f=fifo[tail%SAMPLES];
        bool restricted=limited;
        advance();
        if (swipe.active) {
            sample_t a=swipe.first,b=swipe.last;
            if (f.x==LIFT) {
                swipe.active=false;
                if (tail==end && head==end && !lost && scope.tab==3 && !scope.capture &&
                    f.ms-a.ms<TOUCH_HOLD && now-f.ms<=STALE) {
                    tab_begin(3,-1,a.ms,f.ms,1);
                    if (native_replay_settings_swipe((point_t){a.x,a.y},(point_t){b.x,b.y})) {
                        epd_power_activity();
                        touch_trace_event(a.id,"swipe_replay",3,-1,now-a.ms);
                        return;
                    }
                }
                touch_trace_event(a.id,"cutoff",3,-1,now-a.ms);
            } else if (!swipe_area(f) || f.ms-a.ms>=TOUCH_HOLD) {
                touch_trace_event(a.id,"cancel",3,-1,now-a.ms);
                swipe.active=false;
                isolate=true;
            } else swipe.last=f;
            continue;
        }
        if (f.x==GAP) {
            touch_trace_event(f.id,"gap",scope.tab,-1,now-f.ms);
            cancel_touch();
            isolate=true;
            continue;
        }
        if (f.x==LIFT) {
            isolate=false;
            if (!contact) continue;
            contact=false;
            epd_power_activity();
            bool late=f.ms-start>=TOUCH_HOLD && !held && !native_touch_scope().capture;
#ifdef MOGO_TOUCH_TRACE
#ifdef MOGO_READER_TOUCH_TRACE
            if (!late && !held && home_reader_active()) {
                reader_touch=active_id;
                reader_event("delivered",moved,0,now-f.ms);
            } else
#endif
            {
                int target=nav_tab(first.x,first.y,last.x,last.y);
                if (late || held || scope.tab<0 || target<0 || target==scope.tab)
                    touch_trace_event(active_id,late?"long":held?"held":scope.tab<0?"non_root":
                                      target<0?"outside":"same",scope.tab,target,now-start);
                else tab_touch(active_id);
            }
#endif
            if (!late && !held && scope.tab>=0)
                tab_begin(scope.tab,nav_tab(first.x,first.y,last.x,last.y),start,f.ms,0);
            if (!late && !held) turn_input(moved?TURN_SWIPE:TURN_TAP,start,f.ms);
            native_touch(late?N_CANCEL:N_UP,last);
            return;
        }
        if (isolate) continue;
        point_t p={f.x,f.y};
        if (!contact) {
            if (swipe.window && scope.tab==3 && !scope.capture && !restricted &&
                now-f.ms>=now-cutoff && now-f.ms<now-swipe.since &&
                now-f.ms<TOUCH_HOLD+STALE && swipe_area(f)) {
                swipe.active=true;
                swipe.first=swipe.last=f;
                touch_trace_event(f.id,"swipe_wait",3,-1,now-f.ms);
                continue;
            }
#ifdef MOGO_READER_TOUCH_TRACE
            if (home_reader_active()) touch_trace_event(f.id,"reader",restricted,cut,cutoff);
#endif
            bool keyboard=key_point(scope,f);
            slow|=now-f.ms>SLOW;
            if ((cut && now-f.ms>=now-cutoff) || now-f.ms>STALE ||
                (!keyboard && (restricted || (slow && admitted)))) {
                touch_trace_event(f.id,cut && now-f.ms>=now-cutoff?"cutoff":now-f.ms>STALE?"stale":
                                  restricted?"limited":"slow",scope.tab,nav_tab(p.x,p.y,p.x,p.y),now-f.ms);
                isolate=true;
                continue;
            }
            if (!keyboard) admitted=true;
            if (slow && admitted && tail!=end) { limited=true; limit=end; }
            epd_power_activity();
#ifdef MOGO_TOUCH_TRACE
            active_id=f.id;
            touch_trace_event(f.id,"admit",scope.tab,nav_tab(p.x,p.y,p.x,p.y),now-f.ms);
#endif
            first=last=p;
            contact=true;
            held=moved=false;
            start=f.ms;
            native_touch(N_DOWN,p);
        } else {
            epd_power_activity();
            last=p;
            moved|=far(first,p);
            native_touch(N_MOVE,p);
        }
        if (cancelled || changed(shown,native_touch_scope())) return;
    }
    if (contact && !held && !moved && native_elapsed(start)>=TOUCH_HOLD && tail==head && !lost) {
        held=true;
        native_touch(N_HOLD,last);
    }
}

static void button(buttons_key_t key,bool pressed)
{
    if (pressed) {
        /* Only the debounced ADC callback knows which PA34 key was pressed.
         * Consume the whole press, even if the UI resumes before release. */
        rt_base_t level=rt_hw_interrupt_disable();
        consumed=epd_power_transitioning();
        if (consumed && key==BUTTONS_KEY1) native_power_confirm_wake();
        if (locked && key!=BUTTONS_KEY1) consumed=true;
        pressed_at=native_ms();
        down=key;
        rt_hw_interrupt_enable(level);
    } else {
        if (down==(unsigned)key && !consumed) {
            uint32_t at=native_ms();
            rc_press_t event={key,at,at-pressed_at};
            rt_mq_send(&keys,&event,sizeof event);
        }
        down=0;
    }
    epd_power_notify();
}

bool native_input_init(void)
{
    priming=true;
    touch=rt_device_find("touch");
    if (!touch || rt_device_open(touch,RT_DEVICE_FLAG_RDONLY)!=RT_EOK ||
        rt_device_set_rx_indicate(touch,ready)!=RT_EOK ||
        rt_mq_init(&keys,"mkeys",key_pool,sizeof(rc_press_t),sizeof key_pool,RT_IPC_FLAG_FIFO)!=RT_EOK)
        return false;
    do {
        notified=false;
        while (collect(touch)) {}
        rt_base_t level=rt_hw_interrupt_disable();
        priming=notified;
        rt_hw_interrupt_enable(level);
    } while (priming);
    buttons_init(button);
    if (buttons_pressed()) consumed=true;
    return buttons_ready();
}

bool native_input_pending(void) {
    return turn_press.direction || bar.active || swipe.active || tail!=head || lost || keys.entry ||
           (down && !consumed);
}
/* The FIFO can be empty between DOWN and UP. A consumed contact is still
 * a reason to postpone cosmetic frames, but not foreground work. */
bool native_background_busy(void) {
    return contact || native_input_pending();
}
void native_input_clear(void)
{
    consumed=true;
    if (touch) {
        discard("clear");
        rt_mq_control(&keys,RT_IPC_CMD_RESET,RT_NULL);
    }
}

void native_input_lock(bool active)
{
    locked=active;
    if (active) {
        native_input_clear();
        /* The touch controller may suspend without sending a final lift. */
        physical=isolate=false;
    }
}

uint32_t native_input_delay(uint32_t delay)
{
    if (tail!=head || lost || cancelled || keys.entry) return 1;
    rt_base_t level=rt_hw_interrupt_disable();
    unsigned held_key=down;
    bool held_consumed=consumed;
    uint32_t held_at=pressed_at;
    rt_hw_interrupt_enable(level);
    if (held_key && !held_consumed) {
        bool reader=home_reader_active();
        if (reader && held_key!=1 && !home_reader_hold((int)held_key)) return 1;
        uint32_t limit=reader && held_key!=1?RC_HOLD_MS:3000u;
        uint32_t elapsed=native_elapsed(held_at);
        uint32_t rem=elapsed>=limit?1u:limit-elapsed;
        if (rem<delay) delay=rem;
    }
    return (turn_press.direction || bar.active || swipe.active || contact) && delay>25?25:delay;
}

void native_poll(void)
{
#ifdef MOGO_READER_TOUCH_TRACE
    reader_touch=0;
#endif
    turn_input(TURN_OTHER,0,0);
    bool reader=home_reader_active();
    rc_press_t event={0};
    if (rt_mq_recv(&keys,&event,sizeof event,0)!=RT_EOK) {
        rt_base_t level=rt_hw_interrupt_disable();
        uint32_t at=native_ms();
        if (down && !consumed) {
            if (reader && down!=1 && !home_reader_hold((int)down)) {
                event=(rc_press_t){down,pressed_at,0};
                consumed=true;
            } else if (at-pressed_at>=(reader && down!=1?RC_HOLD_MS:3000u)) {
                event=(rc_press_t){down,at,at-pressed_at};
                consumed=true;
            }
        }
        rt_hw_interrupt_enable(level);
    }
    if (event.key) {
        bool has_hold=reader && event.key!=1 && home_reader_hold((int)event.key);
        cancel_turn();
        epd_power_activity();
        int gesture=rc_click_event(event,reader,has_hold);
        turn_input(TURN_KEY,event.at-event.duration,event.at);
        native_key((int)event.key,gesture,event.at);
        return;
    }
    poll_touch();
}
