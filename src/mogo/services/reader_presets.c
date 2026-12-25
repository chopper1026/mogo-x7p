// SPDX-License-Identifier: GPL-3.0-only
/* Five X7P styles per card. Only the X7P1 layout is accepted. */
#include "reader_presets.h"
#include "app/reader_pattern.h"
#include "reader_engine/re_utf8_scalar.h"
#include "storage_file.h"
#include "mogo_memory.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define PRIVATE "/.mogo-x7p/reader-presets.bin"
enum { X7P1=0x31503758 };

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t version;
    uint32_t slot_count;
    uint32_t payload_bytes;
    uint32_t payload_crc;
} preset_file_header_t;

typedef struct {
    preset_file_header_t header;
    preset_slot_t slots[PRESET_SLOTS];
} image_t;
_Static_assert(offsetof(reader_format_t,bars)==12,"X7P v1 format prefix");
_Static_assert(offsetof(reader_format_t,font_px)==24,"X7P v2 format prefix");
_Static_assert(offsetof(reader_format_t,title_style)==36,"X7P v3 format prefix");
_Static_assert(sizeof(reader_format_t)==44,"X7P v4 format");
_Static_assert(offsetof(preset_slot_t,face)==96,"X7P v6 prefix");
_Static_assert(sizeof(preset_slot_t)==388 && sizeof(image_t)==1960,"X7P v6 image");

bool reader_format_valid(const reader_format_t *f) {
    if (!f || !chrome_valid(&f->bars) || f->size>2 || f->spacing>2 || f->margin>2 || f->paper>PAPER_DOTS ||
        f->line>3 || f->follow>1 || f->offset<-8 || f->offset>8 || f->offset%2) return false;
    for (int i=0;i<BOOK_GUIDE_FIELDS;i++) if (f->guide.level[i]>=BOOK_GUIDE_LEVELS) return false;
    if (f->font_px) {
        if (f->font_px<READER_PX_MIN || f->font_px>READER_PX_MAX ||
            f->margin_left>READER_MARGIN_X_MAX || f->margin_left%READER_MARGIN_STEP ||
            f->margin_right>READER_MARGIN_X_MAX || f->margin_right%READER_MARGIN_STEP ||
            f->margin_top>READER_MARGIN_Y_MAX || f->margin_top%READER_MARGIN_STEP ||
            f->margin_bottom>READER_MARGIN_Y_MAX || f->margin_bottom%READER_MARGIN_STEP ||
            f->line_pct<READER_LINE_PCT_MIN || f->line_pct>READER_LINE_PCT_MAX ||
            (f->line_pct-READER_LINE_PCT_MIN)%READER_LINE_PCT_STEP ||
            reader_para_index(f->para_pct)<0 ||
            f->tracking<READER_TRACK_MIN || f->tracking>READER_TRACK_MAX ||
            f->indent>READER_INDENT_MAX ||
            f->indent_adjust<READER_INDENT_ADJ_MIN || f->indent_adjust>READER_INDENT_ADJ_MAX ||
            f->aa>READER_AA_OFF || f->turn_effect>1) return false;
    } else if (f->margin_left || f->margin_right || f->margin_top || f->margin_bottom ||
               f->line_pct || f->para_pct || f->tracking || f->indent || f->indent_adjust ||
               f->aa || f->turn_effect) return false;
    if (f->title_size) {
        if (!f->font_px || f->title_style>=READER_TITLE_COUNT ||
            f->title_size<READER_TITLE_SIZE_MIN || f->title_size>READER_TITLE_SIZE_MAX ||
            (f->title_size-READER_TITLE_SIZE_MIN)%READER_TITLE_SIZE_STEP ||
            f->vertical>1 || f->book_styles>1 || f->book_fonts>1 ||
            f->compact_punct>1 || f->text_ink>1 || f->hide_images>1) return false;
    } else if (f->title_style || f->vertical || f->book_styles || f->book_fonts ||
               f->compact_punct || f->text_ink || f->hide_images) return false;
    return true;
}
static bool clean(const char *s,size_t n) {
    while (n) {
        uint32_t cp;
        size_t k=re_utf8_read_scalar(s,n,&cp);
        if (!k || cp<32 || cp==127) return false;
        s+=k;
        n-=k;
    }
    return true;
}
static bool valid_slot(const preset_slot_t *p) {
    if (!p->used) {
        const preset_slot_t empty={0};
        return !memcmp(p,&empty,sizeof empty);
    }
    const reader_face_t *f=&p->face;
    const char *path_end=memchr(f->path,0,sizeof f->path);
    if (f->present>1 || f->reserved[0] || f->reserved[1] || !path_end ||
        (!f->present && (f->weight || *f->path)) || f->weight < -FONT_WEIGHT_LIMIT ||
        f->weight>FONT_WEIGHT_LIMIT || !clean(f->path,path_end-f->path)) return false;
    const char *end=memchr(p->name,0,sizeof(p->name));
    return p->used==1 && end && clean(p->name,end-p->name) && !p->reserved[0] &&
           !p->reserved[1] && !p->reserved[2] && reader_format_valid(&p->format);
}
bool preset_decode(const void *data,size_t size,preset_slot_t out[PRESET_SLOTS]) {
    if (!data || !out || size<sizeof(preset_file_header_t) || size>32768) return false;
    preset_file_header_t h;
    memcpy(&h,data,sizeof(h));
    const uint8_t *bytes=(const uint8_t *)data+sizeof(h);
    size_t left=size-sizeof(h);
    if (h.slot_count!=PRESET_SLOTS || left!=h.payload_bytes || storage_crc32(bytes,left)!=h.payload_crc) return false;
    if (h.magic!=X7P1 || !h.version || h.version>6) return false;
    size_t stride=h.version==1?608:h.version==2?620:h.version==3?76:h.version==4?368:h.version==5?380:sizeof(preset_slot_t);
    if (left!=stride*PRESET_SLOTS) return false;
    // V1-v5 already stored normalized settings. Migrate cleanly into v6.
    for (unsigned i=0;i<PRESET_SLOTS;i++,bytes+=stride) {
        preset_slot_t *p=out+i;
        memset(p,0,sizeof *p);
        if (h.version==6) {
            memcpy(p,bytes,stride);
        } else if (h.version==5) {
            memcpy(&p->format,bytes,36);
            memcpy(p->name,bytes+36,PRESET_NAME);
            memcpy(&p->used,bytes+36+PRESET_NAME,4);
            memcpy(&p->face,bytes+88,sizeof p->face);
        } else if (h.version>=3) {
            memcpy(&p->format,bytes,24);
            memcpy(p->name,bytes+24,PRESET_NAME);
            memcpy(&p->used,bytes+24+PRESET_NAME,4);
            if (h.version==4) memcpy(&p->face,bytes+76,sizeof p->face);
        } else {
            size_t format=h.version==1?12:24;
            memcpy(&p->format,bytes,format);
            memcpy(p->name,bytes+format,PRESET_NAME);
            const uint8_t *flags=bytes+format+PRESET_NAME;
            p->used=flags[0];
            unsigned extra=flags[2]+256u*flags[3];
            if (extra>544 || flags[1]>p->used || !!extra!=flags[1]) return false;
            if (h.version==1 && p->used) p->format.bars=chrome_defaults(false);
        }
        if (!valid_slot(p)) return false;
    }
    return true;
}
enum { ABSENT,VALID,DAMAGED,STOP };
static int read_slots(preset_store_t *s) {
    char path[STORAGE_PATH_MAX];
    if (snprintf(path,sizeof(path),"%s" PRIVATE,s->root)>=(int)sizeof(path) ||
        storage_file_writers(path) || !storage_file_recover(path)) return STOP;
    struct stat st;
    if (stat(path,&st)!=0) return errno==ENOENT || errno==-ENOENT?ABSENT:STOP;
    if (!S_ISREG(st.st_mode) || st.st_size<20 || st.st_size>32768) return DAMAGED;
    size_t n=st.st_size;
    unsigned char *bytes=mogo_alloc(n);
    if (!bytes) return STOP;
    FILE *fp=fopen(path,"rb");
    bool ok=fp && fread(bytes,1,n,fp)==n && fgetc(fp)==EOF && !ferror(fp);
    if (fp && fclose(fp)) ok=false;
    int result=STOP;
    if (ok) {
        preset_file_header_t h;
        memcpy(&h,bytes,sizeof(h));
        if (h.magic==X7P1 && h.version>6) result=STOP;
        else result=preset_decode(bytes,n,s->slots)?VALID:DAMAGED;
    }
    mogo_free(bytes);
    return result;
}
static bool session_ok(const preset_store_t *s) {
    return storage_card_io_available() && storage_session_valid(STORAGE_SD,s->session);
}
bool presets_current(const preset_store_t *s) {
    return s->loaded && session_ok(s) && s->revision==storage_revision();
}
bool presets_open(preset_store_t *s,const char *root,uint32_t session) {
    memset(s,0,sizeof(*s));
    s->root=root;
    s->session=session;
    storage_lock();
    s->revision=storage_revision();
    int status=session_ok(s)?read_slots(s):STOP;
    s->loaded=(status==VALID || status==ABSENT) && session_ok(s) && s->revision==storage_revision();
    storage_unlock();
    if (!s->loaded) memset(s->slots,0,sizeof(s->slots));
    return s->loaded;
}
bool presets_change(preset_store_t *s,unsigned i,const preset_slot_t *next) {
    if (i>=PRESET_SLOTS || !next || !valid_slot(next) || !presets_current(s)) return false;
    image_t *image=mogo_alloc(sizeof(*image));
    preset_store_t *check=mogo_alloc(sizeof(*check));
    if (!image || !check) { mogo_free(image); mogo_free(check); return false; }
    memcpy(image->slots,s->slots,sizeof(image->slots));
    image->slots[i]=*next;
    image->header=(preset_file_header_t){X7P1,6,PRESET_SLOTS,sizeof(image->slots),
                                        storage_crc32(image->slots,sizeof(image->slots))};
    char path[STORAGE_PATH_MAX];
    snprintf(path,sizeof(path),"%s" PRIVATE,s->root);
    storage_lock();
    bool ok=presets_current(s) && presets_open(check,s->root,s->session) &&
            !memcmp(check->slots,s->slots,sizeof(s->slots)) && !storage_file_writers(path) &&
            storage_file_replace_session(path,image,sizeof(*image),s->session) &&
            presets_open(check,s->root,s->session) && !memcmp(check->slots,image->slots,sizeof(image->slots));
    if (ok) *s=*check;
    storage_unlock();
    mogo_free(image);
    mogo_free(check);
    return ok;
}
