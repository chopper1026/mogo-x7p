// SPDX-License-Identifier: GPL-3.0-only
#include "tab_trace.h"
#include "touch_trace.h"
#ifdef MOGO_TAB_TRACE
#include <rtthread.h>
#include <string.h>

_Static_assert(RT_TICK_PER_SECOND==1000,"tab trace expects millisecond ticks");
/* One UI owner. LCD worker writes only during synchronous presentation.
 * Offset by one to distinguish an absent marker from a zero-ms interval. */
static struct {
    unsigned id,from,to,replay;
#ifdef MOGO_READER_TOUCH_TRACE
    unsigned contact;
#endif
    const char *settings;
    int turn;
#ifdef MOGO_TURN_TRACE
    edge_frame_t memory;
    unsigned format,cross,ripple,dark,cells,preview,steps,join,warmio,warm,neighbor,miss,resolve,fontio;
#endif
#ifdef MOGO_BOOK_TRACE
    unsigned book,resumed,retry,engine,dirty,failed,pending,unsaved,fontindex,fontreads;
    uint32_t elapsed[BT_COUNT],shown,ready;
#endif
    uint32_t down,hold,queue,overlap;
    uint32_t sub[TS_COUNT];
    unsigned tab_miss,tab_resolve,tab_fontio,tab_freads,extfont,zoom;
    unsigned stall_ms,stall_cause,stall_span,free_kb,col,rip,full_reason;
    volatile uint32_t at[TT_COUNT],mode,frames,skipped,scan,eof,power,commit;
    volatile int active;
} t;
typedef struct { uint32_t start,end; uint8_t cause; } stall_slot_t;
enum { STALL_RING=32 };
static stall_slot_t stalls[STALL_RING];
static unsigned stall_head;
static volatile uint32_t bg_mode,bg_frames,bg_scan;
static unsigned bg_w,bg_h,bg_full,bg_serial;
static int in_submit;
static uint32_t previous_start,previous_end;
static void emit(uint32_t now);
static unsigned serial,settings_serial;
static int settings_contact;
#ifdef MOGO_TOUCH_TRACE
static unsigned touch_id,next_touch;
static int pending;
void tab_touch(unsigned id) { next_touch=id; }
void tab_selected(int target) {
    if (t.active) touch_trace_event(touch_id,"selected",t.from,target,t.id);
}
void tab_check_pending(void) {
    if (t.active && !t.turn && !pending) {
        pending=1;
        touch_trace_event(touch_id,"pending",t.from,t.to,t.id);
    }
}
#endif

uint32_t tab_clock(void) { return rt_tick_get(); }

void tab_sub_add(enum tab_sub sub,uint32_t start)
{
    if (t.active && !t.turn && sub<TS_COUNT) t.sub[sub]+=rt_tick_get()-start;
}

void tab_stall_record(enum tab_stall_cause cause,uint32_t start)
{
    uint32_t now=rt_tick_get();
    if (cause>STALL_NONE && cause<STALL_COUNT && now-start>0)
        stalls[stall_head++%STALL_RING]=(stall_slot_t){start,now,(uint8_t)cause};
}

void tab_font(unsigned ms,int reading)
{
    if (!t.active || t.at[TT_SUBMIT]) return;
    if (!t.turn) {
        if (reading) { ++t.tab_freads; t.tab_fontio+=ms; }
        else { ++t.tab_miss; t.tab_resolve+=ms; }
    }
#ifdef MOGO_TURN_TRACE
    else {
        if (reading) t.fontio+=ms;
        else { ++t.miss; t.resolve+=ms; }
    }
#endif
}

void tab_full_reason(unsigned reason)
{
    if (t.active && !t.turn && !t.full_reason) t.full_reason=reason;
}

void tab_meta(unsigned free_kb,unsigned col,unsigned rip,unsigned extfont,unsigned zoom)
{
    if (!t.active || t.turn) return;
    t.free_kb=free_kb;
    t.col=col;
    t.rip=rip;
    t.extfont=extfont;
    t.zoom=zoom;
}

void tab_frame_rect(int w,int h,int full)
{
    bg_w=w>0?(unsigned)w:0;
    bg_h=h>0?(unsigned)h:0;
    bg_full=!!full;
}

void tab_begin(int from,int to,uint32_t down,uint32_t up,int replay)
{
#ifdef MOGO_TOUCH_TRACE
    if (t.active && !t.turn) touch_trace_event(touch_id,"replaced",t.from,t.to,t.id);
    touch_id=next_touch;
    next_touch=0;
    pending=0;
#endif
    t.active=0;
    /* Only switch_settings during this release can promote a non-nav
     * contact to a settings sample. Do not count ordinary item taps. */
    settings_contact=from==3 && to<0;
    if (!settings_contact && (from<0 || to<0 || from==to)) return;
    memset(&t,0,sizeof t);
    uint32_t now=rt_tick_get();
    t.down=down;
    t.hold=up-down;
    t.queue=now-up;
    if (previous_end-up<=t.queue) {
        uint32_t busy=previous_end-previous_start;
        t.overlap=busy<previous_end-up?busy:previous_end-up;
    }
    int32_t q=(int32_t)t.queue;
    if (q>0) {
        uint32_t by_cause[STALL_COUNT]={0},max_span[STALL_COUNT]={0};
        unsigned count=stall_head<STALL_RING?stall_head:STALL_RING;
        for (unsigned i=0;i<count;i++) {
            const stall_slot_t *s=&stalls[i];
            if (!s->cause || s->cause>=STALL_COUNT) continue;
            int32_t a=(int32_t)(s->start-up);
            int32_t b=(int32_t)(s->end-up);
            if (b<=a) continue;
            int32_t lo=a>0?a:0;
            int32_t hi=b<q?b:q;
            if (hi>lo) {
                by_cause[s->cause]+=(uint32_t)(hi-lo);
                uint32_t sp=(uint32_t)(b-a);
                if (sp>max_span[s->cause]) max_span[s->cause]=sp;
            }
        }
        unsigned best=0;
        for (unsigned c=1;c<STALL_COUNT;c++)
            if (by_cause[c]>by_cause[best]) best=c;
        if (best) {
            t.stall_cause=best;
            t.stall_ms=by_cause[best];
            t.stall_span=max_span[best];
        }
    }
    t.replay=replay;
    if (settings_contact) return;
    t.id=++serial;
    t.from=from;
    t.to=to;
    t.active=1;
    touch_trace_event(touch_id,replay?"replay":"request",from,to,t.id);
}

#ifdef MOGO_TURN_TRACE
/* Keep only the event delivered in this UI iteration. A timer turn has no contact. */
static struct { unsigned source; uint32_t down,up,delivered; } input;
void turn_input(unsigned source,uint32_t down,uint32_t up)
{
    input.source=source;
    input.down=down;
    input.up=up;
    input.delivered=rt_tick_get();
}

static void begin_reader(unsigned id,int next,int replay,unsigned format)
{
    if (!input.source) {
        uint32_t now=rt_tick_get();
        input.down=input.up=input.delivered=now;
    }
    memset(&t,0,sizeof t);
    t.id=id;
    t.turn=1;
    t.from=input.source;
    t.to=next;
    t.format=format;
    t.replay=replay;
    t.down=input.down;
    t.hold=input.up-input.down;
    t.queue=input.delivered-input.up;
    if (previous_end-input.up<=t.queue) {
        uint32_t busy=previous_end-previous_start;
        t.overlap=busy<previous_end-input.up?busy:previous_end-input.up;
    }
    input.source=0;
    t.active=1;
    tab_mark(TT_FETCH);
}
void turn_begin(int next,int replay,unsigned format)
{
    static unsigned turns;
    begin_reader(++turns,next,replay,format);
#ifdef MOGO_READER_TOUCH_TRACE
    if (t.from==TURN_TAP || t.from==TURN_SWIPE) {
        t.contact=reader_touch;
        reader_event("turn_request",next?1:-1,replay,t.id);
    }
#endif
}
#ifdef MOGO_BOOK_TRACE
void book_begin(int opening,unsigned route,unsigned format)
{
    static unsigned serials[2];
    begin_reader(++serials[!!opening],route,0,format);
    t.book=opening?1:2;
}
uint32_t book_clock(void) { return t.book?rt_tick_get():0; }
void book_accumulate(enum book_phase phase,uint32_t start)
{
    if (t.book) t.elapsed[phase]+=rt_tick_get()-start;
}
unsigned book_close_id(void) { return t.book==2?t.id:0; }
void book_journal_done(unsigned id,unsigned elapsed,unsigned wait,int ok) {
    rt_kprintf("JWRITE %u elapsed=%u wait=%u ok=%u\n",id,elapsed,wait,!!ok);
}
void book_font_index(unsigned percent) { if (t.book==1) t.fontindex=percent; }
void book_font_read(void) {
    if (t.book==1 && t.active && !t.at[TT_SUBMIT]) ++t.fontreads;
}
void book_retry(void) { if (t.book==1) t.retry=1; }
void book_loaded(int ok,unsigned format,int resumed,int engine)
{
    if (t.book!=1) return;
    if (!ok) { book_end(0,0); return; }
    t.format=format;
    t.resumed=resumed;
    t.engine=engine;
    tab_mark(TT_FETCHED);
}
void book_saved(int dirty,int failed,int pending)
{
    if (!t.book) return;
    t.dirty|=!!dirty;
    t.failed|=!!failed;
    t.pending|=!!pending;
}
void book_end(int success,int unsaved)
{
    if (!t.book) return;
    t.ready=rt_tick_get()-t.down;
    t.active=0;
    t.unsaved=!!unsaved;
    if (!success || !t.shown)
        rt_kprintf("%s %u incomplete=%u elapsed=%u\n",t.book==1?"OPEN":"CLOSE",
                   t.id,success?1u:2u,t.ready-t.hold);
    else emit(t.down+t.shown);
    t.book=0;
    t.turn=0;
}
#endif
void turn_preview(unsigned state)
{
    if (t.turn && t.active) t.preview=state;
}
void turn_memory(const edge_frame_t *frame)
{
    if (t.turn && t.active) t.memory=*frame;
}
void turn_worker(unsigned steps,unsigned join,unsigned warmio,unsigned warm)
{
    if (t.turn && t.active) { t.steps=steps; t.join=join; t.warmio=warmio; t.warm=warm; }
}
void turn_neighbor(unsigned hit)
{
    if (t.turn && t.active) t.neighbor=hit;
}
/* Count foreground resolution only. Font I/O is nested inside resolve. */
void turn_font(unsigned ms,int reading)
{
    if (!t.turn || !t.active || t.at[TT_SUBMIT]) return;
    if (reading) t.fontio+=ms;
    else { ++t.miss; t.resolve+=ms; }
}
void turn_mark(enum tab_marker marker)
{
    if (t.turn) tab_mark(marker);
}
void turn_target(int moved,int cross)
{
    if (!t.turn) return;
#ifdef MOGO_READER_TOUCH_TRACE
    if (t.contact) touch_trace_event(t.contact,moved?"turn_target":"no_move",cross,0,t.id);
#endif
    if (!moved) { t.active=0; return; }
    t.cross=cross;
    tab_mark(TT_FETCHED);
}
void turn_submit(int ripple,int dark,unsigned cells)
{
    if (t.turn && t.active) {
        t.ripple=ripple;
        t.dark=dark;
        t.cells=cells;
#ifdef MOGO_BOOK_TRACE
        if (t.book==2) t.cells=0;
#endif
        tab_mark(TT_PAINTED);
    }
}
#endif

void tab_settings_switch(unsigned from,unsigned to,int swipe)
{
    if (!settings_contact) return;
    settings_contact=0;
    t.settings=swipe?"SWIPE":"PREF";
    t.id=++settings_serial;
    t.from=from;
    t.to=to;
    t.active=1;
    tab_mark(TT_PAINT);
    tab_mark(TT_BODY);
}

void tab_mark(enum tab_marker marker)
{
    if (marker==TT_SUBMIT) { previous_start=rt_tick_get(); in_submit=1; bg_frames=0; }
    if (t.active && !t.at[marker]) t.at[marker]=rt_tick_get()-t.down+1;
}

void tab_stats(int mode,uint32_t frames,uint32_t skipped,uint32_t scan,
               uint32_t eof,uint32_t power,uint32_t commit)
{
    if (!t.active) {
        bg_mode=mode;
        bg_frames=frames;
        bg_scan=scan;
        return;
    }
    if (!t.at[TT_COPY]) return;
    t.mode=mode;
    t.frames=frames;
    t.skipped=skipped;
    t.scan=scan;
    t.eof=eof-t.down;
    t.power=power;
    t.commit=commit;
}

static uint32_t span(enum tab_marker a,enum tab_marker b)
{
    return t.at[a] && t.at[b]>=t.at[a]?t.at[b]-t.at[a]:0;
}

void tab_finish(int tab,int success)
{
    uint32_t now=rt_tick_get();
    previous_end=now;
    if (in_submit) {
        tab_stall_record(STALL_DISPLAY,previous_start);
        in_submit=0;
    }
    if (!t.active) {
        if (bg_frames) {
            rt_kprintf("FRAME %u tab=%d ok=%u full=%u mode=%u frames=%u scan=%u total=%u w=%u h=%u tick=%u\n",
                       ++bg_serial,tab,!!success,bg_full,(unsigned)bg_mode,(unsigned)bg_frames,
                       (unsigned)bg_scan,(unsigned)(now-previous_start),bg_w,bg_h,previous_start);
            bg_frames=0;
        }
        return;
    }
    t.active=0;
#ifdef MOGO_BOOK_TRACE
    /* The display has returned but opening also persists the confirmed
     * position. Delay all serial output until the controller finishes. */
    if (t.book) {
        if (success && t.frames && t.at[TT_SCAN] && t.at[TT_SUBMIT]) t.shown=now-t.down;
        return;
    }
#endif
#ifdef MOGO_READER_TOUCH_TRACE
    if (t.turn && t.contact)
        touch_trace_event(t.contact,!success?"display_error":!t.frames || !t.at[TT_SCAN]?"no_scan":"shown",
                          t.to,t.replay,t.id);
#endif
    if (!t.turn && !t.settings) touch_trace_event(touch_id,!success?"display_error":tab!=(int)t.to?"other_frame":
                      !t.frames || !t.at[TT_SCAN]?"no_scan":"shown",t.to,tab,t.id);
    if (!success || (!t.turn && tab!=(t.settings?3:(int)t.to)) || !t.frames || !t.at[TT_SCAN]) {
#ifdef MOGO_TURN_TRACE
        if (t.turn) rt_kprintf("TURN %u incomplete=%u\n",t.id,success?1u:2u);
#endif
        return;
    }
    emit(now);
}
static void emit(uint32_t now)
{
    const char *tag=t.turn?"TURN":t.settings?t.settings:"TAB";
#ifdef MOGO_BOOK_TRACE
    if (t.book) tag=t.book==1?"OPEN":"CLOSE";
#endif
    unsigned id=t.id;
    enum tab_marker lock_start=TT_FETCH;
#ifdef MOGO_BOOK_TRACE
    if (t.book==2) lock_start=TT_RESCAN;
#endif
    /* UART is deliberately last, outside all measured intervals. */
    rt_kprintf("%s %u src=%u dst=%u replay=%u hold=%u queue=%u busy=%u tick=%u\n",
               tag,id,t.from,t.to,t.replay,t.hold,t.queue,t.overlap,t.down);
    rt_kprintf("%s %u fetch=%u lock=%u init=%u data=%u paint=%u prep=%u body=%u\n",
               tag,id,span(TT_FETCH,TT_FETCHED),span(lock_start,TT_LOCK),span(TT_LOCK,TT_READY),
               span(TT_READY,TT_DATA),span(TT_PAINT,TT_SUBMIT),span(TT_BODY,TT_CONTENT),span(TT_CONTENT,TT_PAINTED));
    rt_kprintf("%s %u wait=%u pack=%u lcd=%u copy=%u wave=%u build=%u\n",
               tag,id,span(TT_SUBMIT,TT_PACK),span(TT_PACK,TT_SEND),span(TT_SEND,TT_COPY),
               span(TT_COPY,TT_COPIED),span(TT_COPIED,TT_BUILD),span(TT_BUILD,TT_BUILT));
    rt_kprintf("%s %u hist=%u lut=%u group=%u assign=%u map=%u phases=%u\n",
               tag,id,span(TT_BUILD,TT_HIST),span(TT_HIST,TT_LUT),span(TT_LUT,TT_GROUP),
               span(TT_GROUP,TT_ASSIGN),span(TT_ASSIGN,TT_MAP),span(TT_MAP,TT_PHASES));
    rt_kprintf("%s %u launch=%u rail=%u power=%u mode=%u frames=%u skip=%u commit=%u\n",
               tag,id,span(TT_BUILT,TT_SCAN),span(TT_POWER,TT_RAIL),t.power,t.mode,t.frames,t.skipped,t.commit);
    if (!t.turn) {
        rt_kprintf("%s %u filter=%u pause=%u clear=%u status=%u theme=%u nav=%u prime=%u\n",
                   tag,id,span(TT_DATA,TT_FETCHED),t.sub[TS_PAUSE],t.sub[TS_CLEAR],
                   t.sub[TS_STATUS],t.sub[TS_THEME],t.sub[TS_NAV],t.sub[TS_PRIME]);
        rt_kprintf("%s %u miss=%u resolve=%u fontio=%u freads=%u extfont=%u zoom=%u\n",
                   tag,id,t.tab_miss,t.tab_resolve,t.tab_fontio,t.tab_freads,t.extfont,t.zoom);
        rt_kprintf("%s %u stall=%u scause=%u sspan=%u free=%u col=%u rip=%u full=%u\n",
                   tag,id,t.stall_ms,t.stall_cause,t.stall_span,t.free_kb,t.col,t.rip,t.full_reason);
    }
#ifdef MOGO_TURN_TRACE
    if (t.turn && (!strcmp(tag,"TURN") || !strcmp(tag,"OPEN"))) {
        const edge_frame_t *m=&t.memory;
        rt_kprintf("%s %u need=%u cached=%u idleneed=%u idlecached=%u\n",
                   tag,id,m->scan.need,m->scan.cached,m->idle.need,m->idle.cached);
        rt_kprintf("%s %u before=%u after=%u current=%u other=%u returning=%u\n",
                   tag,id,m->before,m->after,m->current,m->scan.other,m->scan.returning);
        rt_kprintf("%s %u why=%u gate=%u mapfree=%u idlewhy=%u idlegate=%u idlemap=%u\n",
                   tag,id,m->scan.reason,m->scan.gate,m->scan.mapfree,
                   m->idle.reason,m->idle.gate,m->idle.mapfree);
    }
#ifdef MOGO_BOOK_TRACE
    if (t.book) {
        const uint32_t *v=t.elapsed;
        rt_kprintf("%s %u fmt=%u resumed=%u retry=%u engine=%u cells=%u miss=%u resolve=%u fontio=%u\n",
                   tag,id,t.format,t.resumed,t.retry,t.engine,t.cells,t.miss,t.resolve,t.fontio);
        rt_kprintf("%s %u recent=%u checkpoint=%u waitlock=%u flush=%u snippet=%u days=%u journal=%u\n",
                   tag,id,v[BT_RECENT],v[BT_CHECKPOINT],v[BT_WAIT],v[BT_FLUSH],v[BT_SNIPPET],v[BT_DAYS],v[BT_JOURNAL]);
        rt_kprintf("%s %u dirty=%u failed=%u pending=%u unsaved=%u post=%u ready=%u\n",
                   tag,id,t.dirty,t.failed,t.pending,t.unsaved,t.ready-t.shown,t.ready);
        if (t.book==1) {
            rt_kprintf("OPEN %u warmio=%u warm=%u join=%u\n",id,t.warmio,t.warm,t.join);
            rt_kprintf("OPEN %u fontindex=%u fontreads=%u\n",id,t.fontindex,t.fontreads);
            rt_kprintf("OPEN %u state=%u identify=%u progress=%u marks=%u source=%u zip=%u spine=%u nav=%u text=%u\n",
                       id,v[BT_STATE],v[BT_IDENTIFY],v[BT_PROGRESS],v[BT_MARKS],v[BT_SOURCE],
                       v[BT_ZIP],v[BT_SPINE],v[BT_NAV],v[BT_TEXT]);
            rt_kprintf("OPEN %u bind=%u excerpt=%u highlights=%u load=%u open=%u fonts=%u layout=%u\n",
                       id,v[BT_BIND],v[BT_EXCERPT],v[BT_HIGHLIGHTS],v[BT_ENGINE],
                       span(TT_DATA,TT_OPEN),span(TT_OPEN,TT_FONTS),span(TT_FONTS,TT_LAYOUT));
            rt_kprintf("OPEN %u locate=%u page=%u images=%u paper=%u finish=%u\n",id,
                       span(TT_LAYOUT,TT_PAGE),span(TT_PAGE,TT_IMAGES),span(TT_IMAGES,TT_CLOSE),
                       span(TT_CONTENT,TT_PAPER),span(TT_PAPER,TT_PAINTED));
        } else {
            rt_kprintf("CLOSE %u release=%u rescan=%u\n",id,v[BT_RELEASE],span(TT_RESCAN,TT_FETCHED));
        }
    } else
#endif
    if (t.turn) {
        rt_kprintf("TURN %u fmt=%u cross=%u ripple=%u dark=%u cells=%u paper=%u finish=%u preview=%u\n",
                   id,t.format,t.cross,t.ripple,t.dark,t.cells,span(TT_CONTENT,TT_PAPER),span(TT_PAPER,TT_PAINTED),t.preview);
        rt_kprintf("TURN %u warmio=%u warm=%u\n",id,t.warmio,t.warm);
        rt_kprintf("TURN %u steps=%u join=%u neighbor=%u miss=%u resolve=%u fontio=%u\n",
                   id,t.steps,t.join,t.neighbor,t.miss,t.resolve,t.fontio);
        rt_kprintf("TURN %u open=%u fonts=%u layout=%u locate=%u page=%u images=%u extra=%u\n",
                   id,span(TT_DATA,TT_OPEN),span(TT_OPEN,TT_FONTS),span(TT_FONTS,TT_LAYOUT),
                   span(TT_LAYOUT,TT_PAGE),span(TT_PAGE,TT_IMAGES),span(TT_IMAGES,TT_CLOSE),span(TT_CLOSE,TT_FETCHED));
    }
#endif
    rt_kprintf("%s %u submit=%u start=%u scan=%u eof=%u done=%u\n",
               tag,id,t.at[TT_SUBMIT]-1,t.at[TT_SCAN]-1,t.scan,t.eof,now-t.down);
}
#endif
