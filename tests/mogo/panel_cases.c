// SPDX-License-Identifier: GPL-3.0-only
/* Drive the native presenter with independent SDK, slider and power deadlines. */
#include "mogo_native.h"
#include "display/home_ripple.h"
bool home_reader_scan_begin(mogo_canvas_t *c) { (void)c; return false; }
void home_reader_scan_end(void) {  }
static ripple_direction_t staged,observed;
static bool staged_exit,observed_exit;
static const uint8_t *columns;
static bool observed_columns;
void epd_home_columns_stage(const uint8_t *bits) { columns=bits; }
static touch_scope_t scope={.tab=-1};
static bool queued;
bool native_background_busy(void) { return queued; }
static bool enabled=true;
void epd_home_ripple_stage(ripple_request_t request) {
    staged=request.direction;
    staged_exit=request.shelf_exit;
}
touch_scope_t native_touch_scope(void) { return scope; }
bool settings_home_ripple(void) { return enabled; }
#include "services/device_log.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef int rt_device_t,rt_err_t;
typedef uint32_t rt_tick_t;
enum { RT_EOK=0,RT_ENOSYS,RT_ERROR,RT_DEVICE_OFLAG_RDWR,RTGRAPHIC_CTRL_GET_INFO,
       RTGRAPHIC_CTRL_GET_BUSY,RTGRAPHIC_CTRL_SET_BUF_FORMAT,SF_GRAPHIC_CTRL_GET_DRAW_ERR,
       RTGRAPHIC_PIXEL_FORMAT_GRAY4,RT_TICK_PER_SECOND=1000,
       LCD_HOR_RES_MAX=684,LCD_VER_RES_MAX=1216 };
#define LCD_FB_USING_NONE
#define LCD_USING_EPD_E0470A03_V10_57
struct rt_device_graphic_info { int width,height; };
static unsigned now,busy_until,off_at,stop_at,draws,warm,errors,full,frames;
static uint32_t panel_full_stats;
static bool pending_full,reader_on,lock_on;
static bool pipe_running,fail_scan,timeout,last_ok;
static bool night,clean,observed_night,observed_clean;
void epd_reader_night_stage(bool enabled) { night=enabled; }
static rt_tick_t rt_tick_get(void) { return now; }
static void rt_thread_mdelay(int n) {
    now+=n;
    if (stop_at && now>=stop_at) { pipe_running=false; stop_at=0; }
}
static rt_device_t rt_device_find(const char *name) { return !strcmp(name,"lcd"); }
static int rt_device_open(int d,int flags) { assert(d && flags==RT_DEVICE_OFLAG_RDWR); return 0; }
static int rt_device_control(int d,int cmd,void *arg) {
    assert(d);
    switch(cmd) {
        case RTGRAPHIC_CTRL_GET_INFO: *(struct rt_device_graphic_info *)arg=(struct rt_device_graphic_info){684,1216}; break;
        case RTGRAPHIC_CTRL_SET_BUF_FORMAT: assert(now>=off_at && *(uint16_t *)arg==RTGRAPHIC_PIXEL_FORMAT_GRAY4); break;
        case RTGRAPHIC_CTRL_GET_BUSY: *(bool *)arg=now<busy_until; break;
        case SF_GRAPHIC_CTRL_GET_DRAW_ERR: *(uint8_t *)arg=timeout; timeout=false; break;
        default: assert(0);
    }
    return 0;
}
static mogo_rect_t sent;
static void set_window(int x,int y,int right,int bottom) {
    assert(!pipe_running && now>=busy_until && x>=0 && y>=0 && right<WIDTH && bottom<HEIGHT);
}
static void draw(const char *data,int x,int y,int right,int bottom) {
    set_window(x,y,right,bottom);
    sent=(mogo_rect_t){x,y,right-x+1,bottom-y+1};
    assert(data);
    if (now+150<off_at) ++warm;
    else if (now<off_at) now=off_at; /* Driver interlocks a discharge already underway. */
    observed_columns=columns!=NULL;
    if (columns) assert(columns==(const uint8_t *)data &&
        ((!x && !y && right==WIDTH-1 && bottom==HEIGHT-1) || scope.tab==3));
    observed=staged;
    observed_exit=staged_exit;
    observed_night=night;
    observed_clean=clean;
    ++draws;
    now+=340;
    last_ok=!fail_scan;
    if (last_ok && !timeout && pending_full) {
        ++panel_full_stats;
        pending_full=false;
    }
    off_at=now+400;
}
static const struct {
    void (*set_window)(int,int,int,int);
    void (*draw_rect)(const char *,int,int,int,int);
} ops={set_window,draw};
#define rt_graphix_ops(dev) (&ops)
#include "../../src/ui/native/panel.c"
#include "../../src/ui/native/edge_feedback.c"

bool board_pm_display_idle(void) { return now>=off_at && now>=busy_until && !pipe_running; }
bool epd_panel_last_frame_succeeded(void) { assert(!pipe_running && now>=busy_until); return last_ok; }
bool epd_display_pipe_active(void) { return pipe_running; }
static uint8_t shadow[MOGO_PIXELS/2];
static mogo_canvas_t injected={.bits=shadow};
static bool a2,decline,sync_failure;
static int temperature=23;
static unsigned keyboard_patches;
int epd_wave_get_temperature(void) { return temperature; }
bool epd_wave_direct_blocked(void) { return pending_full; }
bool epd_display_pipe_sync(uint32_t timeout_ms) {
    assert(timeout_ms==16);
    return pipe_running && !stop_at && !sync_failure;
}
bool epd_display_pipe_gray4_delta(const uint8_t *previous,const uint8_t *current,
                                  uint16_t x,uint16_t y,uint16_t r,uint16_t b) {
    assert(pipe_running && previous==window && previous!=current);
    assert(x<=r && r<WIDTH && y<=b && b<HEIGHT);
    unsigned changed=0;
    for (unsigned col=0;col<WIDTH;col++) for (unsigned j=0;j<HEIGHT/2;j++) {
        size_t pos=col*(HEIGHT/2)+j;
        if (previous[pos]==current[pos]) continue;
        assert(col>=x && col<=r && j*2>=y && j*2+1<=b);
        ++changed;
    }
    assert(changed);
    ++keyboard_patches;
    return true;
}
static unsigned sessions,poses;
bool epd_display_pipe_begin(uint8_t b,uint8_t w,uint8_t pre) {
    assert(!pipe_running);
    a2=!b && !w && !pre;
    if (!a2) assert(b==12 && ((w==14 && pre==2) || (w==12 && !pre)));
    if (decline) return false;
    ++sessions;
    poses=0;
    memset(shadow,0x77,sizeof shadow);
    pipe_running=true;
    return true;
}
void epd_display_pipe_l8_portrait(const uint8_t *p,uint32_t stride,uint16_t x,uint16_t y,uint16_t r,uint16_t b) {
    assert(pipe_running && p && x<=r && y<=b && r<WIDTH && b<HEIGHT);
    assert(stride==(unsigned)(r-x+1));
    if (a2) assert(x==r || y==b);
    else assert(!x && !y && r==3 && b==3);
    for (int j=y;j<=b;j++) for (int i=x;i<=r;i++) {
        uint8_t pixel=p[(j-y)*stride+i-x];
        if (a2) assert(pixel==0 || pixel==255);
        mogo_pixel(&injected,i,j,pixel>=128?15:0);
    }
}
void epd_display_pipe_commit(void) { assert(pipe_running); ++poses; }
void epd_display_pipe_request_stop(bool polish) { assert(polish); stop_at=now+12; }
static EpdDrawMode last_submitted_mode;
static unsigned submitted_modes;
void epd_wave_request_full(void) { ++full; pending_full=true; }
void epd_display_stage_frame(const uint8_t *phases,uint8_t count,epd_frame_transition_t transition) {
    assert(!phases && !count);
    clean=transition==EPD_FRAME_CLEAR_FIRST;
}
void epd_wave_submit_frame(EpdDrawMode mode) {
    if (mode==EPD_DRAW_MODE_FULL) pending_full=true;
    last_submitted_mode=mode;
    ++submitted_modes;
}
void epd_panel_get_stats(uint32_t *full_count,uint32_t *partial_count,uint32_t *error_count) {
    if (full_count) *full_count=panel_full_stats;
    if (partial_count) *partial_count=0;
    if (error_count) *error_count=0;
}
bool home_reader_active(void) { return reader_on; }
bool epd_lock_active(void) { return lock_on; }
void native_input_frame(bool ok,bool whole) { (void)whole; if (ok) ++frames; }
void device_log_event(device_event_t event,int a,int b,int c) {
    (void)a; (void)b; (void)c; assert(event==LOG_PANEL_FAILURE); ++errors;
}

int main(void) {
    static uint8_t bits[MOGO_PIXELS/2];
    mogo_canvas_t c;
    mogo_rect_t patch={0,0,4,4};
    assert(!mogo_devices_init() && mogo_canvas_init(&c,bits,sizeof bits));
    off_at=30; /* Factory INIT */
    assert(native_present(&c) && now==370 && !board_pm_display_idle());
    assert(observed_columns && !columns);
    assert(!c.dirty.w && native_present(&c) && draws==1 && frames==1);
    c.dirty=patch;
    busy_until=now+8;
    assert(!native_slider_buffer(patch));
    assert(native_present(&c) && now==718 && warm==1);
    assert(!observed_columns && !columns);
    assert(native_slider_buffer(patch) && native_slider_send(patch));
    c.dirty=patch;
    assert(native_present(&c) && now==1070 && warm==2 && !pipe_running);
    now+=300;
    c.dirty=patch;
    unsigned discharge_end=off_at;
    assert(native_present(&c) && now==discharge_end+340 && warm==2);
    for (int i=0;i<2;i++) {
        fail_scan=i==0;
        timeout=i==1;
        c.dirty=patch;
        unsigned good=frames;
        assert(!native_present(&c) && c.dirty.w==WIDTH && c.dirty.h==HEIGHT);
        assert(frames==good && !native_slider_buffer(patch));
        fail_scan=false;
        unsigned retry=off_at;
        assert(native_present(&c) && now==retry+340 && frames==good+1);
    }
    c.dirty=patch;
    int tabs[]={0,1,1,2,3,3,3,-1,0,1};
    ripple_direction_t expected[]={0,RIPPLE_RTL,0,RIPPLE_RTL,RIPPLE_RTL,RIPPLE_LTR,RIPPLE_RTL,0,0,0};
    for (unsigned i=0;i<sizeof tabs/sizeof *tabs;i++) {
        scope.tab=tabs[i]; scope.detail=1;
        enabled=i!=9;
        c.dirty=i==5 || i==6?(mogo_rect_t){36,164,612,922}:patch;
        assert(i==5 || i==6 ? native_present_settings_swipe(&c,i==6) : native_present(&c));
        assert(observed_columns==(i==5 || i==6) && !columns);
        assert(observed==expected[i] && staged==RIPPLE_OFF);
        assert(observed_exit==(i==3) && !staged_exit);
    }
    enabled=true;
    scope.tab=3;
    c.dirty=patch;
    assert(native_present(&c) && !observed_columns);
    c.dirty=(mogo_rect_t){36,164,612,922};
    assert(native_present(&c) && observed_columns && !observed && !columns);
    c.dirty=(mogo_rect_t){35,164,612,922};
    assert(native_present(&c) && !observed_columns);
    scope.tab=2; scope.detail=0;
    c.dirty=patch;
    assert(native_present(&c) && !observed);
    scope.tab=1;
    c.dirty=patch;
    assert(native_present(&c) && !observed);
    scope.tab=0;
    c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
    assert(native_present_reader_turn(&c,true) && observed==RIPPLE_RTL && !staged);
    assert(!observed_exit && !staged_exit);
    c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
    assert(native_present_reader_turn(&c,false) && observed==RIPPLE_LTR && !staged);
    scope.tab=0;
    c.dirty=patch;
    fail_scan=true;
    assert(!native_present(&c) && observed==0 && !staged);
    fail_scan=false;
    assert(native_present(&c) && !observed);
    c.dirty=patch;
    busy_until=now+5000;
    unsigned before=draws;
    assert(!native_present(&c) && draws==before && c.dirty.w==WIDTH);
    assert(errors==4 && full==4);
    assert(last_submitted_mode==EPD_DRAW_MODE_PARTIAL && submitted_modes==draws);

    /* Recover from the forced full refresh queued by the previous timeout. */
    busy_until=now;
    assert(native_present(&c) && native_full_refresh_count()==4);

    /* The power dialog only requests FAST for local feedback. */
    scope.tab=-1;
    c.dirty=(mogo_rect_t){56,432,572,140};
    assert(native_present_button(&c) && last_submitted_mode==EPD_DRAW_MODE_FAST);
    assert(sent.x==56 && sent.y==432 && sent.w==572 && sent.h==140);
    c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
    assert(native_present_button(&c) && last_submitted_mode==EPD_DRAW_MODE_PARTIAL);

    /* Partial, reader, lock, main-page, settings-tab and non-main system page
     * transitions never trigger automatic periodic full refreshes. */
    scope.tab=0;
    unsigned full_base=full, completed_base=native_full_refresh_count();
    for (int i=0;i<50;i++) {
        c.dirty=patch;
        assert(native_present(&c));
        c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
        assert(native_present_partial(&c));
    }
    assert(full==full_base && native_full_refresh_count()==completed_base);

    reader_on=true;
    for (int i=0;i<50;i++) {
        c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
        assert(native_present(&c));
    }
    assert(full==full_base);
    reader_on=false;
    lock_on=true;
    for (int i=0;i<20;i++) {
        c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
        assert(native_present(&c));
    }
    assert(full==full_base);
    lock_on=false;

    /* Every root destination shares the shelf exit. Include the first
     * settings page (detail zero) and distinguish the file hub from a list. */
    const int destinations[]={0,2,3};
    for (int mode=0;mode<2;mode++) {
        enabled=mode!=0;
        for (int i=0;i<50;i++) {
            scope.tab=(i&1)?destinations[(i/2)%3]:1;
            scope.detail=scope.tab==2;
            c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
            assert(native_present(&c));
            assert(observed_exit==(enabled && (i&1)) && !staged_exit);
            assert(full==full_base && native_full_refresh_count()==completed_base);
        }
    }

    /* A swipe still supplies direction even if the target isn't a root. */
    for (int detail=0;detail<=2;detail++) {
        scope.tab=1;
        c.dirty=patch;
        assert(native_present(&c) && !observed_exit);
        scope.tab=2;
        scope.detail=detail;
        native_gesture_swipe(-130);
        c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
        assert(native_present_partial(&c) && observed==RIPPLE_RTL);
        assert(observed_exit==(detail==1) && !staged_exit);
        c.dirty=patch;
        assert(native_present(&c) && !observed_exit && !observed);
    }

    enabled=true;
    scope.tab=3;
    for (int i=0;i<50;i++) {
        c.dirty=(mogo_rect_t){36,164,612,922};
        assert((i&1)?native_present_settings_swipe(&c,true):native_present_settings_tab(&c));
        assert(!observed_exit && !staged_exit);
        assert(full==full_base && native_full_refresh_count()==completed_base);
    }

    scope.tab=-1;
    for (int i=0;i<50;i++) {
        c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
        assert(native_present(&c));
        assert(full==full_base && native_full_refresh_count()==completed_base);
    }

    /* Whole app redraws can be tiny physical changes. Keep just one pipe
     * open until idle and repair the union, even after reverting a popup. */
    scope.tab=-1; scope.layer=0x82; scope.keys_top=560; scope.layout=3;
    c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
    assert(native_present(&c) && last_submitted_mode==EPD_DRAW_MODE_PARTIAL);
    unsigned opened=sessions, rendered=draws;
    assert(native_keyboard_ready(scope));
    for (unsigned i=0;i<12;i++) {
        now+=41;
        unsigned x=i%2?610:36,y=i%2?920:240;
        bits[x*(HEIGHT/2)+y/2]^=0xf0;
        c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
        assert(native_present(&c) && !c.dirty.w && pipe_running && !stop_at);
        assert(sessions==opened+1 && keyboard_patches==i+1 && draws==rendered);
        assert(!memcmp(window,bits,sizeof bits));
        assert(!native_slider_buffer(patch));
    }
    c.dirty=patch;
    assert(native_present(&c) && !c.dirty.w && keyboard_patches==12);
    now+=339;
    assert(native_keyboard_delay(900)==1 && native_keyboard_settle(&c) && pipe_running);
    now++;
    queued=true;
    assert(native_keyboard_delay(900)==16 && native_keyboard_settle(&c) && pipe_running);
    queued=false;
    assert(native_keyboard_delay(900)==0 && native_keyboard_settle(&c));
    assert(!pipe_running && draws==rendered+1 && last_submitted_mode==EPD_DRAW_MODE_PARTIAL);
    assert(sent.x<=36 && sent.y==240 && sent.x+sent.w>610 && sent.y+sent.h==922);
    assert(native_keyboard_delay(900)==900);
    bits[0]^=0x0f; c.dirty=patch;
    assert(native_present(&c) && pipe_running);
    scope.layout=4;
    c.dirty=(mogo_rect_t){24,560,636,510};
    assert(native_present(&c) && !pipe_running && !sent.x && !sent.y);
    temperature=9;
    assert(!native_keyboard_ready(scope));
    bits[1]^=0xff; c.dirty=patch;
    assert(native_present(&c) && !pipe_running && last_submitted_mode==EPD_DRAW_MODE_PARTIAL);
    temperature=23;
    decline=true;
    bits[1]^=0xff; c.dirty=patch;
    assert(native_present(&c) && !pipe_running);
    decline=false;
    bits[1]^=0xff; c.dirty=patch;
    assert(native_present(&c) && pipe_running);
    sync_failure=true;
    bits[1]^=0xff; c.dirty=patch;
    assert(native_present(&c) && !pipe_running && !c.dirty.w);
    sync_failure=false;
    bits[1]^=0xff; c.dirty=patch;
    assert(native_present(&c) && pipe_running);
    scope.password_visible=true;
    bits[2]^=0xff; c.dirty=patch;
    assert(!native_keyboard_ready(scope) && native_present(&c) && !pipe_running);
    assert(observed_columns && window[2]!=bits[2] && !keys.valid);
    scope.password_visible=false;
    bits[2]^=0xff; c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
    assert(native_present(&c) && native_keyboard_ready(scope));
    bits[1]^=0xff; c.dirty=patch;
    assert(native_present(&c) && pipe_running);
    pipe_running=false;
    last_ok=false;
    queued=true;
    assert(!native_keyboard_delay(900) && native_keyboard_settle(&c));
    queued=false;
    assert(observed_columns && sent.w==WIDTH && sent.h==HEIGHT && last_ok);
    assert(full==full_base+1 && native_full_refresh_count()==completed_base+1);
    full_base=full; completed_base=native_full_refresh_count();
    bits[1]^=0xff; c.dirty=patch;
    assert(native_present(&c) && pipe_running);
    epd_wave_request_full();
    assert(!native_keyboard_ready(scope));
    bits[1]^=0xff; c.dirty=patch;
    assert(native_present(&c) && !pipe_running && !pending_full);
    assert(full==full_base+1 && native_full_refresh_count()==completed_base+1);
    full_base=full; completed_base=native_full_refresh_count();
    bits[1]^=0xff; c.dirty=patch;
    assert(native_present(&c) && pipe_running);
    scope.keys_top=0; scope.layer=0x02; scope.layout=0;
    c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
    assert(native_present(&c) && last_submitted_mode==EPD_DRAW_MODE_PARTIAL);

    /* Explicit full refresh requests still execute and increment the completed count. */
    epd_wave_request_full();
    c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
    assert(native_present(&c));
    assert(full==full_base+1 && native_full_refresh_count()==completed_base+1);

    /* Direction staging alone adds no scan or pixel edits before the destination.
     * Test subpages (no tab), root changes in both directions and a small patch. */
    static uint8_t before_swipe[MOGO_PIXELS/2];
    for (int y=0;y<HEIGHT;y++) for (int x=0;x<WIDTH;x++)
        mogo_pixel(&c,x,y,(uint8_t)((x*3+y*5)&15));
    c.dirty=(mogo_rect_t){0};
    memcpy(before_swipe,bits,sizeof before_swipe);
    for (int i=0;i<5;i++) {
        scope.tab=i<2?-1:i%2;
        unsigned d0=draws,f0=frames;
        native_gesture_swipe(i%2?-130:130);
        assert(draws==d0 && !c.dirty.w && !memcmp(before_swipe,bits,sizeof before_swipe));
        c.dirty=i==1?patch:(mogo_rect_t){0,0,WIDTH,HEIGHT};
        assert(i==1?native_present_partial(&c):native_present(&c));
        assert(draws==d0+1 && frames==f0+1 && !c.dirty.w && !staged);
        assert(observed==(i%2?RIPPLE_RTL:RIPPLE_LTR));
        assert(observed_exit==(i==4) && !staged_exit);
        assert(last_submitted_mode==EPD_DRAW_MODE_PARTIAL);
        c.dirty=patch;
        assert(native_present(&c) && !observed && !observed_exit);
    }

    /* No direction leaks across an empty update, skipped page loop, disabled
     * effect, rotation, blocked input, pointer capture or keyboard update. */
    scope.tab=-1;
    for (int i=0;i<7;i++) {
        native_gesture_swipe(150);
        if (i==0) assert(native_present(&c));
        if (i==1) native_gesture_swipe(0);
        enabled=i!=2;
        c.rotation=i==3;
        scope.blocked=i==4;
        scope.capture=i==5;
        scope.keys_top=i==6?560:0;
        c.dirty=patch;
        assert(native_present(&c) && !observed);
        enabled=true;
        c.rotation=0;
        scope=(touch_scope_t){.tab=-1};
        c.dirty=patch;
        assert(native_present(&c) && !observed);
    }

    /* Reader turns own their direction. A failed destination retries without animation. */
    native_gesture_swipe(150);
    c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
    assert(native_present_reader_turn(&c,true) && observed==RIPPLE_RTL);
    unsigned f_before=full,d0=draws;
    native_gesture_swipe(-150);
    c.dirty=patch;
    fail_scan=true;
    assert(!native_present(&c) && observed==RIPPLE_RTL && !staged);
    fail_scan=false;
    assert(draws==d0+1 && full==f_before+1 && c.dirty.w==WIDTH && c.dirty.h==HEIGHT);
    assert(native_present(&c) && !observed && !pending_full);

    /* A failed shelf exit may have left a partial image. The retry must
     * recover from the physical baseline without the transition request. */
    scope.tab=1;
    c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
    assert(native_present(&c) && !observed_exit);
    scope.tab=0;
    c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
    fail_scan=true;
    assert(!native_present_partial(&c) && observed_exit && !staged_exit);
    fail_scan=false;
    assert(native_present(&c) && !observed && !observed_exit && !pending_full);
    scope.tab=-1;

    /* Each accepted edge cue shares one A2 session. Read the injected pixels
     * in logical coordinates to check both sides at every screen rotation. */
    for (unsigned rot=0;rot<4;rot++) for (int side=0;side<2;side++) {
        c.rotation=rot;
        int w=(rot&1)?HEIGHT:WIDTH,h=(rot&1)?WIDTH:HEIGHT;
        int cy=side?h-69:68;
        unsigned starts=sessions,base=draws,start=now;
        enabled=side!=0;
        edge_feedback_show(&c,side,side?h-1:1);
        native_gesture_swipe(side?-140:140);
        assert(sessions==starts+1 && edge_feedback_pending());
        mogo_canvas_t view=injected;
        view.rotation=rot;
        int widths[]={16,24,31,37,40,42};
        for (int i=0;i<6;i++) {
            if (i) {
                assert(edge_feedback_delay(250)==24 && edge_feedback_delay(1)==1);
                now+=23;
                assert(edge_feedback_step() && poses==(unsigned)i);
                ++now;
                assert(edge_feedback_step()==(i!=5));
            }
            assert(poses==(unsigned)i+1 && draws==base && sessions==starts+1);
            int depth=widths[i],tip=(depth+(depth+4)/5-1)/2;
            assert(mogo_gray(&view,side?w-1:0,cy)==15);
            assert(mogo_gray(&view,side?w-1-tip:tip,cy)==0);
            assert(mogo_gray(&view,side?w-depth:depth-1,cy)==0);
            assert(mogo_gray(&view,side?w-depth-1:depth,cy)==7);
            assert(mogo_gray(&view,side?w-1:0,cy+68)==7);
        }
        assert(now-start==120 && stop_at && !c.dirty.w && !memcmp(bits,before_swipe,sizeof shadow));
        if (side) c.dirty=patch;
        assert(native_present_partial(&c) && draws==base+1 && !pipe_running);
        assert(!edge_feedback_pending() && last_submitted_mode==EPD_DRAW_MODE_PARTIAL);
        assert(observed==(side && !rot?RIPPLE_RTL:RIPPLE_OFF));
        for (int y=0;y<HEIGHT;y++) for (int x=0;x<WIDTH;x++)
            if (mogo_gray(&injected,x,y)!=7)
                assert(x>=sent.x && x<sent.x+sent.w && y>=sent.y && y<sent.y+sent.h);
        if (side) assert(!sent.x && !sent.y);
    }
    c.rotation=0;
    enabled=true;
    uint8_t *strip=native_slider_buffer(patch);
    assert(strip);
    memset(strip,255,16);
    unsigned prior_sessions=sessions;
    assert(native_slider_send(patch) && !a2 && sessions==prior_sessions+1);
    strip[6]=127;
    strip[5]=128;
    assert(native_slider_send(patch) && sessions==prior_sessions+1 && poses==2);
    assert(mogo_gray(&injected,2,1)==0 && mogo_gray(&injected,1,1)==15);
    native_slider_stop();
    c.dirty=patch;
    assert(native_present(&c) && !pipe_running);
    unsigned starts=sessions;
    decline=true;
    assert(native_slider_buffer(patch) && !native_slider_send(patch));
    edge_feedback_show(&c,false,400);
    decline=false;
    c.dirty=patch;
    edge_feedback_show(&c,false,400);
    assert(!edge_feedback_pending() && sessions==starts && !pipe_running);
    assert(native_present(&c));
    assert(native_slider_buffer(patch) && native_slider_send(patch));
    edge_feedback_show(&c,true,400);
    assert(pipe_running && !a2 && !stop_at && !edge_feedback_pending());
    c.dirty=patch;
    assert(native_present(&c));
    edge_feedback_show(&c,false,400);
    now+=80;
    assert(edge_feedback_step() && poses==2 && edge_feedback_delay(200)==16);
    edge_feedback_stop();
    assert(!edge_feedback_step() && edge_feedback_pending());
    assert(native_present(&c) && !edge_feedback_pending() && sent.w==42 && sent.h==137);
    edge_feedback_show(&c,false,400);
    assert(edge_feedback_pending());
    now+=200;
    assert(!edge_feedback_step() && poses==2);
    fail_scan=true;
    assert(!native_present(&c) && !edge_feedback_pending() && pending_full);
    fail_scan=false;
    assert(native_present(&c) && !pending_full && !memcmp(bits,before_swipe,sizeof shadow));

    c.dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
    native_gesture_swipe(-120);
    assert(native_present_night_turn(&c) && observed_night && !observed && !observed_clean);
    assert(!night && !clean && last_submitted_mode==EPD_DRAW_MODE_PARTIAL);
    uint32_t prior=native_full_refresh_count();
    assert(native_present_night_clean(&c) && observed_clean && !observed_night && !observed);
    assert(sent.w==WIDTH && sent.h==HEIGHT && last_submitted_mode==EPD_DRAW_MODE_FULL);
    assert(!clean && native_full_refresh_count()==prior+1);
    fail_scan=true;
    unsigned attempts=draws;
    assert(!native_present_night_clean(&c) && observed_clean && !clean && pending_full);
    assert(draws==attempts+1 && native_full_refresh_count()==prior+1);
    fail_scan=false;
    assert(native_present(&c) && !observed_clean && !observed_night && !pending_full);
    assert(native_full_refresh_count()==prior+2);
    puts("PASS native panel: INIT, warm reuse, slider drain, discharge, scan/SDK failures, A2 edge animation, night turns and one-shot clean recovery");
}
