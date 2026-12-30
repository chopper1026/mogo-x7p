// SPDX-License-Identifier: GPL-3.0-only
#include "home_ripple.h"
#include "../../ui/native/tab_trace.h"
#include <string.h>

static unsigned band_at(unsigned row,ripple_direction_t dir) {
    /* Native row zero is the right edge of the portrait screen. */
    unsigned x=dir==RIPPLE_RTL?row:MOGO_WIDTH-1-row;
    return x*RIPPLE_BANDS/MOGO_WIDTH;
}

static int net_white(const uint8_t *sequence,unsigned frames) {
    int net=0;
    for (unsigned f=0;f<frames;f++)
        net+=(sequence[f]==2)-(sequence[f]==1);
    return net;
}

/* Align erasure of old covers only on pure white. Paper shadows need the
 * complete calibrated drive for each source gray, including the return
 * pulses. Equal net drive alone does not give equal optical density. */
static void soften_shelf_exit(home_ripple_t *r,unsigned frames) {
    int erase_end=net_white(r->sequence[0x0f],frames);
    if (erase_end<=0 || (unsigned)erase_end+2>frames) return;
    for (unsigned from=0;from<15;from++) {
        uint8_t *seq=r->sequence[(from<<4)|15];
        int lift=net_white(seq,frames);
        if (lift<=0 || lift>erase_end) continue;
        memset(seq,0,frames);
        memset(seq+erase_end-lift,2,lift);
    }
}

/* Share an LCDC slot only for bit-identical drive trains at this temperature.
 * Keep the real gray pairs in the panel shadow for subsequent updates. */
static void group_pairs(home_ripple_t *r,unsigned frames) {
    for (unsigned p=0;p<256;p++) {
        r->representative[p]=p;
        if (p%17==0) continue;
        for (unsigned q=1;q<p;q++) {
            if (q%17==0 || memcmp(r->sequence[p],r->sequence[q],frames)) continue;
            r->representative[p]=q;
            for (unsigned b=0;b<RIPPLE_BANDS;b++)
                r->frequency[b][q]+=r->frequency[b][p];
            break;
        }
    }
}

static unsigned distance(unsigned a,unsigned b) { return a>b?a-b:b-a; }

static void add_slot(home_ripple_t *r,unsigned slot,unsigned p,unsigned delay) {
    r->pair[slot]=p;
    r->delay[slot]=delay;
    for (unsigned b=0;b<RIPPLE_BANDS;b++) {
        uint8_t *current=&r->index[b][p];
        if (!*current || distance(delay,b)<distance(r->delay[*current],b)) *current=slot;
    }
}

/* The 16 equal pairs share HOLD, leaving room even in a dense image for
 * eight independent launches of both black/white transitions. Other grays
 * start with one slot per sequence. Spend spare slots where the most pixels
 * are furthest from their intended launch. Never shorten a drive train. */
static unsigned assign_slots(home_ripple_t *r) {
    unsigned slots=1;
    memset(r->index,0,sizeof r->index);
    r->delay[0]=0;
    for (unsigned p=1;p<256;p++) {
        if (p%17==0 || r->representative[p]!=p) continue;
        unsigned total=0,weighted=0;
        for (unsigned b=0;b<RIPPLE_BANDS;b++) {
            total+=r->frequency[b][p];
            weighted+=b*r->frequency[b][p];
        }
        if (!total) continue;
        if (p==r->representative[0x0f] || p==r->representative[0xf0]) {
            for (unsigned b=0;b<RIPPLE_BANDS;b++) add_slot(r,slots++,p,b);
        } else add_slot(r,slots++,p,(weighted+total/2)/total);
    }
    while (slots<256) {
        unsigned best=0,pair=0,delay=0;
        for (unsigned p=1;p<256;p++) {
            if (!r->index[0][p]) continue;
            for (unsigned b=0;b<RIPPLE_BANDS;b++) {
                unsigned d=distance(r->delay[r->index[b][p]],b);
                unsigned cost=r->frequency[b][p]*d*d;
                if (cost>best) { best=cost; pair=p; delay=b; }
            }
        }
        if (!best) break;
        add_slot(r,slots++,pair,delay);
    }
    for (unsigned b=0;b<RIPPLE_BANDS;b++)
        for (unsigned p=0;p<256;p++) r->index[b][p]=r->index[b][r->representative[p]];
    return slots;
}

/* Keep the two full-panel traversals optimized in size-oriented builds. */
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("O2")))
#endif
unsigned home_ripple_build(home_ripple_t *r,const uint8_t *mixed,ripple_request_t request,
                           unsigned frames,ripple_fill_t fill,uint32_t *lut) {
    ripple_direction_t dir=request.direction;
    if (!r || !frames || frames>RIPPLE_LIMIT-(RIPPLE_BANDS-1) ||
        (dir!=RIPPLE_RTL && dir!=RIPPLE_LTR)) return 0;
    memset(r->frequency,0,sizeof r->frequency);
    bool changed=false;
    for (unsigned row=0;row<MOGO_WIDTH;row++) {
        uint32_t *counts=r->frequency[band_at(row,dir)];
        for (unsigned y=0;y<MOGO_HEIGHT;y+=4) {
            uint32_t word;
            memcpy(&word,mixed+row*MOGO_HEIGHT+y,sizeof word);
            if (!(((word>>4)^word)&0x0f0f0f0fu)) continue;
            changed=true;
            /* A band fits in 1 KiB. Count all bytes of a mixed word
             * without four per-pixel branches, then discard HOLD bins. */
            ++counts[word&255u];
            ++counts[(word>>8)&255u];
            ++counts[(word>>16)&255u];
            ++counts[word>>24];
        }
    }
    for (unsigned b=0;b<RIPPLE_BANDS;b++)
        for (unsigned p=0;p<256;p+=17) r->frequency[b][p]=0;
    tab_mark(TT_HIST);
    if (!changed) return 0;
    for (unsigned f=0;f<frames;f++) {
        fill(lut,f);
        for (unsigned p=0;p<256;p++) r->sequence[p][f]=lut[p]&3u;
    }
    if (request.shelf_exit) soften_shelf_exit(r,frames);
    tab_mark(TT_LUT);
    group_pairs(r,frames);
    tab_mark(TT_GROUP);
    unsigned slots=assign_slots(r);
    tab_mark(TT_ASSIGN);
    for (unsigned row=0;row<MOGO_WIDTH;row++) {
        const uint8_t *map=r->index[band_at(row,dir)];
        unsigned base=row*MOGO_HEIGHT;
        for (unsigned y=0;y<MOGO_HEIGHT;y+=4) {
            uint32_t w,v=0;
            memcpy(&w,mixed+base+y,sizeof w);
            if (((w>>4)^w)&0x0f0f0f0fu) {
                v=map[w&255u]|((uint32_t)map[(w>>8)&255u]<<8)|
                  ((uint32_t)map[(w>>16)&255u]<<16)|((uint32_t)map[w>>24]<<24);
            }
            memcpy(r->pixels+base+y,&v,sizeof v);
        }
    }
    tab_mark(TT_MAP);
    unsigned ticks=frames+RIPPLE_BANDS-1;
    memset(r->phases,0,ticks*RIPPLE_LUT_BYTES);
    for (unsigned i=1;i<slots;i++) {
        const uint8_t *sequence=r->sequence[r->pair[i]];
        for (unsigned f=0;f<frames;f++)
            r->phases[f+r->delay[i]][i/4]|=sequence[f]<<(2*(i%4));
    }
    tab_mark(TT_PHASES);
    return ticks;
}
