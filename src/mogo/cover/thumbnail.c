// SPDX-License-Identifier: GPL-3.0-only
/* PNG/JPEG use row or MCU sampling. Static WebP decodes to the target size. */
#include "thumbnail.h"
#include "../display/canvas.h"
#include "mogo_memory.h"
#include "epd_tjpgd.h"
#include "png.h"
#include "webp/decode.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_SIDE=4096, PIXEL_BUDGET=12000000, PNG_BUDGET=512*1024 };
typedef struct cover_png {
    unsigned source_w,source_h,pass,passes,row_index,out_y,channels;
    const uint8_t *data;
    size_t left;
    cover_read_fn read;
    void *source;
    uint8_t signature[8];
    unsigned prefix;
    unsigned width,height,written,max_w,max_h;
    uint8_t *out,*alpha_out;
    bool entire,want_alpha,fast,aborted;
    cover_cancel_fn cancel;
    void *cancel_ctx;
    uint16_t x[MOGO_WIDTH],y[MOGO_HEIGHT];
    mogo_rect_t box;
    uint32_t *acc,*acc_a;
    bool use_box;
    png_structp png;
    png_infop info;
    uint8_t *row;
    size_t allocated;
} decoder_t;

static bool allowed(unsigned w,unsigned h) {
    return w && h && w<=MAX_SIDE && h<=MAX_SIDE && w*h<=PIXEL_BUDGET;
}
static void axis(uint16_t *map,unsigned n,unsigned start,unsigned len) {
    for (unsigned i=0;i<n;i++) map[i]=start+(2*i+1)*len/(2*n);
}
static bool is_cancelled(decoder_t *d) {
    if (d->cancel && d->cancel(d->cancel_ctx)) { d->aborted=true; return true; }
    return false;
}
static bool target(decoder_t *d,unsigned w,unsigned h) {
    if (d->out) return true;
    d->entire=true;
    unsigned lim_w=d->max_w && d->max_w<MOGO_WIDTH?d->max_w:MOGO_WIDTH;
    unsigned lim_h=d->max_h && d->max_h<MOGO_HEIGHT?d->max_h:MOGO_HEIGHT;
    d->width=w<lim_w?w:lim_w;
    d->height=h<lim_h?h:lim_h;
    if ((uint64_t)w*d->height>(uint64_t)h*d->width) d->height=(unsigned)((uint64_t)h*d->width/w);
    else d->width=(unsigned)((uint64_t)w*d->height/h);
    if (!d->height) d->height=1;
    if (!d->width) d->width=1;
    d->out=mogo_alloc(d->width*d->height);
    if (!d->out) return false;
    if (d->want_alpha) {
        d->alpha_out=mogo_alloc(d->width*d->height);
        if (!d->alpha_out) { mogo_free(d->out); d->out=NULL; return false; }
        memset(d->alpha_out,255,d->width*d->height);
    }
    return true;
}
static mogo_rect_t source_rect(const decoder_t *d,unsigned w,unsigned h) {
    unsigned cw=w,ch=h;
    if (!d->entire) {
        if (w*d->height>h*d->width) cw=h*d->width/d->height;
        else ch=w*d->height/d->width;
    }
    if (!cw) cw=1;
    if (!ch) ch=1;
    return (mogo_rect_t){(w-cw)/2,(h-ch)/2,cw,ch};
}
static void crop(decoder_t *d,unsigned w,unsigned h) {
    mogo_rect_t r=source_rect(d,w,h);
    axis(d->x,d->width,r.x,r.w);
    axis(d->y,d->height,r.y,r.h);
}
static bool take(decoder_t *d,uint8_t *dst,size_t n) {
    if (is_cancelled(d) || n>d->left) return false;
    d->left-=n;
    if (!d->read) {
        if (dst) memcpy(dst,d->data,n);
        d->data+=n;
        return true;
    }
    if (d->prefix) {
        size_t k=n<d->prefix?n:d->prefix;
        if (dst) { memcpy(dst,d->signature+8-d->prefix,k); dst+=k; }
        d->prefix-=k; n-=k;
    }
    return !n || d->read(d->source,dst,n);
}
static size_t jpeg_read(JDEC *jpeg,uint8_t *dst,size_t n) {
    decoder_t *d=jpeg->device;
    if (n>d->left) n=d->left;
    return take(d,dst,n)?n:0;
}
static unsigned lower(const uint16_t *map,unsigned count,unsigned value) {
    unsigned lo=0;
    while (lo<count) {
        unsigned mid=(lo+count)/2;
        if (map[mid]<value) lo=mid+1;
        else count=mid;
    }
    return lo;
}
static int jpeg_block(JDEC *jpeg,void *block,JRECT *r) {
    decoder_t *d=jpeg->device;
    if (is_cancelled(d)) return 0;
    unsigned left=lower(d->x,d->width,r->left),top=lower(d->y,d->height,r->top);
    for (unsigned y=top;y<d->height && d->y[y]<=r->bottom;y++) {
        uint8_t *row=(uint8_t *)block+(d->y[y]-r->top)*(r->right-r->left+1);
        for (unsigned x=left;x<d->width && d->x[x]<=r->right;x++) {
            d->out[y*d->width+x]=row[d->x[x]-r->left];
            d->written++;
        }
    }
    return 1;
}
static bool jpeg_decode(decoder_t *d) {
    JDEC jpeg;
    void *pool=mogo_alloc(20480);
    if (!pool) return false;
    bool ok=jd_prepare(&jpeg,jpeg_read,pool,20480,d)==JDR_OK && allowed(jpeg.width,jpeg.height) &&
            target(d,jpeg.width,jpeg.height);
    if (ok) {
        unsigned shift=0;
        unsigned min_w=d->fast?(d->width*2u+2u)/3u:d->width;
        unsigned min_h=d->fast?(d->height*2u+2u)/3u:d->height;
        if (!min_w) min_w=1;
        if (!min_h) min_h=1;
        while (shift<3 && ((unsigned)jpeg.width>>(shift+1))>=min_w &&
               ((unsigned)jpeg.height>>(shift+1))>=min_h) shift++;
        crop(d,jpeg.width>>shift,jpeg.height>>shift);
        ok=jd_decomp(&jpeg,jpeg_block,shift)==JDR_OK;
    }
    mogo_free(pool);
    return ok;
}
static void png_input(png_structp p,png_bytep buf,size_t n) {
    decoder_t *d=png_get_io_ptr(p);
    if (!take(d,buf,n)) png_error(p,"short image");
}
static png_voidp allocate(png_structp p,png_alloc_size_t n) {
    decoder_t *d=png_get_mem_ptr(p);
    if (!d || n>PNG_BUDGET-d->allocated) return NULL;
    d->allocated+=n;
    return mogo_alloc(n);
}
static void release(png_structp p,png_voidp data) { (void)p; mogo_free(data); }
static void failure(png_structp p,png_const_charp error) { (void)error; png_longjmp(p,1); }
static void warning(png_structp p,png_const_charp error) { (void)p; (void)error; }
static uint8_t gray_luma(const uint8_t *p) {
    return (uint8_t)((77*p[0]+150*p[1]+29*p[2]+128)>>8);
}
static uint8_t gray_on_white(const uint8_t *p) {
    unsigned gray=gray_luma(p);
    return (gray*p[3]+255*(255-p[3])+127)/255;
}
static bool png_start(decoder_t *d) {
    png_structp p=d->png=png_create_read_struct_2(PNG_LIBPNG_VER_STRING,d,failure,warning,d,allocate,release);
    if (!p || setjmp(png_jmpbuf(p))) return false;
    png_infop info=d->info=png_create_info_struct(p);
    if (!info) return false;
    png_set_read_fn(p,d,png_input);
    png_read_info(p,info);
    unsigned w=png_get_image_width(p,info),h=png_get_image_height(p,info);
    if (!allowed(w,h) || !target(d,w,h)) return false;
    crop(d,w,h);
    int type=png_get_color_type(p,info),depth=png_get_bit_depth(p,info);
    if (depth==16) png_set_strip_16(p);
    if (depth<8 && type==PNG_COLOR_TYPE_GRAY) png_set_expand_gray_1_2_4_to_8(p);
    if (type==PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(p);
    /* Opaque grayscale and RGB need neither a synthetic alpha byte nor
     * compositing on white. Preserve the RGBA path for alpha, tRNS and Adam7. */
    bool transparent=png_get_valid(p,info,PNG_INFO_tRNS)!=0;
    bool opaque=!d->want_alpha && !(type&PNG_COLOR_MASK_ALPHA) && !transparent &&
                png_get_interlace_type(p,info)==PNG_INTERLACE_NONE;
    d->channels=opaque?(type==PNG_COLOR_TYPE_GRAY?1u:3u):4u;
    if (!opaque && !(type&PNG_COLOR_MASK_COLOR)) png_set_gray_to_rgb(p);
    if (transparent) png_set_tRNS_to_alpha(p);
    else if (!opaque && !(type&PNG_COLOR_MASK_ALPHA)) png_set_filler(p,255,PNG_FILLER_AFTER);
    int passes=png_set_interlace_handling(p);
    png_read_update_info(p,info);
    if (png_get_rowbytes(p,info)!=d->channels*w || !(d->row=mogo_alloc(d->channels*w))) return false;
    d->source_w=w;
    d->source_h=h;
    d->passes=passes;
    d->box=source_rect(d,w,h);
    if (!d->fast && passes==1 && d->box.w>0 && d->box.h>0 &&
        (unsigned)d->box.w>=d->width && (unsigned)d->box.h>=d->height &&
        ((unsigned)d->box.w>d->width || (unsigned)d->box.h>d->height)) {
        d->acc=mogo_calloc(d->width,sizeof(uint32_t));
        if (d->want_alpha) d->acc_a=mogo_calloc(d->width,sizeof(uint32_t));
        if (d->acc && (!d->want_alpha || d->acc_a)) {
            d->use_box=true;
            /* Precompute right edges once. The crop is at most MAX_SIDE and
             * never smaller than the output, so spans cannot be empty. */
            for (unsigned x=0;x<d->width;x++)
                d->x[x]=(unsigned)d->box.x+(x+1u)*(unsigned)d->box.w/d->width;
        }
    }
    return true;
}

static inline unsigned png_gray(const decoder_t *d,const uint8_t *px) {
    if (d->channels==1) return *px;
    return d->channels==3?gray_luma(px):gray_on_white(px);
}

/* Each resume needs its own live error target, including png_read_end. */
static int png_rows(decoder_t *d,unsigned budget) {
    png_structp p=d->png;
    if (setjmp(png_jmpbuf(p))) return -1;
    const bool direct=d->passes==1 && !d->want_alpha && d->entire &&
                      d->width==d->source_w && d->height==d->source_h;
    while (d->pass<d->passes && budget--) {
        unsigned i=d->row_index,pass=d->pass;
        if (!(i&15u) && is_cancelled(d)) return -1;
        if (d->passes>1) memset(d->row,0,4*d->source_w);
        /* An uncropped portrait row maps directly to the destination.
         * Avoid a PSRAM round trip for grayscale and per-pixel mapping
         * for RGB. Keep the same luma and white compositing rules. */
        uint8_t *out=direct?d->out+i*d->width:NULL;
        png_read_row(p,direct && d->channels==1?out:d->row,NULL);
        if (direct) {
            const uint8_t *src=d->row;
            if (d->channels==3) {
                for (unsigned x=0;x<d->width;x++,src+=3) out[x]=gray_luma(src);
            } else if (d->channels==4) {
                for (unsigned x=0;x<d->width;x++,src+=4)
                    out[x]=src[3]==255?gray_luma(src):gray_on_white(src);
            }
            d->written+=d->width;
        } else if (d->use_box) {
            if (d->out_y<d->height) {
                unsigned sy0=(unsigned)d->box.y+d->out_y*(unsigned)d->box.h/d->height;
                unsigned sy1=(unsigned)d->box.y+(d->out_y+1u)*(unsigned)d->box.h/d->height;
                if (sy1<=sy0) sy1=sy0+1u;
                if (i>=sy0 && i<sy1) {
                    for (unsigned x=0;x<d->width;x++) {
                        unsigned sx0=x?d->x[x-1]:(unsigned)d->box.x;
                        unsigned sx1=d->x[x];
                        unsigned sum=0,suma=0;
                        for (unsigned sx=sx0;sx<sx1;sx++) {
                            const uint8_t *px=d->row+d->channels*sx;
                            if (d->want_alpha) {
                                sum+=(unsigned)gray_luma(px)*(unsigned)px[3];
                                suma+=(unsigned)px[3];
                            } else sum+=png_gray(d,px);
                        }
                        unsigned nx=sx1-sx0;
                        if (d->want_alpha) {
                            d->acc[x]+=suma?(sum+suma/2u)/suma:255u;
                            d->acc_a[x]+=(suma+(nx>>1))/nx;
                        } else d->acc[x]+=(sum+(nx>>1))/nx;
                    }
                    if (i+1u==sy1) {
                        unsigned ny=sy1-sy0;
                        uint8_t *dst=d->out+d->out_y*d->width;
                        uint8_t *dsta=d->want_alpha?d->alpha_out+d->out_y*d->width:NULL;
                        for (unsigned x=0;x<d->width;x++) {
                            dst[x]=(uint8_t)((d->acc[x]+(ny>>1))/ny);
                            d->acc[x]=0;
                            if (dsta) { dsta[x]=(uint8_t)((d->acc_a[x]+(ny>>1))/ny); d->acc_a[x]=0; }
                            d->written++;
                        }
                        d->out_y++;
                    }
                }
            }
        } else {
            while (d->out_y<d->height && d->y[d->out_y]==i) {
                unsigned y=d->out_y++;
                if (d->passes>1 && !PNG_ROW_IN_INTERLACE_PASS(i,pass)) continue;
                for (unsigned x=0;x<d->width;x++) {
                    if (d->passes>1 && !PNG_COL_IN_INTERLACE_PASS(d->x[x],pass)) continue;
                    const uint8_t *px=d->row+d->channels*d->x[x];
                    if (d->want_alpha) {
                        d->out[y*d->width+x]=gray_luma(px);
                        d->alpha_out[y*d->width+x]=px[3];
                    } else d->out[y*d->width+x]=png_gray(d,px);
                    d->written++;
                }
            }
        }
        if (++d->row_index==d->source_h) {
            d->row_index=d->out_y=0;
            d->pass++;
        }
    }
    if (d->pass<d->passes) return 0;
    png_read_end(p,NULL);
    return d->written==d->width*d->height?1:-1;
}
static bool png_decode(decoder_t *d) {
    return png_start(d) && png_rows(d,~0u)==1;
}

void cover_png_discard(cover_png_t *d) {
    if (!d) return;
    if (d->png) png_destroy_read_struct(&d->png,&d->info,NULL);
    mogo_free(d->acc);
    mogo_free(d->acc_a);
    mogo_free(d->row);
    mogo_free(d->out);
    mogo_free(d->alpha_out);
    mogo_free(d);
}

cover_png_t *cover_png_begin(const uint8_t *data,size_t size) {
    if (!data || size<8 || size>COVER_BYTES_LIMIT || memcmp(data,"\x89PNG\r\n\x1a\n",8)) return NULL;
    decoder_t *d=mogo_calloc(1,sizeof *d);
    if (!d) return NULL;
    d->data=data;
    d->left=size;
    if (png_start(d)) return d;
    cover_png_discard(d);
    return NULL;
}

int cover_png_step(cover_png_t *d,cover_image_t *empty) {
    if (!d || !d->out || !empty || empty->gray) return -1;
    int result=png_rows(d,4);
    if (result==1) {
        *empty=(cover_image_t){d->out,d->width,d->height};
        d->out=NULL;
    }
    return result;
}
bool cover_webp_dimensions(const uint8_t *data,size_t size,uint16_t *w,uint16_t *h) {
    WebPBitstreamFeatures f;
    if (!data || !w || !h || size<12 || memcmp(data,"RIFF",4) || memcmp(data+8,"WEBP",4) ||
        WebPGetFeatures(data,size,&f)!=VP8_STATUS_OK || f.has_animation ||
        f.width<=0 || f.height<=0 || f.width>8192 || f.height>8192 ||
        f.width*f.height>4194304) return false;
    *w=(uint16_t)f.width;
    *h=(uint16_t)f.height;
    return true;
}

static bool webp_decode(decoder_t *d,bool (*cancel)(void *),void *ctx) {
    WebPDecoderConfig cfg;
    uint16_t w,h;
    if (!cover_webp_dimensions(d->data,d->left,&w,&h) ||
        !WebPInitDecoderConfig(&cfg) || !target(d,w,h)) return false;
    WebPDecoderOptions *o=&cfg.options;
    if (!d->entire) {
        mogo_rect_t r=source_rect(d,w,h);
        o->use_cropping=1;
        o->crop_left=r.x;
        o->crop_top=r.y;
        o->crop_width=r.w;
        o->crop_height=r.h;
    }
    o->use_scaling=1;
    o->scaled_width=d->width;
    o->scaled_height=d->height;
    /* Do not allocate an entire RGBA surface just to discard opaque alpha.
     * Idle work supports lossy opaque streams only. Check before WebPIDecode
     * allocates the output, while the gray destination is already charged. */
    WebPBitstreamFeatures features;
    if (WebPGetFeatures(d->data,d->left,&features)!=VP8_STATUS_OK) return false;
    unsigned channels=features.has_alpha?4u:3u;
    if (cancel && (features.format!=1 || features.has_alpha ||
        mogo_available()<(size_t)d->width*d->height*channels+512u*1024u)) return false;
    cfg.output.colorspace=features.has_alpha?MODE_RGBA:MODE_RGB;
    // Portable libwebp has shared DSP initialization and no pthreads on X7pro.
    static atomic_flag busy=ATOMIC_FLAG_INIT;
    if (atomic_flag_test_and_set(&busy)) return false;
    bool ok=false;
    if (cancel) {
        /* The compressed buffer is immutable. WebPIUpdate borrows each
         * growing prefix, so idle decode needs no second copy of the file. */
        WebPIDecoder *dec=WebPIDecode(d->data,d->left,&cfg);
        if (dec && cfg.input.format==1 && !cfg.input.has_alpha) {
            size_t n=0;
            while (n<d->left && !cancel(ctx)) {
                n+=d->left-n>4096?4096:d->left-n;
                VP8StatusCode status=WebPIUpdate(dec,d->data,n);
                if (status==VP8_STATUS_OK) { ok=true; break; }
                if (status!=VP8_STATUS_SUSPENDED) break;
            }
        }
        WebPIDelete(dec);
    } else ok=WebPDecode(d->data,d->left,&cfg)==VP8_STATUS_OK;
    atomic_flag_clear(&busy);
    if (ok) {
        const WebPRGBABuffer *pixels=&cfg.output.u.RGBA;
        for (unsigned y=0;y<d->height;y++) {
            if (cancel && !(y%16) && cancel(ctx)) { ok=false; break; }
            const uint8_t *p=pixels->rgba+y*pixels->stride;
            for (unsigned x=0;x<d->width;x++,p+=channels)
                d->out[d->written++]=channels==3?gray_luma(p):gray_on_white(p);
        }
    }
    WebPFreeDecBuffer(&cfg.output);
    return ok;
}

static bool decode_opts(const uint8_t *data,size_t size,uint8_t *out,unsigned width,unsigned height,
                        unsigned max_w,unsigned max_h,bool fast,cover_cancel_fn cancel,void *cancel_ctx,
                        cover_image_t *result,cover_read_fn read,void *source) {
    if ((!data && !read) || size<8 || size>(read?PHOTO_BYTES_LIMIT:COVER_BYTES_LIMIT)) return false;
    decoder_t *d=mogo_calloc(1,sizeof *d);
    if (!d) return false;
    d->max_w=max_w; d->max_h=max_h; d->fast=fast; d->cancel=cancel; d->cancel_ctx=cancel_ctx;
    if (is_cancelled(d)) { mogo_free(d); return false; }
    if (read) {
        if (!read(source,d->signature,8)) { mogo_free(d); return false; }
        d->read=read; d->source=source; d->prefix=8; data=d->signature;
    }
    d->data=data; d->left=size; d->out=out; d->width=width; d->height=height;
    bool ok=!memcmp(data,"\x89PNG\r\n\x1a\n",8)?png_decode(d):
            data[0]==0xff && data[1]==0xd8?jpeg_decode(d):
            !read && webp_decode(d,NULL,NULL);
    if (d->png) png_destroy_read_struct(&d->png,&d->info,NULL);
    mogo_free(d->acc);
    mogo_free(d->acc_a);
    mogo_free(d->row);
    ok=ok && !d->aborted && d->written==d->width*d->height;
    if (result) {
        if (ok) *result=(cover_image_t){d->out,d->width,d->height};
        else mogo_free(d->out);
    }
    mogo_free(d->alpha_out);
    mogo_free(d);
    return ok;
}
static bool decode(const uint8_t *data,size_t size,uint8_t *out,unsigned width,unsigned height,
                   cover_image_t *result,cover_read_fn read,void *source) {
    return decode_opts(data,size,out,width,height,0,0,false,NULL,NULL,result,read,source);
}

/* Estimate a uniform near-white border background and flood-fill alpha=0 from the edges. */
static bool key_opaque_border(const uint8_t *gray,uint8_t *alpha,unsigned w,unsigned h,
                              cover_cancel_fn cancel,void *cancel_ctx) {
    if (!gray || !alpha || w<4 || h<4) return true;
    unsigned total=w*h;
    bool has_trans=false;
    for (unsigned i=0;i<total;i++) {
        if (alpha[i]<245) { has_trans=true; break; }
    }
    if (has_trans) return true;
    /* Sample border histogram to find dominant bright background tone. */
    unsigned hist[16]={0},border=0;
    for (unsigned x=0;x<w;x++) {
        hist[gray[x]>>4]++;
        hist[gray[(h-1)*w+x]>>4]++;
        border+=2;
    }
    for (unsigned y=1;y+1<h;y++) {
        hist[gray[y*w]>>4]++;
        hist[gray[y*w+w-1]>>4]++;
        border+=2;
    }
    unsigned best_bin=15,best_cnt=0;
    for (unsigned b=12;b<16;b++) {
        if (hist[b]>best_cnt) { best_cnt=hist[b]; best_bin=b; }
    }
    /* Require a predominantly uniform bright border (>=55% of border pixels). */
    if (best_cnt*100<border*55) return true;
    int bg_val=(int)(best_bin*16+8);
    int tol=26;
    uint32_t *queue=mogo_alloc(total*sizeof(uint32_t));
    if (!queue) return true;
    unsigned head=0,tail=0;
    #define ENQ(px,py) do { \
        unsigned idx=(py)*w+(px); \
        if (alpha[idx]==255 && abs((int)gray[idx]-bg_val)<=tol) { \
            alpha[idx]=0; \
            queue[tail++]=idx; \
        } \
    } while (0)
    for (unsigned x=0;x<w;x++) { ENQ(x,0); ENQ(x,h-1); }
    for (unsigned y=1;y+1<h;y++) { ENQ(0,y); ENQ(w-1,y); }
    while (head<tail) {
        if (!(head&1023u) && cancel && cancel(cancel_ctx)) { mogo_free(queue); return false; }
        unsigned idx=queue[head++];
        unsigned x=idx%w,y=idx/w;
        if (x>0) ENQ(x-1,y);
        if (x+1<w) ENQ(x+1,y);
        if (y>0) ENQ(x,y-1);
        if (y+1<h) ENQ(x,y+1);
    }
    #undef ENQ
    mogo_free(queue);
    /* Soft 1px feather on foreground boundary pixels adjacent to keyed background. */
    for (unsigned y=1;y+1<h;y++) {
        for (unsigned x=1;x+1<w;x++) {
            unsigned idx=y*w+x;
            if (alpha[idx]!=255) continue;
            if (!alpha[idx-1] || !alpha[idx+1] || !alpha[idx-w] || !alpha[idx+w]) {
                int diff=abs((int)gray[idx]-bg_val);
                if (diff<tol+24) alpha[idx]=(uint8_t)(128+(diff-tol)*5);
            }
        }
    }
    return true;
}

static bool stream_alpha_opts(cover_read_fn read,void *source,size_t size,
                              unsigned max_w,unsigned max_h,bool fast,
                              cover_cancel_fn cancel,void *cancel_ctx,
                              uint8_t **out_gray,uint8_t **out_alpha,unsigned *out_w,unsigned *out_h) {
    if (!read || !out_gray || !out_alpha || !out_w || !out_h || size<8 || size>PHOTO_BYTES_LIMIT)
        return false;
    *out_gray=NULL; *out_alpha=NULL; *out_w=0; *out_h=0;
    decoder_t *d=mogo_calloc(1,sizeof *d);
    if (!d) return false;
    d->max_w=max_w; d->max_h=max_h; d->fast=fast; d->cancel=cancel; d->cancel_ctx=cancel_ctx;
    if (is_cancelled(d) || !read(source,d->signature,8)) { mogo_free(d); return false; }
    d->read=read; d->source=source; d->prefix=8; d->data=d->signature;
    d->left=size; d->want_alpha=true;
    bool ok=!memcmp(d->signature,"\x89PNG\r\n\x1a\n",8)?png_decode(d):
            (d->signature[0]==0xff && d->signature[1]==0xd8)?jpeg_decode(d):false;
    if (d->png) png_destroy_read_struct(&d->png,&d->info,NULL);
    mogo_free(d->acc);
    mogo_free(d->acc_a);
    mogo_free(d->row);
    ok=ok && !d->aborted && d->written==d->width*d->height && d->out && d->alpha_out &&
       key_opaque_border(d->out,d->alpha_out,d->width,d->height,cancel,cancel_ctx);
    if (ok) {
        *out_gray=d->out;
        *out_alpha=d->alpha_out;
        *out_w=d->width;
        *out_h=d->height;
    } else {
        mogo_free(d->out);
        mogo_free(d->alpha_out);
    }
    mogo_free(d);
    return ok;
}

bool cover_stream_alpha(cover_read_fn read,void *source,size_t size,
                        uint8_t **out_gray,uint8_t **out_alpha,unsigned *out_w,unsigned *out_h) {
    return stream_alpha_opts(read,source,size,0,0,false,NULL,NULL,out_gray,out_alpha,out_w,out_h);
}
bool cover_stream_alpha_fast(cover_read_fn read,void *source,size_t size,
                             unsigned max_w,unsigned max_h,
                             cover_cancel_fn cancel,void *cancel_ctx,
                             uint8_t **out_gray,uint8_t **out_alpha,unsigned *out_w,unsigned *out_h) {
    return stream_alpha_opts(read,source,size,max_w,max_h,true,cancel,cancel_ctx,out_gray,out_alpha,out_w,out_h);
}

bool cover_thumbnail(const uint8_t *data,size_t size,uint8_t *out,unsigned width,unsigned height) {
    if (!out || !width || width>320 || !height || height>440) return false;
    return decode(data,size,out,width,height,NULL,NULL,NULL);
}
bool cover_portrait(const uint8_t *data,size_t size,cover_image_t *empty) {
    if (!empty || empty->gray) return false;
    return decode(data,size,NULL,0,0,empty,NULL,NULL);
}
bool cover_stream(cover_read_fn read,void *source,size_t size,cover_image_t *empty) {
    if (!read || !empty || empty->gray) return false;
    return decode(NULL,size,NULL,0,0,empty,read,source);
}
bool cover_stream_fast(cover_read_fn read,void *source,size_t size,
                       unsigned max_w,unsigned max_h,bool crop,
                       cover_cancel_fn cancel,void *cancel_ctx,
                       cover_image_t *empty) {
    if (!read || !empty || empty->gray) return false;
    if (crop) {
        if (!max_w || !max_h || max_w>MOGO_WIDTH || max_h>MOGO_HEIGHT) return false;
        uint8_t *pixels=mogo_alloc(max_w*max_h);
        if (!pixels) return false;
        if (!decode_opts(NULL,size,pixels,max_w,max_h,0,0,true,cancel,cancel_ctx,NULL,read,source)) {
            mogo_free(pixels);
            return false;
        }
        *empty=(cover_image_t){pixels,max_w,max_h};
        return true;
    }
    return decode_opts(NULL,size,NULL,0,0,max_w,max_h,true,cancel,cancel_ctx,empty,read,source);
}

bool cover_idle_webp(const uint8_t *data,size_t size,cover_image_t *empty,
                     bool (*cancel)(void *),void *ctx) {
    if (!data || !size || size>COVER_BYTES_LIMIT || !empty || empty->gray || !cancel || cancel(ctx)) return false;
    decoder_t *d=mogo_calloc(1,sizeof *d);
    if (!d) return false;
    d->data=data;
    d->left=size;
    bool ok=webp_decode(d,cancel,ctx) && d->written==d->width*d->height;
    if (ok) *empty=(cover_image_t){d->out,d->width,d->height};
    else mogo_free(d->out);
    mogo_free(d);
    return ok;
}
