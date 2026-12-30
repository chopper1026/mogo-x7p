// SPDX-License-Identifier: GPL-3.0-only
/* Model the endpoint scale supplied to EPIC. Deliberately allow partial DMA
 * output on failure. No target HAL or accelerator timings are simulated. */
#include "../../src/platform/epd_image.h"
#include "services/gallery.h"
#include "mogo_memory.h"
#include <assert.h>
#include <string.h>

static enum { BUSY, SAMPLE, BROKEN_STRIP, DRIFT } mode;
static unsigned calls;
bool epd_image_epic_gray_transform(const uint8_t *src,unsigned stride,
        unsigned cx,unsigned cy,unsigned cw,unsigned ch,uint8_t *dst,
        unsigned w,unsigned h,unsigned pitch,size_t bytes,bool packed,bool dither,
        bool (*cancel)(void *),void *ctx) {
    ++calls;
    assert(!packed && !dither && !cancel && !ctx && src && dst && cw+cx<=stride);
    assert(w>1 && h>1 && w==pitch && bytes==((pitch*h+31u)&~31u) && !((uintptr_t)dst&31u));
    if (mode==BUSY) { memset(dst,0,bytes/2); return false; }
    unsigned sx=(cw-1)*1024/(w-1),sy=(ch-1)*1024/(h-1);
    for (unsigned y=0;y<h;++y) {
        unsigned py=y*sy,fy=py%1024;
        const uint8_t *a=src+cx+(cy+py/1024)*stride;
        const uint8_t *b=fy?a+stride:a;
        for (unsigned x=0;x<w;++x) {
            unsigned px=x*sx,fx=px%1024,x0=px/1024,x1=x0+(fx!=0);
            unsigned u=a[x0]*(1024-fx)+a[x1]*fx,v=b[x0]*(1024-fx)+b[x1]*fx;
            uint8_t tone=(uint8_t)((u*(1024-fy)+v*fy+524288u)>>20);
            if (mode==BROKEN_STRIP && x==448) tone=255-tone;
            if (mode==DRIFT) tone+=8;
            dst[y*pitch+x]=tone;
        }
    }
    return true;
}

static void draw(unsigned which,cover_image_t im,mogo_canvas_t *c) {
    mogo_rect_t full={0,0,MOGO_WIDTH,MOGO_HEIGHT};
    assert(which==0?book_wallpaper_draw(&im,c,full,false):
        gallery_render(&im,c,full,which==1 || which==3,which==1));
    assert(c->dirty.w==MOGO_WIDTH && c->dirty.h==MOGO_HEIGHT);
}

void epic_scale_cases(void) {
    static uint8_t gray[MOGO_PIXELS],cpu[MOGO_PIXELS/2],gpu[MOGO_PIXELS/2];
    cover_image_t im={gray,513,741};
    for (unsigned y=0;y<im.height;y++) for (unsigned x=0;x<im.width;x++)
        gray[y*im.width+x]=(uint8_t)(20+x/6+y/7);
    mogo_canvas_t a,b;
    assert(mogo_canvas_init(&a,cpu,sizeof cpu) && mogo_canvas_init(&b,gpu,sizeof gpu));
    for (unsigned k=0;k<4;++k) {
        calls=0;
        mode=BUSY;
        draw(k,im,&a);
        assert(calls==1);
        mode=SAMPLE;
        draw(k,im,&b);
        assert(calls==2 && memcmp(gpu,cpu,sizeof cpu));
        unsigned changed=0;
        for (unsigned i=0;i<MOGO_PIXELS;i++) {
            unsigned shift=(i%2)*4;
            int delta=((gpu[i/2]>>shift)&15)-((cpu[i/2]>>shift)&15);
            assert(delta>=-1 && delta<=1);
            changed+=delta!=0;
        }
        assert(changed<MOGO_PIXELS/100);
        mode=BROKEN_STRIP;
        draw(k,im,&b);
        assert(calls==3 && !memcmp(gpu,cpu,sizeof cpu));
        mode=DRIFT;
        draw(k,im,&b);
        assert(calls==4 && !memcmp(gpu,cpu,sizeof cpu));
        mode=SAMPLE;
        mogo_host_available=2u*1024u*1024u;
        draw(k,im,&b);
        assert(calls==4 && !memcmp(gpu,cpu,sizeof cpu));
        mogo_host_available=SIZE_MAX;
    }
    calls=0;
    b.rotation=2;
    draw(1,im,&b);
    b.rotation=0;
    draw(2,(cover_image_t){gray,MOGO_WIDTH,MOGO_HEIGHT},&b);
    draw(1,(cover_image_t){gray,64,64},&b);
    assert(gallery_render(&im,&b,(mogo_rect_t){1,2,50,51},true,true));
    assert(!calls);
    /* On high-contrast lines the endpoint and center samplers diverge.
     * A successful DMA must still fall back to the center-aligned CPU. */
    for (unsigned y=0;y<im.height;y++) for (unsigned x=0;x<im.width;x++)
        gray[y*im.width+x]=(x^y)&1u?0:255;
    mode=BUSY;
    draw(1,im,&a);
    mode=SAMPLE;
    draw(1,im,&b);
    assert(calls==2 && !memcmp(gpu,cpu,sizeof cpu));
    mode=BUSY;
}
