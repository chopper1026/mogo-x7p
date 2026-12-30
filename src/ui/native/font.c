// SPDX-License-Identifier: GPL-3.0-only
#include "mogo_native.h"
#include "tab_trace.h"
#include "app/ui_text.h"
#include "app/book_cover_auto.h"
#include "mogo_memory.h"
#include "ui_font_resource.h"
#include "ui_scale.h"
#include "font_ftz.h"
#include "font_source.h"
#include <string.h>

static crf_ftz *stream;
static crf_context *face[2];
static crf_font_identity font[2];
static uint8_t mask[128*128];
static uint8_t reader_aa_mode;

static void *allocate(void *user,size_t n) { (void)user; return mogo_alloc(n); }
static void release(void *user,void *ptr) { (void)user; mogo_free(ptr); }

enum { BOOK_FONTS_MAX=3, BOOK_FONT_ONE_MAX=512u*1024u, BOOK_FONT_TOTAL_MAX=768u*1024u };
typedef struct {
    uint32_t family_key;
    uint32_t generation;
    uint8_t *sfnt;
    size_t len;
    crf_context *ctx;
    crf_font_identity id;
} book_face_t;
static book_face_t book_faces[BOOK_FONTS_MAX];
static unsigned book_face_count;
static size_t book_face_bytes;
static uint32_t book_face_gen;
static const book_face_t *active_book_face;

static crf_status read_mem_font(void *user,const crf_font_identity *id,uint32_t pos,
                                void *out,size_t n,size_t *bytes) {
    const book_face_t *bf=user;
    (void)id;
    *bytes=0;
    if (!bf || !bf->sfnt || pos>bf->len || n>bf->len-pos) return CRF_IO_ERROR;
    memcpy(out,bf->sfnt+pos,n);
    *bytes=n;
    return CRF_OK;
}

bool ui_text_book_font_add(uint32_t family_key,const uint8_t *sfnt,size_t len) {
    if (!family_key || !sfnt || len<12 || len>BOOK_FONT_ONE_MAX) return false;
    for (unsigned i=0;i<book_face_count;i++)
        if (book_faces[i].family_key==family_key) return true;
    if (book_face_count>=BOOK_FONTS_MAX || len>BOOK_FONT_TOTAL_MAX-book_face_bytes) return false;
    if (mogo_available()<len+256u*1024u) return false;
    uint8_t *copy=mogo_alloc(len);
    if (!copy) return false;
    memcpy(copy,sfnt,len);
    book_face_t *slot=&book_faces[book_face_count];
    memset(slot,0,sizeof *slot);
    slot->family_key=family_key;
    slot->generation=0x80000000u|(++book_face_gen);
    slot->sfnt=copy;
    slot->len=len;
    slot->id=(crf_font_identity){100u+book_face_count,family_key,slot->generation,(uint32_t)len,0};
    crf_config cfg;
    crf_config_init(&cfg);
    cfg.read_at=read_mem_font;
    cfg.read_user=slot;
    cfg.alloc=allocate;
    cfg.free=release;
    cfg.memory_limit=128*1024;
    cfg.cache_bytes=16*1024;
    crf_result r;
    if (crf_create(&cfg,&slot->ctx)!=CRF_OK || crf_open(slot->ctx,&slot->id,&r)!=CRF_OK) {
        if (slot->ctx) crf_destroy(slot->ctx);
        mogo_free(copy);
        memset(slot,0,sizeof *slot);
        return false;
    }
    book_face_count++;
    book_face_bytes+=len;
    return true;
}

static const book_face_t *book_family(uint32_t family_key) {
    if (family_key)
        for (unsigned i=0;i<book_face_count;i++)
            if (book_faces[i].family_key==family_key) return &book_faces[i];
    return NULL;
}
#ifdef MOGO_ACPU_FONT
bool font_family_embedded(uint32_t family_key) { return book_family(family_key)!=NULL; }
#endif
void ui_text_book_font_select(uint32_t family_key) {
    active_book_face=book_family(family_key);
}

void ui_text_book_fonts_clear(void) {
    active_book_face=NULL;
    for (unsigned i=0;i<book_face_count;i++) {
        if (book_faces[i].ctx) crf_destroy(book_faces[i].ctx);
        mogo_free(book_faces[i].sfnt);
        memset(&book_faces[i],0,sizeof book_faces[i]);
    }
    book_face_count=0;
    book_face_bytes=0;
}

unsigned ui_text_book_font_count(void) { return book_face_count; }
void fonts_set_aa(uint8_t mode) { reader_aa_mode=mode<=2?mode:0; }
uint8_t fonts_aa(void) { return reader_aa_mode; }
static const unsigned scale[]={UI_SCALE_VALUES};
_Static_assert(sizeof scale/sizeof *scale==UI_SCALE_COUNT,"UI scale options");
static unsigned zoom=100;
unsigned ui_zoom(void) { return zoom; }

unsigned ui_scale_percent_at(unsigned index) { return index<UI_SCALE_COUNT?scale[index]:100; }
bool ui_scale_prepare(unsigned index) { return index<UI_SCALE_COUNT; }
void ui_scale_apply(unsigned index) { zoom=ui_scale_percent_at(index); }

static crf_status read_block(void *user,uint32_t pos,void *out,size_t n)
{
    const system_font_header_t *h=user;
    if (pos>h->packed_bytes || n>h->packed_bytes-pos) return CRF_IO_ERROR;
    memcpy(out,ui_font_resource_data()+pos,n);
    return CRF_OK;
}
static int cancelled(void *user) { (void)user; return 0; }
static crf_status read_font(void *user,const crf_font_identity *id,uint32_t pos,
                            void *out,size_t n,size_t *bytes)
{
    *bytes=0;
    if (pos>id->file_size || n>id->file_size-pos) return CRF_IO_ERROR;
    if (id->source_id==2) pos+=font[0].file_size;
#ifdef MOGO_TAB_TRACE
    uint32_t start=native_ms();
#endif
    crf_status result=crf_ftz_read(user,pos,out,n);
#ifdef MOGO_TAB_TRACE
    tab_font(native_elapsed(start),1);
#endif
    if (result==CRF_OK) *bytes=n;
    return result;
}
bool native_font_init(void)
{
    const system_font_header_t *h=ui_font_resource();
    if (!system_font_header_valid(h) || h->font_bytes+h->emoji_bytes>CRF_MAX_FILE_BYTES) return false;
    stream=mogo_alloc(crf_ftz_bytes());
    if (!stream || crf_ftz_open(stream,h->packed_bytes,h->font_bytes+h->emoji_bytes,
                                read_block,cancelled,(void *)h)!=CRF_OK) return false;
    crf_config cfg;
    crf_config_init(&cfg);
    cfg.read_at=read_font;
    cfg.read_user=stream;
    cfg.alloc=allocate;
    cfg.free=release;
    cfg.memory_limit=512*1024;
    cfg.cache_bytes=64*1024;
    for (unsigned i=0;i<2;i++) {
        font[i]=(crf_font_identity){i+1,h->signature,1,i?h->emoji_bytes:h->font_bytes,0};
        if (!font[i].file_size) continue;
        crf_result result;
        if (crf_create(&cfg,&face[i])!=CRF_OK || crf_open(face[i],font+i,&result)!=CRF_OK) {
            if (face[i]) crf_destroy(face[i]);
            face[i]=NULL;
            if (!i) return false;
        }
    }
    return true;
}

/* Single owner, including the exclusive draw_rect loan to prepaint. Cache primary A8 masks so
 * one entry serves every foreground, background and cover destination. */
enum { READER_MASK_BYTES=256*1024, LARGE_MASK_BYTES=640*1024, CHROME_MASK_BYTES=64*1024,
       SYSTEM_MASK_BYTES=96*1024, LARGE_SYSTEM_MASK_BYTES=384*1024, SET_BITS=8, WAYS=4, MEASURE_BITS=12 };
/* Layout and UI text measurement query advance and ink bounds repeatedly,
 * often across trial sizes. Keep measurements for both reader and system
 * roles here; bitmap ownership stays with the A8 mask rings. */
typedef struct {
    uint32_t cp,px,book_gen,font_gen;
    ui_glyph_metrics_t value;
    uint8_t role,empty;
} measure_entry_t;
static measure_entry_t *measurements;
static measure_entry_t *measure_slot(font_role_t role,uint32_t cp,unsigned px) {
    if (!measurements && mogo_available()>=3u*1024*1024)
        measurements=mogo_calloc(1u<<MEASURE_BITS,sizeof(*measurements));
    if (!measurements) return NULL;
    return measurements+(((cp*2654435761u)^(px*2246822519u)^((uint32_t)role*1597334677u))>>(32-MEASURE_BITS));
}
static bool measure_match(const measure_entry_t *slot,font_role_t role,uint32_t cp,
                          unsigned px,uint32_t book_gen,uint32_t font_gen) {
    return slot && slot->role==(uint8_t)(role+1) && slot->cp==cp && slot->px==px &&
           slot->book_gen==book_gen && slot->font_gen==font_gen;
}
typedef struct {
    uint32_t cp,px,position,generation;
    int baseline;
    crf_glyph glyph;
    bool packed;
} mask_entry_t;
typedef struct {
    uint32_t cursor,capacity;
    mask_entry_t set[1u<<SET_BITS][WAYS];
    uint8_t bytes[];
} mask_cache_t;
/* The reader can consume a whole ring in one page. Keep system labels,
 * reader chrome (header/footer) and speculative body glyphs in separate rings. */
static mask_cache_t *system_masks, *chrome_masks, *reader_masks;

void fonts_trim_masks(void) {
    font_prefetch_cancel();
    mogo_free(reader_masks);
    reader_masks=NULL;
    mogo_free(chrome_masks);
    chrome_masks=NULL;
    mogo_free(system_masks);
    system_masks=NULL;
    mogo_free(measurements);
    measurements=NULL;
}

/* Keep the newest bytes of a ring, including padding. No glyph crosses a
 * physical wrap. Rebase the surviving keys before shrinking the allocation. */
static void shrink_masks(mask_cache_t **pool,unsigned keep) {
    mask_cache_t *cache=*pool;
    if (!cache || cache->capacity<=keep) return;
    unsigned end=cache->cursor%cache->capacity;
    if (cache->cursor>keep) {
        unsigned cursor=keep;
        if (end>=keep) {
            memmove(cache->bytes,cache->bytes+end-keep,keep);
        } else {
            /* The newest prefix is in place. Bring the preceding tail
             * directly after it so the new wrap stays between glyphs. */
            memmove(cache->bytes+end,cache->bytes+cache->capacity-keep+end,keep-end);
            cursor+=end;
        }
        for (unsigned i=0;i<(1u<<SET_BITS);i++) for (unsigned j=0;j<WAYS;j++) {
            mask_entry_t *entry=&cache->set[i][j];
            if (!entry->glyph.bitmap_size) continue;
            if (cache->cursor-entry->position>keep) entry->glyph.bitmap_size=0;
            else entry->position-=cache->cursor-cursor;
        }
        cache->cursor=cursor;
    }
    cache->capacity=keep;
    *pool=mogo_realloc(cache,sizeof(*cache)+keep);
    if (!*pool) mogo_free(cache);
}

void fonts_reclaim_masks(size_t floor) {
    if (mogo_available()<floor) shrink_masks(&system_masks,SYSTEM_MASK_BYTES);
    if (mogo_available()<floor) shrink_masks(&reader_masks,READER_MASK_BYTES);
}

static mask_entry_t *entries(mask_cache_t *cache,uint32_t cp,unsigned px) {
    return cache->set[((cp*2654435761u)^(px*2246822519u))>>(32-SET_BITS)];
}
static mask_entry_t *lookup(mask_cache_t *cache,uint32_t cp,unsigned px,uint32_t generation) {
    if (!cache) return NULL;
    mask_entry_t *set=entries(cache,cp,px);
    for (int i=0;i<WAYS;i++)
        if (set[i].generation==generation && set[i].cp==cp && set[i].px==px && set[i].glyph.bitmap_size &&
            cache->cursor-set[i].position<=cache->capacity) return set+i;
    return NULL;
}
#ifdef MOGO_HOST
unsigned fonts_mask_capacity(bool reader) {
    const mask_cache_t *cache=reader?reader_masks:system_masks;
    return cache?cache->capacity:0;
}
bool fonts_chrome_cached(uint32_t cp,unsigned px) {
    const font_source_t *source=fonts_source(FONT_READER);
    return lookup(chrome_masks,cp,px,source?source->id.generation:0)!=NULL;
}
#endif
#if defined(MOGO_ACPU_FONT) || defined(MOGO_HOST)
bool fonts_reader_cached(uint32_t cp,unsigned px,uint32_t generation) {
    return lookup(reader_masks,cp,px,generation)!=NULL;
}
#endif
/* One presence byte per eight samples followed by the nonzero A8 values.
 * Scratch is the unused end of the rasterizer buffer. Never speculate into
 * the ring: even one byte beyond the cursor could corrupt a live mask. */
static unsigned pack_mask(uint8_t *out,const uint8_t *in,unsigned n) {
    unsigned used=0;
    for (unsigned i=0;i<n;) {
        if (n-used<=9) return n;
        unsigned at=used++,bits=0;
        for (unsigned bit=1;bit<=128 && i<n;bit<<=1,i++) {
            if (!in[i]) continue;
            bits|=bit;
            out[used++]=in[i];
        }
        out[at]=(uint8_t)bits;
    }
    return used;
}
static void unpack_mask(uint8_t *out,const uint8_t *in,unsigned n) {
    for (unsigned i=0;i<n;) {
        unsigned bits=*in++;
        for (unsigned bit=1;bit<=128 && i<n;bit<<=1,i++)
            out[i]=(bits&bit)?*in++:0;
    }
}
static void remember(mask_cache_t **pool,uint32_t cp,unsigned px,
                     uint32_t generation,int baseline,crf_glyph g) {
    if (!*pool) {
        size_t available=mogo_available();
        if (available<3u*1024*1024) return;
        unsigned cap=pool==&reader_masks?READER_MASK_BYTES:
                     pool==&chrome_masks?CHROME_MASK_BYTES:SYSTEM_MASK_BYTES;
        if (pool==&reader_masks && available>=6u*1024*1024) {
            *pool=mogo_alloc(sizeof(mask_cache_t)+LARGE_MASK_BYTES);
            if (*pool) cap=LARGE_MASK_BYTES;
        } else if (pool==&system_masks && available>=4u*1024*1024) {
            *pool=mogo_alloc(sizeof(mask_cache_t)+LARGE_SYSTEM_MASK_BYTES);
            if (*pool) cap=LARGE_SYSTEM_MASK_BYTES;
        }
        if (!*pool) *pool=mogo_alloc(sizeof(mask_cache_t)+cap);
        if (!*pool) return;
        memset(*pool,0,sizeof(mask_cache_t));
        (*pool)->capacity=cap;
    }
    mask_cache_t *cache=*pool;
    unsigned capacity=cache->capacity;
    unsigned size=g.bitmap_size;
    const uint8_t *data=mask+g.bitmap_offset;
    if (size>=64 && size<=(sizeof mask-g.bitmap_offset)/2) {
        uint8_t *scratch=mask+g.bitmap_offset+size;
        size=pack_mask(scratch,data,size);
        if (size<g.bitmap_size) data=scratch;
    }
    /* Positions count bytes including padding at the end of the ring. An
     * overwritten entry always starts more than one buffer behind cursor. */
    if (cache->cursor>UINT32_MAX-2*capacity) {
        memset(cache->set,0,sizeof cache->set);
        cache->cursor=0;
    }
    unsigned at=cache->cursor%capacity;
    if (at+size>capacity) {
        cache->cursor+=capacity-at;
        at=0;
    }
    mask_entry_t *set=entries(cache,cp,px),*slot=set;
    for (int i=0;i<WAYS;i++) {
        if (!set[i].glyph.bitmap_size) { slot=set+i; break; }
        if (set[i].position<slot->position) slot=set+i;
    }
    memcpy(cache->bytes+at,data,size);
    g.bitmap_offset=0;
    *slot=(mask_entry_t){cp,px,cache->cursor,generation,baseline,g,size<g.bitmap_size};
    cache->cursor+=size;
}

/* Measurement and painting must resolve missing characters identically. */
static bool resolve_with_book(const book_face_t *bf,const font_source_t *source,uint32_t cp,
                              unsigned px,bool paint,crf_glyph *g,int *baseline) {
    crf_style style={.size_px=px};
    crf_codepoint code={cp,0};
    if (bf && bf->ctx) {
        crf_result r;
        if (crf_batch(bf->ctx,&bf->id,style,&code,1,paint,g,1,mask,sizeof mask,&r)==CRF_OK &&
            r.completed && !(g->flags&CRF_GLYPH_MISSING)) {
            *baseline=r.metrics.line_height-r.metrics.base_line;
            return true;
        }
    }
    for (int i=source?-1:0;i<2;i++) {
        crf_context *ctx=i<0?source->context:face[i];
        const crf_font_identity *id=i<0?&source->id:font+i;
        crf_result r;
        if (!ctx || crf_batch(ctx,id,style,&code,1,paint,g,1,mask,sizeof mask,&r)!=CRF_OK ||
            !r.completed || (g->flags&CRF_GLYPH_MISSING)) continue;
        *baseline=r.metrics.line_height-r.metrics.base_line;
        return true;
    }
    return false;
}
static bool resolve(const font_source_t *source,uint32_t cp,unsigned px,bool paint,
                    crf_glyph *g,int *baseline) {
    return resolve_with_book(NULL,source,cp,px,paint,g,baseline);
}

#ifdef MOGO_ACPU_FONT
/* Check one seed glyph per idle iteration without drawing, filling the mask
 * ring, or rerouting a missing glyph through the built-in face. */
bool fonts_verify_glyph(const font_source_t *src,unsigned px,crf_glyph glyph,int baseline,const uint8_t *pixels) {
    crf_codepoint code={glyph.codepoint,0};
    crf_glyph local;
    crf_result r;
    glyph.bitmap_offset=0;
    return crf_batch(src->context,&src->id,(crf_style){.size_px=px},&code,1,1,&local,1,
                     mask,sizeof mask,&r)==CRF_OK && r.completed==1 &&
           baseline==r.metrics.line_height-r.metrics.base_line && !memcmp(&glyph,&local,sizeof local) &&
           !memcmp(mask,pixels,local.bitmap_size);
}
#endif

/* Adjust the coverage at paint time in sixteenths of a pixel. The shared
 * mask and the measured advance stay unchanged when adjusting strokes. */
static int coverage(const uint8_t *line,unsigned x,unsigned width,int weight) {
    int a=line[x];
    unsigned amount=weight<0?-weight:weight;
    for (unsigned d=1;amount;d++) {
        int b=x>=d?line[x-d]:0;
        if (weight<0) {
            int right=x+d<width?line[x+d]:0;
            if (right<b) b=right;
            if (b>a) b=a;
            /* Keep hairlines visible even at the lightest setting. */
            if (b<line[x]/4) b=line[x]/4;
        } else if (b<a) b=a;
        if (amount<=16) return (a*(16-amount)+b*amount+8)/16;
        a=b;
        amount-=16;
    }
    return a;
}
static inline int glyph_alpha(const uint8_t *line,unsigned col,unsigned width,int weight,int aa) {
    int a=weight?coverage(line,col,width,weight):line[col];
    if (aa==2) return a>=128?255:0;
    if (aa==1) return a<48?0:a>=208?255:(a-48)*255/160;
    return a;
}
enum { GLYPH_CHROME_CACHE=1u<<16 };
static int render_glyph_ex(font_role_t role,mogo_canvas_t *c,uint8_t *pixels,unsigned width,unsigned height,
                  int x,int y,uint32_t cp,unsigned px,int ink,int paper,int extra_weight,unsigned flags,
                  ui_ink_t *bounds,ui_glyph_metrics_t *metrics)
{
    const book_face_t *bf=role==FONT_READER?active_book_face:NULL;
    const font_source_t *source=fonts_source(role);
    uint32_t book_gen=bf?bf->generation:0;
    uint32_t font_gen=source?source->id.generation:0;
    uint32_t generation=bf?book_gen:font_gen;
    measure_entry_t *slot=NULL;
    if ((role==FONT_READER || role==FONT_SYSTEM) && px) {
        slot=measure_slot(role,cp,px);
        if (measure_match(slot,role,cp,px,book_gen,font_gen) &&
            ((!c && !pixels) || slot->empty)) {
            if (bounds) *bounds=slot->value.ink;
            if (metrics) *metrics=slot->value;
            return slot->value.advance;
        }
    }
    mask_cache_t **pool=role!=FONT_READER?&system_masks:
                        ((flags&GLYPH_CHROME_CACHE) && !bf)?&chrome_masks:&reader_masks;
    mask_entry_t *hit=lookup(*pool,cp,px,generation);
    crf_glyph g;
    int baseline;
    int weight=(role==FONT_READER?fonts_weight():0)+extra_weight;
#ifdef MOGO_TAB_TRACE
    uint32_t start=hit?0:native_ms();
#endif
    bool resolved=hit!=NULL;
#ifdef MOGO_ACPU_FONT
    if (!resolved && !bf && source && pool==&reader_masks && (c || pixels))
        resolved=font_prefetch_take(&source->id,cp,px,&g,&baseline,mask,sizeof mask);
#endif
    if (!resolved) resolved=resolve_with_book(bf,source,cp,px,c || pixels,&g,&baseline);
#ifdef MOGO_TAB_TRACE
    if (!hit) tab_font(native_elapsed(start),0);
#endif
    if (resolved) {
        const uint8_t *alpha=mask;
        if (hit) {
            g=hit->glyph;
            baseline=hit->baseline;
            alpha=(*pool)->bytes+hit->position%(*pool)->capacity;
            if (hit->packed && (c || pixels)) {
                unpack_mask(mask,alpha,g.bitmap_size);
                alpha=mask;
            }
        }
        int bottom=baseline-g.ofs_y;
        ui_ink_t ib={g.ofs_x,bottom-(int)g.box_h,g.ofs_x+(int)g.box_w,bottom};
        if (bounds) *bounds=ib;
        int asc=baseline>0?baseline:(int)px*4/5;
        if (flags&UI_GLYPH_BASELINE) y-=asc;
        int desc=bottom>asc?bottom-asc:(int)px/5;
        ui_glyph_metrics_t measured={g.advance_px,asc,desc,ib};
        if (metrics) *metrics=measured;
        if (slot && fonts_source(role)==source) {
            bool was_empty=measure_match(slot,role,cp,px,book_gen,font_gen) && slot->empty;
            bool empty=was_empty || ((c || pixels) && !g.bitmap_size);
            *slot=(measure_entry_t){cp,px,book_gen,font_gen,measured,(uint8_t)(role+1),empty?1u:0u};
        }
        if ((c || pixels) && g.bitmap_size && g.bitmap_offset<sizeof mask && g.stride>=g.box_w &&
            g.bitmap_size<=sizeof mask-g.bitmap_offset && g.stride && g.box_h<=g.bitmap_size/g.stride) {
            if (!hit) remember(pool,cp,px,generation,baseline,g);
            int top=y+baseline-(int)g.box_h-g.ofs_y;
            int aa=role==FONT_READER?reader_aa_mode:0;
            bool italic=(flags&UI_GLYPH_ITALIC)!=0;
            bool rot_cw=(flags&UI_GLYPH_ROTATE_CW)!=0;
            /* Portrait GRAY4 is column-major. Write a full glyph column in
             * sequence when the caller has already invalidated the box. */
            int left=x+g.ofs_x;
            if (c && c->bits && !pixels && !c->rotation && !italic && !rot_cw &&
                left>=0 && top>=0 && left<=MOGO_WIDTH-(int)g.box_w && top<=MOGO_HEIGHT-(int)g.box_h &&
                left>=c->dirty.x && top>=c->dirty.y && left+(int)g.box_w<=c->dirty.x+c->dirty.w &&
                top+(int)g.box_h<=c->dirty.y+c->dirty.h) {
                for (unsigned col=0;col<g.box_w;col++) {
                    uint8_t *dst=c->bits+(left+col)*(MOGO_HEIGHT/2);
                    for (unsigned row=0;row<g.box_h;row++) {
                        const uint8_t *line=alpha+g.bitmap_offset+row*g.stride;
                        int a=glyph_alpha(line,col,g.box_w,weight,aa);
                        if (!a) continue;
                        unsigned gray=(a*ink+(255-a)*paper+127)/255;
                        unsigned py=top+row, shift=(py&1)*4;
                        dst[py/2]=(dst[py/2]&~(15u<<shift))|((gray&15u)<<shift);
                    }
                }
                return g.advance_px;
            }
            for (unsigned row=0;row<g.box_h;row++) {
                const uint8_t *line=alpha+g.bitmap_offset+row*g.stride;
                int shear=italic?(int)(g.box_h-row)/5:0;
                for (unsigned col=0;col<g.box_w;col++) {
                    int a=glyph_alpha(line,col,g.box_w,weight,aa);
                    if (!a) continue;
                    int dx,dy;
                    if (rot_cw) {
                        /* Rotate glyph 90 deg CW around its cell box for vertical runs. */
                        int lx=g.ofs_x+(int)col;
                        int ly=baseline-(int)g.box_h-g.ofs_y+(int)row;
                        dx=x+(int)px-1-ly;
                        dy=y+lx;
                    } else {
                        dx=x+g.ofs_x+(int)col+shear;
                        dy=top+(int)row;
                    }
                    unsigned gray=(a*ink+(255-a)*paper+127)/255;
                    if (pixels) {
                        if ((unsigned)dx<width && (unsigned)dy<height) pixels[dy*width+dx]=gray*17;
                    } else mogo_pixel(c,dx,dy,gray);
                }
            }
        }
        return g.advance_px;
    }
    if (cp==0x25a1) {
        if (metrics) *metrics=(ui_glyph_metrics_t){(int)px,(int)px*4/5,(int)px/5,{0,0,(int)px,(int)px}};
        return (int)px;
    }
    return render_glyph_ex(role,c,pixels,width,height,x,y,0x25a1,px,ink,paper,extra_weight,flags,bounds,metrics);
}

static int render_glyph(font_role_t role,mogo_canvas_t *c,uint8_t *pixels,unsigned width,unsigned height,
                  int x,int y,uint32_t cp,unsigned px,int ink,int paper,ui_ink_t *bounds)
{
    return render_glyph_ex(role,c,pixels,width,height,x,y,cp,px,ink,paper,0,0,bounds,NULL);
}

int ui_text_glyph(mogo_canvas_t *c,int x,int y,uint32_t cp,unsigned px,int ink,int paper,
                  bool reader,ui_ink_t *bounds) {
    return render_glyph_ex(reader?FONT_READER:FONT_SYSTEM,c,NULL,0,0,x,y,cp,px,ink,paper,0,
                           reader?GLYPH_CHROME_CACHE:0,bounds,NULL);
}

int ui_text_glyph_styled(mogo_canvas_t *c,int x,int y,uint32_t cp,unsigned px,int ink,int paper,
                         bool reader,int extra_weight,unsigned flags,ui_glyph_metrics_t *metrics) {
    if (flags&UI_GLYPH_BOLD) extra_weight+=6;
    return render_glyph_ex(reader?FONT_READER:FONT_SYSTEM,c,NULL,0,0,x,y,cp,px,ink,paper,
                           extra_weight,flags,NULL,metrics);
}

int glyph(mogo_canvas_t *c,int x,int y,uint32_t cp,unsigned size,int ink,int paper)
{
    static const unsigned pixels[]={24,28,36};
    return render_glyph(FONT_SYSTEM,c,NULL,0,0,x,y,cp,(pixels[size<3?size:1]*zoom+50)/100,ink,paper,NULL);
}
int reader_glyph(mogo_canvas_t *c,int x,int y,uint32_t cp,unsigned size,int ink,int paper) {
    static const unsigned pixels[]={24,28,36};
    unsigned px=size>=18?(size>90?90:size):pixels[size<3?size:1];
    return render_glyph(FONT_READER,c,NULL,0,0,x,y,cp,px,ink,paper,NULL);
}
int sample_glyph(mogo_canvas_t *c,int x,int y,uint32_t cp,unsigned size,int ink,int paper) {
    return render_glyph(FONT_SAMPLE,c,NULL,0,0,x,y,cp,size?36:24,ink,paper,NULL);
}
int book_cover_glyph(uint8_t *pixels,unsigned width,unsigned height,int x,int y,
                     uint32_t cp,unsigned px,unsigned ink,unsigned paper)
{
    return render_glyph(FONT_SYSTEM,NULL,pixels,width,height,x,y,cp,px,ink,paper,NULL);
}

/* Measure ink bounds relative to the same line origin as render_glyph(). */
void dashboard_bounds(uint32_t cp,unsigned px,int *top,int *bottom) {
    const font_source_t *source=fonts_source(FONT_SYSTEM);
    uint32_t font_gen=source?source->id.generation:0;
    mask_entry_t *hit=lookup(system_masks,cp,px,font_gen);
    ui_ink_t ib;
    if (hit) {
        if (!hit->glyph.box_h) return;
        int end=hit->baseline-hit->glyph.ofs_y;
        ib=(ui_ink_t){hit->glyph.ofs_x,end-(int)hit->glyph.box_h,hit->glyph.ofs_x+(int)hit->glyph.box_w,end};
    } else {
        measure_entry_t *slot=px?measure_slot(FONT_SYSTEM,cp,px):NULL;
        if (measure_match(slot,FONT_SYSTEM,cp,px,0,font_gen)) {
            ib=slot->value.ink;
            if (ib.bottom<=ib.top) return;
        } else {
            crf_glyph g;
            int baseline;
#ifdef MOGO_TAB_TRACE
            uint32_t start=native_ms();
#endif
            bool ok=resolve(source,cp,px,false,&g,&baseline);
#ifdef MOGO_TAB_TRACE
            tab_font(native_elapsed(start),0);
#endif
            if (!ok) return;
            int end=baseline-g.ofs_y;
            ib=(ui_ink_t){g.ofs_x,end-(int)g.box_h,g.ofs_x+(int)g.box_w,end};
            if (slot && fonts_source(FONT_SYSTEM)==source) {
                int asc=baseline>0?baseline:(int)px*4/5;
                int desc=end>asc?end-asc:(int)px/5;
                *slot=(measure_entry_t){cp,px,0,font_gen,{g.advance_px,asc,desc,ib},(uint8_t)(FONT_SYSTEM+1),0};
            }
            if (!g.box_h) return;
        }
    }
    if (ib.top<*top) *top=ib.top;
    if (ib.bottom>*bottom) *bottom=ib.bottom;
}

/* E4P cards specify actual pixel sizes independent of the settings menu zoom. */
int dashboard_glyph(mogo_canvas_t *c,int x,int y,uint32_t cp,unsigned px,int ink,int paper) {
    return render_glyph(FONT_SYSTEM,c,NULL,0,0,x,y,cp,px,ink,paper,NULL);
}
