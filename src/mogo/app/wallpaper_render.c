// SPDX-License-Identifier: Apache-2.0
/* Adapted from E4P image_decode, ui_image_dither and book_lock_cover.
 * The same sampling window drives the lock face and its picker preview. */
#include "services/gallery.h"
#include "mogo_memory.h"
#include "../../platform/epd_image.h"

/// 按填满目标、居中裁剪计算的源图窗口；不拉伸。/ Source window for aspect fill and centered cropping, without stretching.
typedef struct {
    unsigned x, y, width, height; ///< 源窗口坐标与尺寸 / Source window coordinates and dimensions
} book_crop_t;

/* Center-aligned CPU reference, also used to check the EPIC result. */
typedef struct { int32_t start, step, last; } image_gray_axis_t;
typedef struct { const uint8_t *top, *bottom; unsigned frac; } image_gray_row_t;

static inline image_gray_axis_t image_gray_axis(unsigned source, unsigned target) {
    const int32_t step = (int32_t)((source << 16) / target);
    return (image_gray_axis_t){ (step - 65536) / 2, step, (int32_t)((source - 1) << 16) };
}

static inline unsigned image_gray_coord(image_gray_axis_t axis, unsigned at) {
    const int32_t q = axis.start + (int32_t)at * axis.step;
    return q < 0 ? 0u : (unsigned)(q > axis.last ? axis.last : q);
}

static inline image_gray_row_t image_gray_row(const uint8_t *pixels, unsigned stride,
                                                image_gray_axis_t ys, unsigned y) {
    const unsigned q = image_gray_coord(ys, y);
    const uint8_t *top = pixels + (size_t)(q >> 16) * stride;
    return (image_gray_row_t){top, q < (unsigned)ys.last ? top + stride : top, (q >> 8) & 255u};
}

static inline uint8_t image_gray_sample(image_gray_row_t row, image_gray_axis_t xs, unsigned x) {
    const unsigned q = image_gray_coord(xs, x), a = q >> 16;
    const unsigned fx = (q >> 8) & 255u;
    if (!fx && !row.frac) return row.top[a];
    const unsigned b = q < (unsigned)xs.last ? a + 1 : a;
    const unsigned u = row.top[a] * (256u - fx) + row.top[b] * fx;
    const unsigned v = row.bottom[a] * (256u - fx) + row.bottom[b] * fx;
    return (uint8_t)((u * (256u - row.frac) + v * row.frac + 32768u) >> 16);
}
static book_crop_t book_cover_crop(unsigned src_width, unsigned src_height,
                            unsigned dst_width, unsigned dst_height) {
    book_crop_t crop = {0, 0, src_width, src_height};
    if (!src_width || !src_height || !dst_width || !dst_height) return crop;
    // 比较 dst_w/src_w 与 dst_h/src_h，用交叉相乘避免浮点。
    // Compare dst_w/src_w against dst_h/src_h by cross-multiplying, avoiding floating point.
    if ((uint64_t)dst_width * src_height >= (uint64_t)dst_height * src_width) {
        // 宽边受限：占满整宽，上下居中裁。/ Width-bound: keep the full width, crop top and bottom.
        unsigned height = (unsigned)((uint64_t)dst_height * src_width / dst_width);
        if (height < 1) height = 1;
        if (height > src_height) height = src_height;
        crop.height = height;
        crop.y = (src_height - height) / 2;
    } else {
        // 高边受限：占满整高，左右居中裁。/ Height-bound: keep the full height, crop left and right.
        unsigned width = (unsigned)((uint64_t)dst_width * src_height / dst_height);
        if (width < 1) width = 1;
        if (width > src_width) width = src_width;
        crop.width = width;
        crop.x = (src_width - width) / 2;
    }
    return crop;
}
#include "display/image_tone.h"
enum picture_mode { BOOK, PHOTO, ART };

/* EPIC uses endpoint-aligned Q10 scaling. Check the two edges of each
 * hardware strip as well as the interior against our center-aligned filter.
 * Reject visible strip errors and large phase shifts before touching GRAY4. */
static bool scale_matches(const uint8_t *src,unsigned stride,unsigned w,unsigned h,
                          const uint8_t *out,unsigned dw,unsigned dh) {
    image_gray_axis_t xs=image_gray_axis(w,dw),ys=image_gray_axis(h,dh);
    unsigned error=0,count=0;
    for (unsigned j=0;j<=16;++j) {
        unsigned y=(dh-1)*j/16;
        image_gray_row_t row=image_gray_row(src,stride,ys,y);
        for (unsigned i=0;i<=18;++i) {
            unsigned x=i<=16?(dw-1)*i/16:447+(i-17);
            if (x>=dw) continue;
            int delta=(int)image_gray_sample(row,xs,x)-out[y*dw+x];
            if (delta<0) delta=-delta;
            if (delta>17) return false;
            error+=(unsigned)delta;
            ++count;
        }
    }
    return error<=count*3;
}

/* Only opaque portrait renders. Keep the source alive for fallback and
 * give the DMA output entire private cache lines, including the last row. */
static uint8_t *scale_large(const cover_image_t *im,book_crop_t src,mogo_rect_t r,void **owner) {
    unsigned w=(unsigned)r.w,h=(unsigned)r.h;
    if (w*h<192u*1024u || (src.width==w && src.height==h) ||
        src.width*4u<w || src.height*4u<h || src.width>w*4u || src.height>h*4u) return NULL;
    size_t bytes=(w*h+31u)&~31u;
    if (mogo_available()<2u*1024u*1024u+bytes+31u) return NULL;
    void *p=mogo_alloc(bytes+31u);
    if (!p) return NULL;
    uint8_t *out=(uint8_t *)(((uintptr_t)p+31u)&~(uintptr_t)31u);
    if (!epd_image_epic_gray_transform(im->gray,im->width,src.x,src.y,src.width,src.height,
                                        out,w,h,w,bytes,false,false,NULL,NULL) ||
        !scale_matches(im->gray+src.y*im->width+src.x,im->width,src.width,src.height,out,w,h)) {
        mogo_free(p);
        return NULL;
    }
    *owner=p;
    return out;
}

static bool render(const cover_image_t *im,mogo_canvas_t *c,mogo_rect_t area,bool crop,enum picture_mode mode) {
    if (!im || !im->gray || !im->width || im->width>MOGO_WIDTH ||
        !im->height || im->height>MOGO_HEIGHT || !c || !c->bits || c->rotation>3 ||
        area.x<0 || area.y<0 || area.w<=0 || area.h<=0 ||
        area.x>(c->rotation&1?MOGO_HEIGHT:MOGO_WIDTH)-area.w ||
        area.y>(c->rotation&1?MOGO_WIDTH:MOGO_HEIGHT)-area.h) return false;
    unsigned w=im->width,h=im->height;
    book_crop_t src={0,0,w,h};
    mogo_rect_t r=area;
    if (crop) src=book_cover_crop(w,h,MOGO_WIDTH,MOGO_HEIGHT);
    else if (mode!=BOOK) {
        if (w*r.h>h*r.w) r.h=h*r.w/w;
        else r.w=w*r.h/h;
        if (!r.w) r.w=1;
        if (!r.h) r.h=1;
        r.x+=(area.w-r.w)/2; r.y+=(area.h-r.h)/2;
        mogo_fill(c,area,15);
    } else {
        int fw=576,fh=1000;
        if (w*1000>h*576) fh=h*576/w;
        else fw=w*1000/h;
        if (!fw) fw=1;
        if (!fh) fh=1;
        int left=(MOGO_WIDTH-fw)/2,top=584-fh/2;
        int x=left*area.w/MOGO_WIDTH,y=top*area.h/MOGO_HEIGHT;
        r.x+=x; r.y+=y;
        r.w=(left+fw)*area.w/MOGO_WIDTH-x;
        r.h=(top+fh)*area.h/MOGO_HEIGHT-y;
        if (!r.w) r.w=1;
        if (!r.h) r.h=1;
        mogo_fill(c,area,15);
    }
    const uint8_t *origin=im->gray+src.y*w+src.x;
    image_gray_axis_t xs=image_gray_axis(src.width,r.w),ys=image_gray_axis(src.height,r.h);
    /* An opaque full page already owns the entire damage rectangle. Pack
     * adjacent rows together and reuse the exact same tone and dither. */
    if (!c->rotation && area.w==MOGO_WIDTH && area.h==MOGO_HEIGHT) {
        void *owner=NULL;
        const uint8_t *scaled=scale_large(im,src,r,&owner);
        uint8_t tones[256];
        for (int i=0;i<256;i++) tones[i]=mode==ART?ui_image_wallpaper_tone(i):
            mode==BOOK?ui_image_cover_tone(i,100):i;
        c->dirty=area;
        for (int y=0;y<r.h;) {
            int py=r.y+y;
            bool pair=!(py&1) && y+1<r.h;
            image_gray_row_t a=image_gray_row(origin,w,ys,y);
            image_gray_row_t b=pair?image_gray_row(origin,w,ys,y+1):a;
            for (int x=0;x<r.w;x++) {
                int px=r.x+x;
                uint8_t l=scaled?scaled[y*r.w+x]:image_gray_sample(a,xs,x);
                uint8_t lo=ui_image_dither_gray(tones[l],px,py)>>4;
                if (pair) {
                    uint8_t u=scaled?scaled[(y+1)*r.w+x]:image_gray_sample(b,xs,x);
                    uint8_t hi=ui_image_dither_gray(tones[u],px,py+1)>>4;
                    c->bits[(px*MOGO_HEIGHT+py)/2]=lo|(hi<<4);
                } else mogo_pixel(c,px,py,lo);
            }
            y+=pair?2:1;
        }
        if (owner) mogo_free(owner);
        return true;
    }
    for (int y=0;y<r.h;y++) {
        image_gray_row_t row=image_gray_row(origin,w,ys,y);
        for (int x=0;x<r.w;x++) {
            uint8_t tone=image_gray_sample(row,xs,x);
            if (mode==BOOK) tone=ui_image_cover_tone(tone,100);
            if (mode==ART) tone=ui_image_wallpaper_tone(tone);
            mogo_pixel(c,r.x+x,r.y+y,ui_image_dither_gray(tone,r.x-area.x+x,r.y-area.y+y)>>4);
        }
    }
    return true;
}

bool book_wallpaper_draw(const cover_image_t *im,mogo_canvas_t *c,mogo_rect_t r,bool crop) {
    return render(im,c,r,crop,BOOK);
}
bool gallery_render(const cover_image_t *im,mogo_canvas_t *c,mogo_rect_t r,bool crop,bool wallpaper) {
    return render(im,c,r,crop,wallpaper?ART:PHOTO);
}
bool bookmark_cover_draw(const uint8_t *gray,const uint8_t *alpha,unsigned w,unsigned h,
                         mogo_canvas_t *c,mogo_rect_t area,bool crop) {
    if (!gray || !alpha || !w || w>MOGO_WIDTH || !h || h>MOGO_HEIGHT ||
        !c || !c->bits || c->rotation>3 || area.x<0 || area.y<0 || area.w<=0 || area.h<=0 ||
        area.x>(c->rotation&1?MOGO_HEIGHT:MOGO_WIDTH)-area.w ||
        area.y>(c->rotation&1?MOGO_WIDTH:MOGO_HEIGHT)-area.h) return false;
    book_crop_t src={0,0,w,h};
    mogo_rect_t r=area;
    if (crop) src=book_cover_crop(w,h,(unsigned)area.w,(unsigned)area.h);
    else {
        if ((uint64_t)w*(unsigned)r.h>(uint64_t)h*(unsigned)r.w) r.h=(int)((uint64_t)h*(unsigned)r.w/w);
        else r.w=(int)((uint64_t)w*(unsigned)r.h/h);
        if (!r.w) r.w=1;
        if (!r.h) r.h=1;
        r.x+=(area.w-r.w)/2;
        r.y+=(area.h-r.h)/2;
    }
    const uint8_t *g_org=gray+(size_t)src.y*w+src.x;
    const uint8_t *a_org=alpha+(size_t)src.y*w+src.x;
    image_gray_axis_t xs=image_gray_axis(src.width,(unsigned)r.w);
    image_gray_axis_t ys=image_gray_axis(src.height,(unsigned)r.h);
    /* Soft drop shadow pass on underlying canvas where foreground is opaque. */
    int sdx=area.w>=MOGO_WIDTH?5:2,sdy=area.h>=MOGO_HEIGHT?7:3;
    for (int y=0;y<r.h;y++) {
        image_gray_row_t arow=image_gray_row(a_org,w,ys,(unsigned)y);
        int py=r.y+y+sdy;
        if (py<area.y || py>=area.y+area.h) continue;
        for (int x=0;x<r.w;x++) {
            uint8_t a=image_gray_sample(arow,xs,(unsigned)x);
            if (a<96) continue;
            int px=r.x+x+sdx;
            if (px<area.x || px>=area.x+area.w) continue;
            unsigned bg=(unsigned)mogo_gray(c,px,py)*17u;
            unsigned shade=(bg*196u+128u)>>8;
            mogo_pixel(c,px,py,ui_image_dither_gray((uint8_t)shade,px-area.x,py-area.y)>>4);
        }
    }
    /* Composite toned foreground over existing canvas pixels. */
    for (int y=0;y<r.h;y++) {
        image_gray_row_t grow=image_gray_row(g_org,w,ys,(unsigned)y);
        image_gray_row_t arow=image_gray_row(a_org,w,ys,(unsigned)y);
        for (int x=0;x<r.w;x++) {
            uint8_t a=image_gray_sample(arow,xs,(unsigned)x);
            if (a<8) continue;
            int px=r.x+x,py=r.y+y;
            uint8_t fg=ui_image_cover_tone(image_gray_sample(grow,xs,(unsigned)x),100);
            uint8_t out;
            if (a>=248) out=fg;
            else {
                unsigned bg=(unsigned)mogo_gray(c,px,py)*17u;
                out=(uint8_t)((fg*(unsigned)a+bg*(255u-(unsigned)a)+127u)/255u);
            }
            mogo_pixel(c,px,py,ui_image_dither_gray(out,px-area.x,py-area.y)>>4);
        }
    }
    return true;
}
