// SPDX-License-Identifier: GPL-3.0-only
/* Exercise the production phase generator against the actual A03 BIN. */
#include "display/home_ripple.h"
#include "display/reader_night.h"
#include "display/reader_polish.h"
#include "reference_waveform.h"
#include "epd_waveform.h"
#include "epd_waveform_bin_reader.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t bin[262144],mixed[MOGO_PIXELS];
static size_t length,base;
static uint32_t count,lut[256];
static int table_temperature;
static home_ripple_t ripple;
static unsigned word(size_t pos) {
    assert(pos+4<=length);
    return bin[pos]|bin[pos+1]<<8|bin[pos+2]<<16|(uint32_t)bin[pos+3]<<24;
}
int waveform_bin_reader_init(uint32_t capacity) {
    assert(length<=capacity && word(0)==0xe9d7ab1e);
    return 0;
}
uint32_t waveform_bin_reader_get_frames(int temp,WAVE_TABLE_MODE_T mode) {
    size_t at=word(12+8*mode);
    for (unsigned i=0;i<word(8+8*mode);i++,at+=16) {
        if (temp<(int32_t)word(at) || temp>=(int32_t)word(at+4)) continue;
        table_temperature=temp;
        base=word(at+12);
        count=word(at+8);
        assert(base+count*64<=length);
        return count;
    }
    assert(0);
    return 0;
}
void waveform_bin_reader_fill_lut(uint32_t *out,uint32_t frame) {
    assert(frame<count);
    for (unsigned p=0;p<256;p++)
        out[p]=((bin[base+frame*64+p/4]>>(6-2*(p%4)))&3u)<<3;
}

static void verify_exit(unsigned frames,const uint8_t actions[][256]) {
    unsigned erase_end=0;
    for (unsigned f=0;f<frames;f++)
        erase_end+=(actions[f][15]==2)-(actions[f][15]==1);
    assert(erase_end && erase_end<=frames-2);
    for (unsigned p=0;p<256;p++) {
        unsigned to=p&15,from=p>>4;
        unsigned black=0,white=0,old_black=0,old_white=0,last=0;
        for (unsigned f=0;f<frames;f++) {
            unsigned c=ripple.sequence[p][f];
            assert(c<=2);
            /* A matching net pulse count can still break a 9..14 paper
             * shadow where the old shelf switches between cover and gap. */
            if (from==to || to!=15) assert(c==actions[f][p]);
            if (c) last=f+1;
            black+=c==1;
            white+=c==2;
            old_black+=actions[f][p]==1;
            old_white+=actions[f][p]==2;
        }
        assert(white+old_black==black+old_white);
        if (from==to || to!=15) continue;
        assert(!black && white && last==erase_end);
        for (unsigned f=0;f<frames;f++)
            assert(ripple.sequence[p][f]==(f<last && f+white>=last?2:0));
    }
}
static void verify(ripple_direction_t dir,unsigned frames,bool shelf_exit) {
    ripple_request_t request={dir,shelf_exit};
    unsigned n=home_ripple_build(&ripple,mixed,request,frames,ref57_wave_fill_lut,lut);
    assert(n==frames+7);
    for (unsigned row=0;row<MOGO_WIDTH;row++) {
        unsigned band=(dir==RIPPLE_RTL?row:MOGO_WIDTH-1-row)*8/MOGO_WIDTH;
        for (unsigned y=0;y<MOGO_HEIGHT;y++) {
            unsigned i=row*MOGO_HEIGHT+y,p=mixed[i],slot=ripple.pixels[i];
            assert(slot==ripple.index[band][p]);
            if (p%17==0) assert(!slot);
            else {
                assert(slot && ripple.pair[slot]==ripple.representative[p]);
                if (p==15 || p==240) assert(ripple.delay[slot]==band);
            }
        }
    }
    /* Check the branch-free counters after grouping identical trains. */
    unsigned frequencies[8][256]={0};
    for (unsigned row=0;row<MOGO_WIDTH;row++) {
        unsigned b=(dir==RIPPLE_RTL?row:MOGO_WIDTH-1-row)*8/MOGO_WIDTH;
        for (unsigned y=0;y<MOGO_HEIGHT;y++) {
            unsigned p=mixed[row*MOGO_HEIGHT+y];
            if (p%17) ++frequencies[b][ripple.representative[p]];
        }
    }
    for (unsigned b=0;b<8;b++) for (unsigned p=0;p<256;p++)
        if (ripple.representative[p]==p) assert(frequencies[b][p]==ripple.frequency[b][p]);
    uint8_t actions[RIPPLE_LIMIT][256];
    for (unsigned f=0;f<frames;f++) {
        ref57_wave_fill_lut(lut,f);
        for (unsigned p=0;p<256;p++) actions[f][p]=lut[p]&3;
    }
    if (shelf_exit) verify_exit(frames,actions);
    for (unsigned b=0;b<8;b++) for (unsigned p=0;p<256;p++) {
        unsigned slot=ripple.index[b][p],delay=ripple.delay[slot];
        for (unsigned f=0;f<n;f++) {
            unsigned actual=(ripple.phases[f][slot/4]>>(2*(slot%4)))&3;
            unsigned expected=0;
            if (slot && f>=delay && f-delay<frames)
                expected=shelf_exit && (p&15)==15 ? ripple.sequence[p][f-delay] : actions[f-delay][p];
            assert(actual==expected);
        }
    }
}
static void verify_waveform_physics(int temp,unsigned frames) {
    if (frames>64) return;
    int net[16][16]={0};
    unsigned b_cnt[16][16]={0},w_cnt[16][16]={0};
    uint8_t seq[64][256];
    for (unsigned f=0;f<frames;f++) {
        ref57_wave_fill_lut(lut,f);
        for (unsigned p=0;p<256;p++) {
            unsigned c=lut[p]&3u;
            assert(c!=3u);
            seq[f][p]=(uint8_t)c;
            if (c==1u) { --net[p>>4][p&15]; ++b_cnt[p>>4][p&15]; }
            else if (c==2u) { ++net[p>>4][p&15]; ++w_cnt[p>>4][p&15]; }
        }
    }
    /* Strict zero-DC potential closure across all 256 pairs. */
    for (unsigned a=0;a<16;a++) {
        assert(!net[a][a] && !b_cnt[a][a] && !w_cnt[a][a]);
        for (unsigned b=0;b<16;b++)
            assert(net[a][b]==net[0][b]-net[0][a]);
    }
    assert(b_cnt[0][15]>=3u);
    /* No W->B->W black revival when landing on light-gray boxes (12..14);
     * all transitions preserve a trailing 0 V capacitor-discharge HOLD phase. */
    for (unsigned dst=0;dst<15;dst++) {
        for (unsigned src=0;src<16;src++) {
            if (src==dst) continue;
            unsigned p=(src<<4)|dst;
            assert(seq[frames-1][p]==0u);
            if (dst>=12) {
                bool seen_w=false;
                for (unsigned f=0;f<frames;f++) {
                    unsigned c=seq[f][p];
                    if (c==2u) seen_w=true;
                    else if (c==1u) assert(!seen_w);
                }
            }
        }
    }
    /* Room-temperature zones (18..38 C):
     * - light-gray boxes (12..14) match GL16 white lift with zero white ghosts
     * - dark/mid illustration pixels (0..11) from old black text (0->1..11) do a
     *   full W->B rail reset (>=11B) so old text leaves no bright ghost on art
     * - 15->0..11 keeps distinct M5 photographic gray steps
     * - 0..14->15 reaches strong white saturation without rapid ghosting. */
    if (temp>=18 && temp<38) {
        assert(w_cnt[15][14]>=10u);
        assert(w_cnt[0][14]==w_cnt[15][14] && w_cnt[4][14]==w_cnt[15][14]);
        assert(w_cnt[15][12]<w_cnt[15][13] && w_cnt[15][13]<w_cnt[15][14]);
        assert(b_cnt[14][0]==b_cnt[15][0] && b_cnt[14][4]==b_cnt[15][4]);
        for (unsigned dst=1;dst<12;dst++)
            assert(b_cnt[0][dst]>=11u && w_cnt[0][dst]>=11u);
        /* Verify 15->5, 15->6, 15->7 remain distinct factory M5 sequences. */
        bool diff56=false,diff67=false;
        for (unsigned f=0;f<frames;f++) {
            if (seq[f][0xf5]!=seq[f][0xf6]) diff56=true;
            if (seq[f][0xf6]!=seq[f][0xf7]) diff67=true;
        }
        assert(diff56 && diff67);
        assert(w_cnt[0][15]>=26u);
        for (unsigned a=0;a<12;a++) assert(w_cnt[a][15]>=23u);
        assert(w_cnt[12][15]>=19u && w_cnt[13][15]>=18u && w_cnt[14][15]>=14u);
        assert(b_cnt[14][15]<=7u);
        assert(net[14][15]>=8);
        for (unsigned a=0;a<15;a++)
            assert(seq[frames-1][(a<<4)|15]==0u && seq[frames-2][(a<<4)|15]==0u);
    }
}
static void verify_night(int temp,unsigned frames) {
    static uint8_t day[128][256];
    assert(frames>1 && frames<=128);
    int day_net=0;
    for (unsigned f=0;f<frames;f++) {
        ref57_wave_fill_lut(lut,f);
        for (unsigned p=0;p<256;p++) day[f][p]=lut[p]&3u;
        day_net+=(day[f][15]==2)-(day[f][15]==1);
    }
    epd_reader_night_stage(true);
    assert(!ref57_wave_prepare_mode(EPD_WAVE_GL16_FAST));
    assert(ref57_wave_get_frames()==frames);
    unsigned end=frames-(temp<9?1u:2u);
    bool topup=temp>=9;
    assert(ref57_wave_mode_partial_diag_zero(EPD_WAVE_GL16_FAST)==!topup);
    int pulses=0,net[256]={0};
    for (unsigned f=0;f<frames;f++) {
        ref57_wave_fill_lut(lut,f);
        unsigned white=lut[0x0f]&3u, black=lut[0xf0]&3u;
        bool drive=f>=end-(unsigned)day_net && f<end;
        assert(white==(drive?2u:0u) && black==(drive?1u:0u));
        bool reinforce=topup && f>=end-3u && f<end;
        assert((lut[0]&3u)==(reinforce?1u:0u));
        assert((lut[255]&3u)==(reinforce?2u:0u));
        if (white) ++pulses;
        for (unsigned p=0;p<256;p++) {
            unsigned code=lut[p]&3u;
            net[p]+=(code==2)-(code==1);
            if (temp<9 || (p!=0x0f && (!topup || (p!=0 && p!=255)))) assert(code==day[f][p]);
        }
    }
    assert(pulses>0 && pulses==day_net && net[0xf0]==-net[0x0f]);
    assert(net[0]==(topup?-3:0) && net[255]==-net[0]);
    if (temp>=21 && temp<38) assert(pulses==18);
    epd_reader_night_stage(false);
    assert(ref57_wave_mode_partial_diag_zero(EPD_WAVE_GL16_FAST));
    for (unsigned f=0;f<frames;f++) {
        ref57_wave_fill_lut(lut,f);
        for (unsigned p=0;p<256;p++) assert((lut[p]&3u)==day[f][p]);
    }
}

/* Check every turn past both the former 30-turn limit and 8-bit rollover.
 * Track each pixel separately. Opposite drives on other pixels do not cancel. */
static void verify_night_run(void) {
    ref57_wave_set_temperature(28);
    int background=0,foreground=0,stroke=0,erased=0;
    for (unsigned turn=0;turn<300;turn++) {
        epd_reader_night_stage(true);
        assert(!ref57_wave_prepare_mode(EPD_WAVE_GL16_FAST));
        unsigned frames=ref57_wave_get_frames();
        assert(frames==37 && !ref57_wave_mode_partial_diag_zero(EPD_WAVE_GL16_FAST));
        for (unsigned pass=0;pass<2;pass++) {
            /* Phase selection and physical scan must read the same LUT. */
            for (unsigned f=0;f<frames;f++) {
                ref57_wave_fill_lut(lut,f);
                unsigned b=lut[0]&3u,w=lut[255]&3u;
                bool tail=f>=frames-5 && f<frames-2;
                assert(b==(tail?1u:0u) && w==(tail?2u:0u));
                if (!pass) continue;
                unsigned old=lut[turn?0:0xf0]&3u;
                assert(old!=2u);
                erased-=old==1u;
                background-=b==1u;
                foreground+=w==2u;
                unsigned change=lut[turn%2?0x0f:0xf0]&3u;
                stroke+=(change==2)-(change==1);
            }
        }
        epd_reader_night_stage(false);
        assert(ref57_wave_mode_partial_diag_zero(EPD_WAVE_GL16_FAST));
        int dose=3*(int)(turn+1);
        assert(background==-dose && foreground==dose && stroke==(turn%2?0:-18));
        assert(erased==-18-3*(int)turn);
    }
}

/* A queued full scan or recovery must override the staged night turn. */
static void verify_night_recovery(void) {
    uint32_t normal[256];
    for (int mode=0;mode<=3;mode+=3) {
        assert(!ref57_wave_prepare_mode(mode));
        unsigned n=ref57_wave_get_frames();
        assert(n>0 && !ref57_wave_mode_partial_diag_zero(mode));
        for (unsigned f=0;f<n;f++) {
            ref57_wave_fill_lut(normal,f);
            epd_reader_night_stage(true);
            ref57_wave_fill_lut(lut,f);
            assert(!memcmp(normal,lut,sizeof normal));
            epd_reader_night_stage(false);
        }
    }
    ref57_wave_init();
    assert(!ref57_wave_prepare_mode(EPD_WAVE_GL16_FAST));
    verify_night(21,ref57_wave_get_frames());
}

static void verify_phase_bounds(unsigned frames) {
    assert(frames && ref57_wave_get_frames()==frames);
    const uint32_t invalid[]={frames,UINT32_MAX};
    for (unsigned i=0;i<2;i++) {
        memset(lut,0xff,sizeof lut);
        ref57_wave_fill_lut(lut,invalid[i]);
        for (unsigned p=0;p<256;p++) assert(lut[p]==0xff000000u);
    }
}

/* Reproduce a temperature request between phase trimming and scan. The raw
 * mode 4 table is only 29 phases, while the generated one contains 37. */
static void verify_temperature_latch(void) {
    static uint32_t expected[37][256];
    epd_wave_table();
    assert(epd_wave_get_temperature()==21 && epd_wave_get_tempzone()==8);
    epd_wave_submit_frame(EPD_DRAW_MODE_FULL);
    assert(epd_wave_prepare_frame(true)==62);
    epd_wave_finish_frame(NULL,0,true);
    for (int pass=0;pass<2;pass++) {
        int from=pass?28:21, to=pass?21:28;
        epd_wave_submit_frame(EPD_DRAW_MODE_PARTIAL);
        assert(epd_wave_prepare_frame(true)==37);
        assert(table_temperature==from && count==29);
        for (unsigned f=0;f<37;f++) epd_wave_table_fill_lut(expected[f],f);
        if (pass) epd_wave_set_tempzone(-1);
        else epd_wave_set_tempzone(10);
        assert(epd_wave_get_temperature()==to);
        assert(ref57_wave_polish_half_phases()==18);
        verify_phase_bounds(37);
        for (unsigned f=0;f<37;f++) {
            epd_wave_table_fill_lut(lut,f);
            assert(!memcmp(lut,expected[f],sizeof lut));
        }
        assert(epd_wave_continue_frame(5)==(pass?44:48));
        assert(table_temperature==from);
        assert(epd_wave_continue_frame(3)==41 && table_temperature==from);
        assert(epd_wave_continue_frame(0)==(pass?58:62));
        assert(table_temperature==from);
        epd_wave_finish_frame(NULL,0,true);
    }
    assert(epd_wave_get_tempzone()==8);
    const int modes[]={EPD_WAVE_TEXT,5,0,3,1,EPD_WAVE_DU_FAST,EPD_WAVE_A2_ULTRA};
    const unsigned lengths[]={48,48,62,41,20,17,11};
    for (unsigned i=0;i<sizeof modes/sizeof modes[0];i++) {
        assert(!ref57_wave_prepare_mode(modes[i]));
        verify_phase_bounds(lengths[i]);
    }
    epd_wave_set_temperature(28);
    assert(!ref57_wave_prepare_mode(EPD_WAVE_TEXT));
    verify_phase_bounds(44);
    epd_wave_set_temperature(16);
    assert(!ref57_wave_prepare_mode(EPD_WAVE_GL16_FAST));
    epd_wave_set_temperature(21);
    verify_phase_bounds(47);
    assert(!ref57_wave_prepare_mode(EPD_WAVE_GL16_FAST));
    verify_phase_bounds(37);
}

static void verify_submission_policy(void) {
    epd_wave_table();
    assert(!epd_wave_direct_blocked());
    epd_wave_set_mode(EPD_WAVE_GL16_FAST);
    assert(epd_wave_direct_blocked());
    epd_wave_set_mode(-1);
    assert(!epd_wave_direct_blocked());
    epd_wave_submit_frame(EPD_DRAW_MODE_PARTIAL);
    assert(epd_wave_direct_blocked() && epd_wave_prepare_frame(true)>0);
    assert(ref57_wave_get_selected_mode()==0);
    epd_wave_finish_frame(NULL,0,true);
    assert(!epd_wave_direct_blocked());
    epd_wave_request_full();
    assert(epd_wave_direct_blocked());
    epd_wave_submit_frame(EPD_DRAW_MODE_PARTIAL);
    assert(epd_wave_direct_blocked() && epd_wave_prepare_frame(false)>0);
    assert(ref57_wave_get_selected_mode()==0);
    epd_wave_finish_frame(NULL,0,true);
    epd_wave_submit_frame(EPD_DRAW_MODE_PARTIAL);
    assert(epd_wave_prepare_frame(false)==0 && !epd_wave_direct_blocked());
    epd_wave_submit_frame(EPD_DRAW_MODE_PARTIAL);
    assert(epd_wave_prepare_frame(true)>0);
    epd_wave_finish_frame(NULL,0,false);
    assert(epd_wave_direct_blocked());
    epd_wave_table();
}

static void verify_settle_aliases(int temp) {
    ref57_wave_set_temperature(temp);
    assert(!ref57_wave_prepare_mode(5));
    const uint8_t *map=epd_wave_gray_repaint_indices();
    for (unsigned f=0;f<ref57_wave_get_frames();f++) {
        uint32_t raw[256];
        waveform_bin_reader_fill_lut(raw,f);
        ref57_wave_fill_lut(lut,f);
        for (unsigned p=0;p<256;p++) {
            if (p%17==0) assert(!(lut[p]&3));
            else if ((p&15)!=15) {
                /* Calibrated erase can alter white targets. Every other
                 * transition must still reproduce the original BIN. */
                unsigned slot=map?map[p]:p;
                assert((slot&15)==(p&15) && (lut[slot]&3)==(raw[p]>>3));
            }
        }
    }
}

static void verify_reader_polish(int temp) {
    ref57_wave_set_temperature(temp);
    assert(!ref57_wave_prepare_mode(EPD_WAVE_GL16_FAST));
    if (ref57_wave_get_frames()<2u*ref57_wave_polish_half_phases()+1u)
        assert(!ref57_wave_prepare_mode(5));
    unsigned frames=ref57_wave_get_frames();
    /* Exhaust every white destination. No original pixel may see a
     * different pulse or a changed destination when freeing a slot. */
    epd_gray_dirty_t dirty={0};
    uint8_t pairs[128];
    for (unsigned i=0;i<128;i++) pairs[i]=(uint8_t)((i%15)*16+15);
    epd_gray_mark(&dirty,0);
    uint8_t slot=reader_polish_reserve(pairs,&dirty,frames,ref57_wave_fill_lut,lut);
    assert(!!slot==(temp>=16));
    for (unsigned f=0;f<frames;f++) {
        ref57_wave_fill_lut(lut,f);
        for (unsigned i=0;i<128;i++) {
            unsigned pair=(i%15)*16+15;
            assert(lut[pair]==lut[pairs[i]] && (pairs[i]&15)==15);
            if (i<64) assert(pairs[i]!=slot);
            else assert(pairs[i]==pair);
        }
    }
}

static void verify_reader_spans(void) {
    epd_gray_dirty_t dirty={0};
    memset(mixed,0xff,sizeof mixed);
    mogo_rect_t spans[]={{20,63,2,4},{0,0,1,1},{683,1215,1,1},{-1,5,4,6}};
    unsigned p=(MOGO_WIDTH-21)*MOGO_HEIGHT+63;
    mixed[p]=0xf0;
    mixed[p+1]=0x0f;
    mixed[p+2]=0xaa;
    /* Selection dismissal needs no erase mask. Probe without mutating the frame,
     * then test the actual transition bytes sent to the panel. */
    assert(!reader_polish_apply(spans,0,mixed,&dirty,0));
    assert(reader_polish_apply(spans,4,mixed,&dirty,0));
    assert(mixed[p+3]==0xff && epd_gray_find_block(&dirty,0,true)==EPD_GRAY_BLOCKS);
    /* The ordinary gray merge already marked both real transitions. */
    epd_gray_mark(&dirty,p);
    epd_gray_mark(&dirty,p+1);
    assert(reader_polish_apply(spans,4,mixed,&dirty,0xef)==7);
    assert(!reader_polish_apply(spans,4,mixed,&dirty,0));
    for (unsigned i=0;i<MOGO_PIXELS;i++) {
        unsigned x=MOGO_WIDTH-1-i/MOGO_HEIGHT,y=i%MOGO_HEIGHT;
        bool hit=(x==20 && y==66) || (x==21 && y>=63 && y<=66) ||
                 (!x && !y) || (x==683 && y==1215);
        uint8_t original=i==p?0xf0:i==p+1?0x0f:i==p+2?0xaa:0xff;
        assert(mixed[i]==(hit?0xef:original));
        if (hit) assert(epd_gray_find_block(&dirty,i/64,true)==i/64);
    }
    unsigned next=0,offset,length;
    while (epd_gray_next_span(&dirty,&next,&offset,&length))
        epd_gray_settle_span(mixed+offset,length);
    for (unsigned i=0;i<MOGO_PIXELS;i++)
        assert(mixed[i]==(i==p?0:i==p+2?0xaa:0xff));
}

int main(void) {
    FILE *file=fopen("src/boards/epd_e0470a03_57x/waveform/epd_waveform.bin","rb");
    assert(file);
    length=fread(bin,1,sizeof bin,file);
    fclose(file);
    verify_temperature_latch();
    verify_submission_policy();
    verify_reader_spans();
    verify_night_run();
    verify_night_recovery();
    memset(mixed,0,sizeof mixed);
    ripple_request_t exit_request={RIPPLE_RTL,true};
    assert(!home_ripple_build(NULL,mixed,exit_request,29,NULL,NULL));
    assert(!home_ripple_build(&ripple,mixed,exit_request,29,NULL,NULL));
    for (unsigned i=0;i<MOGO_PIXELS;i++) mixed[i]=i%256;
    int temps[]={-5,1,4,7,10,13,16,19,21,25,28,31,35,42};
    for (unsigned t=0;t<14;t++) {
        verify_settle_aliases(temps[t]);
        if (t>=4) verify_reader_polish(temps[t]);
        ref57_wave_set_temperature(temps[t]);
        assert(!ref57_wave_prepare_mode(EPD_WAVE_GL16_FAST));
        unsigned n=ref57_wave_get_frames();
        verify_night(temps[t],n);
        if (t<4) assert(!home_ripple_build(&ripple,mixed,exit_request,n,NULL,NULL));
        else {
            verify_waveform_physics(temps[t],n);
            verify(RIPPLE_RTL,n,true);
            verify(RIPPLE_RTL,n,false);
            verify(RIPPLE_LTR,n,true);
            verify(RIPPLE_LTR,n,false);
        }
    }
    memset(mixed,0xff,sizeof mixed);
    for (unsigned row=0;row<MOGO_WIDTH;row++) mixed[row*MOGO_HEIGHT]=0xf6;
    verify(RIPPLE_RTL,ref57_wave_get_frames(),false);
    for (unsigned b=0;b<8;b++) assert(ripple.delay[ripple.index[b][0xf6]]==b);
    puts("PASS ripple and night: 14 zones, 256 gray transitions, 300 night turns, continuous rails, recovery and daytime restoration");
    return 0;
}
