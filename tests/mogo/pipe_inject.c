// SPDX-License-Identifier: GPL-3.0-only
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "epd_gray_pixels.h"
#define PANEL_WIDTH EPD_GRAY_NATIVE_WIDTH
#define PANEL_HEIGHT EPD_GRAY_NATIVE_HEIGHT
#include "tiles.inc"

static uint8_t *mixed;
static pipe_tile_cache_t *pipe_tiles;
static epd_gray_dirty_t pipe_frame_dirty, pipe_dirty, sync_dirty, fast_polish_dirty, frame_dirty;
static uint32_t pipe_subframe, pipe_batch_birth_e, pipe_batch_birth_sf, pipe_active_until;
static uint32_t pipe_sweep_sf, pipe_last_retire_sf, pipe_last_commit_sf, pipe_retire_cursor;
static uint32_t pipe_ingest_busy, lut[256];
static uint8_t pipe_drive_b=12, pipe_drive_w=14, pipe_pre_b=2, present_pairs[256];
static bool pipe_active=true, pipe_closing, pipe_stop_req, pipe_abort_req, finishing, pipe_batch_open;
static bool pipe_vsync_ready=true, pipe_committed, pipe_waiting;
static bool fast_polish_pending, pipe_settle_pending, fast_polish_enabled = true;
static uint8_t mask[EPD_GRAY_COVERAGE_BYTES], *fast_erased_mask=mask;
enum { EPD_APP_PSRAM=1 };
static void *epd_app_alloc(size_t n,int pool) {
    assert(pool==EPD_APP_PSRAM);
    return malloc(n);
}
static void epd_app_free(void *p) { free(p); }
static void mpu_dcache_clean(const uint8_t *p,size_t n) {
    assert(p>=mixed && n<=EPD_GRAY_BYTES && p-mixed<=(ptrdiff_t)(EPD_GRAY_BYTES-n));
}
typedef int rt_base_t;
typedef uint32_t rt_tick_t;
enum { RT_EOK=0 };
static unsigned pipe_vsync,waits;
static bool timeout,closing_on_wait;
static rt_base_t rt_hw_interrupt_disable(void) { return 0; }
static void rt_hw_interrupt_enable(rt_base_t level) { assert(!level); }
static rt_tick_t rt_tick_from_millisecond(uint32_t ms) { return ms; }
static void rt_sem_release(unsigned *sem) { ++*sem; }
static void pipe_wake_producer(void);
static int rt_sem_take(unsigned *sem,rt_tick_t ticks) {
    if (ticks) {
        assert(pipe_waiting && !*sem);
        ++waits;
        if (timeout) return -1;
        if (closing_on_wait) pipe_closing=true;
        else ++pipe_subframe;
        pipe_wake_producer();
    }
    if (!*sem) return -1;
    --*sem;
    return RT_EOK;
}
#include "inject.inc"

static unsigned next_random(void)
{
    static uint32_t state = 12345;
    state = state * 1664525u + 1013904223u;
    return state >> 8;
}

static void verify_subframes(void)
{
    /* Test every legal birth across wrap for the native A2 and DU profiles.
     * Off-diagonal codes must stay distinct. */
    const uint8_t profiles[][3]={{4,7,3},{12,14,2},{16,18,2},{10,12,2}};
    for (unsigned i=0;i<sizeof(profiles)/sizeof(*profiles);i++) {
        pipe_drive_b=profiles[i][0]; pipe_drive_w=profiles[i][1]; pipe_pre_b=profiles[i][2];
        for (unsigned e=0;e<PIPE_EPOCHS;e+=2) {
            unsigned b=pipe_encode_b(e),w=pipe_encode_w(e);
            unsigned sb=pipe_encode_b(e+1),sw=pipe_encode_w(e+1);
            int charge=0,short_charge=0;
            for (unsigned age=0;age<PIPE_EPOCHS;age++) {
                pipe_fill_lut(e+age);
                for (unsigned g=0;g<256;g+=17) assert(!(lut[g]&3));
                assert((lut[b]&3)==(age<pipe_drive_b));
                assert((lut[w]&3)==(age<pipe_pre_b?1u:age<pipe_pre_b+pipe_drive_w?2u:0u));
                assert((lut[sb]&3)==(age<pipe_short_drive()));
                assert((lut[sw]&3)==(age<pipe_short_drive()?2u:0u));
                charge+=(lut[b]&3)==1;
                charge+=((lut[w]&3)==1)-((lut[w]&3)==2);
                short_charge+=((lut[sb]&3)==1)-((lut[sw]&3)==2);
            }
            assert(!charge && !short_charge);
            pipe_batch_birth_e=(e+4u)%PIPE_EPOCHS;
            mixed[0]=b; mixed[1]=w;
            assert(pipe_update_pixel(0,true,e,0,0,false));
            assert(pipe_update_pixel(1,false,e,0,0,false));
            assert(mixed[0]==pipe_encode_w(pipe_batch_birth_e+1));
            assert(mixed[1]==pipe_encode_b(pipe_batch_birth_e+1));
            uint8_t new_b=pipe_encode_b(pipe_batch_birth_e),new_w=pipe_encode_w(pipe_batch_birth_e);
            mixed[0]=b; mixed[1]=w;
            assert(pipe_update_pixel(0,true,(e+28)%PIPE_EPOCHS,new_b,new_w,false));
            assert(pipe_update_pixel(1,false,(e+28)%PIPE_EPOCHS,new_b,new_w,false));
            assert(mixed[0]==new_w && mixed[1]==new_b);
        }
    }
}

static void verify_keyboard_charge(void)
{
    static int8_t pulse[PIPE_EPOCHS][256];
    const uint8_t profiles[]={10,12,16};
    for (unsigned p=0;p<sizeof profiles;p++) {
        unsigned q=profiles[p];
        pipe_drive_b=pipe_drive_w=q;
        pipe_pre_b=0;
        for (unsigned sf=0;sf<PIPE_EPOCHS;sf++) {
            pipe_fill_lut(sf);
            for (unsigned i=0;i<256;i++) {
                pulse[sf][i]=((lut[i]&3)==1)-((lut[i]&3)==2);
                if (i%17==0) assert(!pulse[sf][i]);
            }
            for (unsigned e=0;e<PIPE_EPOCHS;e++) {
                int active=(sf+PIPE_EPOCHS-e)%PIPE_EPOCHS<q;
                assert(pulse[sf][pipe_encode_b(e)]==active);
                assert(pulse[sf][pipe_encode_w(e)]==-active);
            }
        }
        for (unsigned sf=0;sf<PIPE_EPOCHS;sf++) {
            unsigned now=sf+(sf&1u),birth=(now+2)%PIPE_EPOCHS;
            uint8_t b=pipe_encode_b(birth),w=pipe_encode_w(birth);
            for (unsigned g=0;g<16;g++) for (unsigned white=0;white<=1;white++) {
                int level=((15-g)*q+7)/15;
                if (g && level==(int)q) level--;
                if (g<15 && !level) level++;
                mixed[0]=g*17;
                pipe_update_pixel(0,white,sf,b,w,false);
                for (unsigned j=now;j<now+q+4;j++) {
                    level+=pulse[j%PIPE_EPOCHS][mixed[0]];
                    assert(level>=0 && level<=(int)q);
                }
                assert(level==(white?0:(int)q));
            }
            /* A key released before its first pulse has no drive to undo. */
            mixed[0]=b; mixed[1]=w;
            assert(pipe_update_pixel(0,true,sf,b,w,false) && mixed[0]==0xff);
            assert(pipe_update_pixel(1,false,sf,b,w,false) && !mixed[1]);
        }
        /* Alternating input/delete events include repeated and crossed
         * boundaries. Check every intermediate level, not only the sum. */
        for (unsigned phase=0;phase<2;phase++)
        for (unsigned on=1;on<=20;on++) for (unsigned off=1;off<=20;off++) {
            int level=0;
            unsigned tick=113+phase,applied=tick;
            mixed[0]=0xff;
            for (unsigned i=0;i<=20;i++) {
                unsigned now=tick+(tick&1u);
                while (applied<now) {
                    level+=pulse[applied++%PIPE_EPOCHS][mixed[0]];
                    assert(level>=0 && level<=(int)q);
                }
                if (i==20) break;
                unsigned birth=(now+2)%PIPE_EPOCHS;
                pipe_update_pixel(0,i&1u,tick%PIPE_EPOCHS,
                                  pipe_encode_b(birth),pipe_encode_w(birth),false);
                tick+=i==19?q+4:(i&1u)?off:on;
            }
            assert(!level);
        }
    }
}

static void verify_delta(void)
{
    pipe_drive_b=pipe_drive_w=12; pipe_pre_b=0;
    static uint8_t old[EPD_GRAY_BYTES/2],pixels[EPD_GRAY_BYTES/2];
    memset(mixed,0x77,EPD_GRAY_BYTES);
    memset(old,0x77,sizeof(old));
    memset(mask,0,sizeof(mask));
    memset(&fast_polish_dirty,0,sizeof(fast_polish_dirty));
    pipe_init_tiles_lazy();
    pipe_batch_open=pipe_committed=fast_polish_pending=false;
    pipe_subframe=117;
    assert(epd_display_pipe_sync(0) && !waits);
    /* A clipped pair in a dark column, a light gray and the last physical
     * column. A neighboring gray and both partners must remain untouched. */
    old[0]=0x07;
    mixed[683*1216+1]=0;
    old[683*608+32]=0x7f;
    mixed[64]=0xff;
    old[2*608+32]=0xee;
    mixed[(683-2)*1216+64]=mixed[(683-2)*1216+65]=0xee;
    memcpy(pixels,old,sizeof(pixels));
    pixels[0]=0xff; pixels[2*608+32]=0xff; pixels[683*608+32]=0x00;
    assert(!epd_display_pipe_gray4_delta(old,pixels,0,1,684,64));
    assert(epd_display_pipe_gray4_delta(old,pixels,0,1,683,64));
    epd_display_pipe_commit();
    assert(!pipe_ingest_busy && !pipe_batch_open && pipe_batch_birth_sf==120);
    assert(mixed[683*1216]==0x77 && mixed[683*1216+1]==pipe_encode_w(0));
    assert(mixed[683*1216+2]==0x77 && mixed[64]==pipe_encode_b(0) && mixed[65]==0x77);
    assert(mixed[(683-2)*1216+64]==pipe_remaining(true,118,1) && mixed[(683-2)*1216+65]==0xee);
    assert(!epd_display_pipe_sync(0));
    pipe_vsync=1; /* A stale wake must not authorize a new frame. */
    timeout=true;
    assert(!epd_display_pipe_sync(16) && !pipe_waiting && !pipe_vsync);
    timeout=false;
    assert(epd_display_pipe_sync(16) && pipe_subframe==118 && !pipe_waiting && waits==2);
    assert(epd_display_pipe_sync(16) && waits==2);
    pipe_last_commit_sf=pipe_subframe;
    closing_on_wait=true;
    assert(!epd_display_pipe_sync(16) && !pipe_waiting && !pipe_vsync);
    pipe_closing=closing_on_wait=false;
    pipe_retire_blocks(false,118);
    assert(mixed[64]==pipe_encode_b(0));
    pipe_subframe=148;
    pipe_retire_blocks(false,28);
    assert(!mixed[64] && mixed[683*1216+1]==0xff && mixed[(683-2)*1216+64]==0xff);
    assert(apply_fast_polish(0x3f)==1 && mixed[683*1216+1]==0x3f);
    assert(mixed[(683-2)*1216+64]==0xff && !fast_polish_pending);
    assert(!apply_fast_polish(0x3f));
}

static void verify_settle(void)
{
    uint8_t aliases[256];
    for (unsigned i=0;i<256;i++) aliases[i]=(uint8_t)i;
    /* A calibrated table reuses 7->3 to repaint 3->3 and aliases 7->3
     * to 6->3. Only the diagonal must be changed on the settle frame. */
    aliases[0x33]=0x73;
    aliases[0x73]=0x63;
    assert(pipe_repaint_map(aliases)==aliases);
    pipe_settle_pending=true;
    assert(!pipe_repaint_map(NULL));
    const uint8_t *map=pipe_repaint_map(aliases);
    for (unsigned i=0;i<256;i++) assert(map[i]==(i==0x73?0x63:i));
    assert(aliases[0x33]==0x73);
    pipe_settle_pending=false;
    memset(mask,0,sizeof(mask));
    memset(&pipe_dirty,0,sizeof(pipe_dirty));
    memset(&frame_dirty,0,sizeof(frame_dirty));
    memset(mixed,0xff,EPD_GRAY_BYTES);
    pipe_note_erase(0,32);
    pipe_note_erase(65,1);
    mixed[0]=0xfe;
    mixed[1]=0xf0;
    mixed[65]=0xf4;
    pipe_prune_erases();
    assert(fast_polish_pending && !apply_fast_polish(0));
    assert(apply_fast_polish(0x4f)==30);
    assert(mixed[0]==0x0e && mixed[1]==0xf0 && mixed[2]==0x4f && mixed[65]==4);
    assert(present_pairs[14] && present_pairs[4] && !fast_polish_pending);
    /* Reversed into black, and an interrupted scan with both polarities. */
    memset(mixed,0xff,128);
    mixed[1]=pipe_encode_b(0);
    pipe_note_erase(1,1);
    epd_gray_mark(&pipe_dirty,1);
    pipe_retire_blocks(true,0);
    pipe_prune_erases();
    assert(mixed[1]==0 && !fast_polish_pending && !mask[0]);
    pipe_abort_req=true;
    mixed[1]=pipe_encode_w(2);
    mixed[2]=pipe_encode_b(3);
    epd_gray_mark(&pipe_dirty,1);
    pipe_retire_blocks(true,0);
    pipe_abort_req=false;
    assert(mixed[1]==0xff && mixed[2]==0x88 && apply_fast_polish(0x4f)==1);
    fast_erased_mask=NULL;
    mixed[5]=0;
    assert(pipe_update_pixel(5,true,0,0,pipe_encode_w(2),false));
    assert(!fast_polish_pending && !apply_fast_polish(0x4f));
    pipe_batch_open=true;
    epd_gray_mark(&pipe_tiles->frame_dirty,5);
    pipe_finish_pixels();
    assert(mixed[5]==0x88 && pipe_settle_pending && pipe_abort_req);
    pipe_abort_req=pipe_batch_open=pipe_settle_pending=false;
    pipe_tiles=NULL;
    pipe_batch_open=true;
    mixed[511]=pipe_encode_b(6);
    epd_gray_mark(&pipe_frame_dirty,511);
    pipe_finish_pixels();
    assert(mixed[511]==0x88 && pipe_settle_pending && pipe_abort_req);
    pipe_abort_req=pipe_batch_open=pipe_settle_pending=false;
    fast_erased_mask=mask;
}

/* The final gray image alone cannot detect a black/white pulse on an old
 * shape. Check the transition bytes BEFORE they collapse to their targets. */
static void verify_native_release(void)
{
    enum { side=32 };
    static uint8_t black[side*PANEL_WIDTH/2],white[sizeof black];
    memset(white,0xff,sizeof white);
    fast_erased_mask=NULL;
    pipe_tiles=NULL;
    for (int path=0;path<2;path++) {
        bool slider=path==1;
        memset(mixed,0xff,EPD_GRAY_BYTES);
        pipe_drive_b=12;
        pipe_drive_w=slider?14:12;
        pipe_pre_b=slider?2:0;
        pipe_batch_open=pipe_abort_req=pipe_committed=pipe_settle_pending=false;
        pipe_active_until=pipe_last_retire_sf=pipe_sweep_sf=pipe_retire_cursor=0;
        pipe_prepare_buffers();
        pipe_init_tiles_lazy();
        for (int erase=0;erase<=1;erase++) {
            pipe_subframe=erase?24:1;
            if (slider)
                epd_display_pipe_l8_portrait(erase?white:black,side,0,0,side-1,side-1);
            else
                assert(epd_display_pipe_gray4_delta(erase?black:white,erase?white:black,
                                                     0,0,side-1,side-1));
            epd_display_pipe_commit();
            if (!erase) assert(mixed[(PANEL_HEIGHT-1)*PANEL_WIDTH]==pipe_encode_b(pipe_batch_birth_e));
        }
        pipe_subframe=pipe_active_until;
        pipe_finish_pixels();
        assert(!pipe_abort_req && pipe_settle_pending);
        unsigned first=(PANEL_HEIGHT-side)*PANEL_WIDTH;
        /* A genuine gray edge must keep its white source. The remaining
         * white area must stay on the HOLD diagonal through slot selection. */
        assert(epd_gray_store(mixed,&frame_dirty,first,14)==1);
        assert(!apply_fast_polish(0x4f));
        assert(!fast_polish_pending && !fast_erased_mask);
        for (unsigned x=0;x<side;x++) for (unsigned y=0;y<side;y++) {
            unsigned i=first+x*PANEL_WIDTH+y;
            assert(mixed[i]==(i==first?0xfe:0xff));
        }
        epd_app_free(pipe_tiles);
        pipe_tiles=NULL;
    }
    pipe_settle_pending=false;
    fast_erased_mask=mask;
}

static void verify_retirement(void)
{
    /* Dense starts, then nearly idle bursts. Walk beyond seven epoch wraps
     * with all 12,996 blocks dirty and the cursor away from the first one. */
    pipe_tiles=NULL;
    pipe_batch_open=pipe_committed=false;
    pipe_last_retire_sf=pipe_sweep_sf=pipe_subframe=0;
    pipe_drive_b=16; pipe_drive_w=18; pipe_pre_b=2;
    for (unsigned cycle=0;cycle<8;cycle++) {
        unsigned start=cycle*PIPE_EPOCHS;
        pipe_subframe=start;
        pipe_retire_cursor=EPD_GRAY_BLOCKS/2;
        memset(mixed,0xff,EPD_GRAY_BYTES);
        memset(&pipe_dirty,0,sizeof(pipe_dirty));
        pipe_open_batch();
        for (unsigned i=0;i<EPD_GRAY_BYTES;i+=EPD_GRAY_BLOCK_BYTES) {
            mixed[i]=pipe_encode_b(pipe_batch_birth_e+((i/EPD_GRAY_BLOCK_BYTES)&1u));
            epd_gray_mark(&pipe_frame_dirty,i);
        }
        epd_display_pipe_commit();
        for (unsigned sf=1;sf<=23;sf++) {
            pipe_subframe=start+sf;
            pipe_open_batch();
            epd_display_pipe_commit();
        }
        assert(mixed[0] && mixed[EPD_GRAY_BYTES-EPD_GRAY_BLOCK_BYTES]);
        pipe_subframe+=PIPE_IDLE_SUBFRAMES-1;
        pipe_open_batch();
        epd_display_pipe_commit();
        for (unsigned i=0;i<EPD_GRAY_BYTES;i+=EPD_GRAY_BLOCK_BYTES) assert(!mixed[i]);
        pipe_subframe+=PIPE_IDLE_SUBFRAMES-1;
        pipe_open_batch();
        epd_display_pipe_commit();
    }
    pipe_subframe=PIPE_MAX_SUBFRAMES-30;
    assert(!epd_display_pipe_sync(16));
}

int main(void)
{
    static pipe_tile_cache_t cache;
    static _Alignas(4) uint8_t reference[EPD_GRAY_BYTES], actual[EPD_GRAY_BYTES];
    static uint8_t pixels[EPD_GRAY_BYTES];
    epd_gray_dirty_t empty = {0};
    for (unsigned i = 0; i < sizeof(actual); ++i)
        actual[i] = reference[i] = (uint8_t)((next_random() & 15) * 17);
    pipe_init_tiles_lazy();
    pipe_tiles = &cache;
    memset(&cache, 0xab, sizeof(cache));
    pipe_init_tiles_lazy(); /* No mixed buffer is available during initialization. */
    for (unsigned i = 0; i < PIPE_TILE_COUNT; ++i) assert(cache.tag[i] == PIPE_TILE_UNKNOWN);
    assert(!memcmp(&cache.frame_dirty, &empty, sizeof(empty)));
    static uint8_t reference_mask[EPD_GRAY_COVERAGE_BYTES];
    for (unsigned n = 0; n < 1200; ++n) {
        unsigned x = next_random() % PANEL_HEIGHT, y = next_random() % PANEL_WIDTH;
        unsigned w = 1 + next_random() % 110, h = 1 + next_random() % 95;
        if (n % 3 == 0) { x &= ~31u; y &= ~31u; w = h = 64; }
        if (n < 4) { x = y = 0; w = PANEL_HEIGHT; h = PANEL_WIDTH; }
        if (x + w > PANEL_HEIGHT) w = PANEL_HEIGHT - x;
        if (y + h > PANEL_WIDTH) h = PANEL_WIDTH - y;
        if (n % 4 < 2) memset(pixels, n % 2 ? 255 : 0, w*h);
        else for (unsigned i = 0; i < w*h; ++i) pixels[i] = (uint8_t)next_random();
        for (int repeat = 0; repeat < 2; ++repeat) {
            pipe_subframe=(pipe_subframe+1u)%900u;
            pipe_batch_open=false;
            pipe_tiles = NULL;
            mixed = reference;
            fast_erased_mask=reference_mask;
            pipe_frame_dirty = empty;
            fast_polish_pending = false;
            epd_display_pipe_l8_portrait(pixels, w, x, y, x+w-1, y+h-1);
            bool polish = fast_polish_pending;
            epd_gray_dirty_t erased=fast_polish_dirty;
            fast_polish_dirty=empty;
            pipe_batch_open=false;
            pipe_tiles = &cache;
            mixed = actual;
            fast_erased_mask=mask;
            cache.frame_dirty = empty;
            fast_polish_pending = false;
            epd_display_pipe_l8_portrait(pixels, w, x, y, x+w-1, y+h-1);
            assert(!memcmp(actual, reference, sizeof(actual)));
            assert(!memcmp(&cache.frame_dirty, &pipe_frame_dirty, sizeof(empty)));
            assert(fast_polish_pending == polish);
            assert(!memcmp(mask,reference_mask,sizeof(mask)));
            assert(!memcmp(&erased,&fast_polish_dirty,sizeof(erased)));
            fast_polish_dirty=empty;
        }
    }
    verify_subframes();
    verify_keyboard_charge();
    verify_delta();
    verify_settle();
    verify_native_release();
    verify_retirement();
    puts("PASS Ring-LUT: 2400 cached/uncached frames, 2400 keyboard reversals of 10 cycles each, sync, GRAY4 deltas, selective polish and 8 dense cycles");
}
