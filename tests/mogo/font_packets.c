// SPDX-License-Identifier: GPL-3.0-only
/* Exercise the wire consumer against a real SFNT, including split OUTPUTs. */
#include "font_packets.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static crf_status read_font(void *file,const crf_font_identity *id,uint32_t offset,
                            void *out,size_t n,size_t *read_out) {
    assert(offset<=id->file_size && n<=id->file_size-offset);
    assert(fseek(file,offset,SEEK_SET)==0);
    *read_out=fread(out,1,n,file);
    return *read_out==n?CRF_OK:CRF_IO_ERROR;
}
static void *allocate(void *ctx,size_t n) { (void)ctx; return malloc(n); }
static void release(void *ctx,void *p) { (void)ctx; free(p); }

static unsigned check(crf_context *face,crf_font_identity id,unsigned px) {
    font_command_t cmd={.header={.font=id,.style={.size_px=px},.count=FONT_BATCH,.request_id=3}};
    static const uint16_t text[]={0x4e00,0x4e8c,0x4e09,0x56db,0x4e94,0x516d,0x4e03,0x516b,
                                  0x4e5d,0x5341,0x4e2d,0x56fd,0x6587,0x5b57,0x9605,0x8bfb};
    for (unsigned i=0;i<FONT_BATCH;i++) cmd.codes[i].codepoint=text[i];
    if (px==32) cmd.codes[1].codepoint=0x10ffff;
    font_result_batch_t result={0};
    unsigned packets=0;
    while (result.received<FONT_BATCH) {
        uint8_t packet[EPD_FONT_PACKET_BYTES],pixels[EPD_FONT_PACKET_BYTES];
        unsigned first=result.received,left=FONT_BATCH-first;
        crf_glyph glyphs[FONT_BATCH];
        crf_result r;
        crf_status rc=crf_batch(face,&id,cmd.header.style,cmd.codes+first,left,1,glyphs,left,
                               pixels,sizeof packet-sizeof(epd_font_output_t)-left*sizeof(crf_glyph),&r);
        assert((rc==CRF_OUTPUT_FULL || rc==CRF_OK) && r.completed);
        unsigned n=r.completed*sizeof(crf_glyph);
        epd_font_output_t h={.version=EPD_FONT_VERSION,.bytes=sizeof h+n+r.bitmap_bytes,
            .request_id=3,.flags=r.completed==left?EPD_FONT_OUTPUT_FINAL:0,.first=first,
            .completed=r.completed,.total=FONT_BATCH,.bitmap_bytes=r.bitmap_bytes,
            .font=id,.style=cmd.header.style,.metrics=r.metrics};
        memcpy(packet,&h,sizeof h);
        memcpy(packet+sizeof h,glyphs,n);
        memcpy(packet+sizeof h+n,pixels,r.bitmap_bytes);
        assert(!font_packet_append(&result,&cmd,packet,h.bytes-1));
        cmd.header.font.generation++;
        assert(!font_packet_append(&result,&cmd,packet,h.bytes));
        cmd.header.font.generation--;
        cmd.header.style.size_px++;
        assert(!font_packet_append(&result,&cmd,packet,h.bytes));
        cmd.header.style.size_px--;
        epd_font_output_t bad=h;
        bad.flags^=EPD_FONT_OUTPUT_FINAL;
        memcpy(packet,&bad,sizeof bad);
        assert(!font_packet_append(&result,&cmd,packet,h.bytes));
        memcpy(packet,&h,sizeof h);
        crf_glyph invalid=glyphs[0];
        invalid.bitmap_offset=UINT32_MAX;
        memcpy(packet+sizeof h,&invalid,sizeof invalid);
        assert(!font_packet_append(&result,&cmd,packet,h.bytes));
        memcpy(packet+sizeof h,glyphs,n);
        assert(result.received==first && font_packet_append(&result,&cmd,packet,h.bytes));
        assert(!font_packet_append(&result,&cmd,packet,h.bytes));
        ++packets;
    }
    for (unsigned i=0;i<FONT_BATCH;i++) {
        crf_glyph g;
        crf_result r;
        uint8_t single[128*128];
        assert(crf_batch(face,&id,cmd.header.style,cmd.codes+i,1,1,&g,1,single,sizeof single,&r)==CRF_OK);
        assert(r.metrics.line_height-r.metrics.base_line==result.baseline);
        crf_glyph got=result.glyphs[i];
        if (px==32 && i==1) {
            assert((g.flags&CRF_GLYPH_MISSING) && !got.bitmap_size);
            continue;
        }
        assert(g.bitmap_size && !memcmp(single,result.pixels+got.bitmap_offset,g.bitmap_size));
        got.bitmap_offset=0;
        assert(!memcmp(&g,&got,sizeof g));
    }
    return packets;
}

static void plan_regression(void) {
    assert(font_plan_reserve(true,true)==3u*1024*1024);
    assert(font_plan_reserve(false,false)==2u*1024*1024);
    assert(font_plan_reserve(false,true)==1536u*1024);
    font_plan_t plan={0};
    font_plan_insert(&plan,'a',32);
    font_plan_insert(&plan,0x4e00,65);
    assert(!plan.count && !plan.px);
    font_plan_insert(&plan,0x4e00,48);
    font_plan_insert(&plan,0x4e01,32);
    font_plan_insert(&plan,0x4e00,48);
    assert(plan.count==1 && plan.px==48);
    for (unsigned i=0;i<40;i++) font_plan_insert(&plan,0x4e00+i,48);
    assert(plan.count==FONT_BATCH && plan.codes[FONT_BATCH-1]==0x4e00+FONT_BATCH-1);
}

int main(void) {
    plan_regression();
    FILE *file=fopen("font/MogoSC-Medium.ttf","rb");
    assert(file && !fseek(file,0,SEEK_END));
    crf_font_identity id={3,42,7,(uint32_t)ftell(file),0};
    crf_config cfg;
    crf_config_init(&cfg);
    cfg.read_at=read_font;
    cfg.read_user=file;
    cfg.alloc=allocate;
    cfg.free=release;
    crf_context *face;
    crf_result r;
    assert(crf_create(&cfg,&face)==CRF_OK && crf_open(face,&id,&r)==CRF_OK);
    assert(check(face,id,24)==1);
    check(face,id,32);
    check(face,id,38);
    assert(check(face,id,64)>1);
    crf_destroy(face);
    fclose(file);
    puts("PASS reader-font v3 single/multi-packet, rejection, missing fallback, 63 equivalent A8 glyphs and metrics");
}
