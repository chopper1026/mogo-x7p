// SPDX-License-Identifier: GPL-3.0-only
/* Exercise the production phase generator against the actual A03 BIN. */
#include "display/home_ripple.h"
#include "reference_waveform.h"
#include "epd_waveform_bin_reader.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t bin[262144],mixed[MOGO_PIXELS];
static size_t length,base;
static uint32_t count,lut[256];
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

static void verify(ripple_direction_t dir,unsigned frames) {
    unsigned n=home_ripple_build(&ripple,mixed,dir,frames,ref57_wave_fill_lut,lut);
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
    for (unsigned b=0;b<8;b++) for (unsigned p=0;p<256;p++) {
        unsigned slot=ripple.index[b][p],delay=ripple.delay[slot];
        for (unsigned f=0;f<n;f++) {
            unsigned actual=(ripple.phases[f][slot/4]>>(2*(slot%4)))&3;
            unsigned expected=slot && f>=delay && f-delay<frames ? actions[f-delay][p] : 0;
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
int main(void) {
    FILE *file=fopen("src/boards/epd_e0470a03_57x/waveform/epd_waveform.bin","rb");
    assert(file);
    length=fread(bin,1,sizeof bin,file);
    fclose(file);
    ref57_wave_init();
    assert(!home_ripple_build(NULL,mixed,RIPPLE_RTL,29,NULL,NULL));
    assert(!home_ripple_build(&ripple,mixed,RIPPLE_RTL,29,NULL,NULL));
    for (unsigned i=0;i<MOGO_PIXELS;i++) mixed[i]=i%256;
    int temps[]={-5,1,4,7,10,13,16,19,22,25,28,31,35,42};
    for (unsigned t=0;t<14;t++) {
        ref57_wave_set_temperature(temps[t]);
        assert(!ref57_wave_prepare_mode(EPD_WAVE_GL16_FAST));
        unsigned n=ref57_wave_get_frames();
        if (t<4) assert(!home_ripple_build(&ripple,mixed,RIPPLE_RTL,n,NULL,NULL));
        else {
            verify_waveform_physics(temps[t],n);
            verify(RIPPLE_RTL,n);
            verify(RIPPLE_LTR,n);
        }
    }
    memset(mixed,0xff,sizeof mixed);
    for (unsigned row=0;row<MOGO_WIDTH;row++) mixed[row*MOGO_HEIGHT]=0xf6;
    verify(RIPPLE_RTL,ref57_wave_get_frames());
    for (unsigned b=0;b<8;b++) assert(ripple.delay[ripple.index[b][0xf6]]==b);
    puts("PASS ripple: 14 zones, 256 gray transitions, 8 bands, both directions and fallback");
    return 0;
}
