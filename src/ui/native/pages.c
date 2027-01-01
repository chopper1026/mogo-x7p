// SPDX-License-Identifier: GPL-3.0-only
#include "mogo_native.h"
#include "tab_trace.h"
#include "lock_view.h"
#include "quick.h"
#include "settings_screen.h"
#include "tts_setup.h"
#include "services/tts.h"
#include "wifi_screen.h"
#include "bluetooth_screen.h"
#include "transfer_screen.h"
#include "app/ui_keyboard.h"
#include "mogo_memory.h"
#include "services/screenshot.h"
#include "storage_file.h"
#include "system_time.h"
#include "ui_settings_internal.h"
#include "platform/epd_locale_internal.h"
#include "platform/epd_lock_internal.h"
#include "platform/epd_power.h"
#include "platform/app_recovery.h"
#include "boards/board_service.h"
#include "power_samples.h"
#include "epd_waveform.h"
#include "system_reset.h"
#include "oobe_store.h"
#include "usb_card_reader.h"
#include "storage_internal.h"
#include "frontlight.h"
#include "portal/portal.h"
#include "net/wlan_service.h"
#include "app/reader.h"
#include "app/power_usage.h"
#include "app/power_dialog.h"
#include "app/log_view.h"
#include "app/upgrade_view.h"
#include "cloud/epd_cloud.h"
#include "system_info.h"
#include "app/nav_theme.h"
#include "app/reader_input.h"
#include "app/shelf.h"
#include "app/wallpaper_picker.h"
#include "app/gallery_view.h"
#include "display/image_tone.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static mogo_canvas_t *canvas;
static native_page_t page, before_lock, before_power;
static bool dirty, english, tracking, off_tab, background_pending;
static char notice[96];
static ui_power_selection_t usage;
static bool show_diagnostic;
static power_view_t energy;
static device_log_status_t log_view;
static epd_ota_snapshot_t upgrade;
static upgrade_mode_t upgrade_mode;
static bool show_offer, upgrade_from_home;
static upgrade_consent_t upgrade_consent;
static uint32_t progress_at, prompt_polled;
static uint32_t upgrade_session;
static bool confirm_clear;
static log_send_view_t upload;
static uint32_t log_checked;
static uint32_t usage_updated;
static uint32_t energy_time(void) {
    int64_t utc=system_time_get_utc();
    return system_time_utc_valid(utc)?(uint32_t)utc:0;
}
static void energy_draw(bool charts) {
    if (show_diagnostic) {
        battery_snapshot_t b;
        battery_get_snapshot(&b);
        int level=history_level(&b,rt_tick_get());
        ui_power_diagnostic_draw(canvas,native_power_diagnostic(),level,b.voltage_mv,english);
        usage_updated=native_ms();
        return;
    }
    system_time_settings_t time;
    system_time_get_settings(&time);
    int previous=energy.level;
    bool charging=energy.live.charging;
    unsigned used=energy.used,gained=0,now_gained=0;
    for (int i=0;i<energy.count;i++) gained+=energy.period[i].gained;
    bool measured=energy.measured;
    power_history_view(&energy,usage.week,energy_time(),time.timezone_minutes);
    for (int i=0;i<energy.count;i++) now_gained+=energy.period[i].gained;
    charts=charts && previous==energy.level && charging==energy.live.charging &&
        used==energy.used && gained==now_gained && measured==energy.measured;
    int top=charts?UI_POWER_USAGE_CHARTS_TOP:UI_POWER_USAGE_CONTENT_TOP;
    mogo_fill(canvas,(mogo_rect_t){0,top,WIDTH,UI_POWER_USAGE_CONTENT_BOTTOM-top},15);
    ui_power_usage_draw(canvas,&energy,usage.selected,charts,english);
    usage_updated=native_ms();
}
static gallery_t album;
static bool choosing,choosing_bookmark,wall_rot_open,ticket_gallery_open,menu,toast,edge;
static uint8_t side_edge;
static bool side_deferred,root_zone;
enum { SIDE_NONE=0, SIDE_LEFT=1, SIDE_RIGHT=2 };
static bool album_show_all_wall,album_show_all_cover,album_show_all_off;
static bool album_crop_pref;
static uint8_t wall_browse[2];
static bool wall_custom_fit[2],wall_bookmark_fit;
static int album_page,album_preview=-1;
static int ticket_scope,ticket_page;
static unsigned wall_rot_count;
static bool wall_cover_warmed,wall_album_wait_redraw;

enum {
    WALL_TW=120, WALL_TH=214, WALL_TBYTES=WALL_TW*WALL_TH/2,
    WALL_RAM_SLOTS=16, WALL_DISK_SLOTS=128,
    WALL_LARGE_W=252, WALL_LARGE_H=448,
    WTHUMB_EMPTY=0, WTHUMB_READY=1, WTHUMB_FAILED=2
};
#define WALL_THUMB_DIR STORAGE_SD_ROOT "/.mogo-x7p/wthumbs"
#define WALL_THUMB_MAGIC 0x31545758u
#define WALL_THUMB_VER 1u

typedef struct {
    uint32_t magic,version,checksum;
    uint16_t width,height;
    uint8_t mode_tag,reserved[3];
    uint64_t key;
} wall_thumb_hdr_t;

typedef struct {
    char path[STORAGE_PATH_MAX];
    uint32_t session,rev,used;
    uint8_t mode_tag,state;
    uint8_t *bits;
} wall_thumb_slot_t;

static wall_thumb_slot_t wall_ram[WALL_RAM_SLOTS];
static uint32_t wall_ram_clock;
static struct {
    char path[STORAGE_PATH_MAX];
    uint32_t session,rev;
    bool crop,bookmark;
    uint8_t state;
    uint8_t *gray,*alpha;
    unsigned w,h;
} wall_large;
static struct {
    uint8_t *bits[TICKET_STYLE_COUNT];
    uint8_t state[TICKET_STYLE_COUNT];
    uint32_t key;
    bool wait_redraw;
} wall_ticket_cache;
static struct {
    uint8_t *bits;
    uint8_t state;
    uint32_t session;
    bool lang;
} wall_collage_cache;

static bool wall_decode_cancelled(void *ctx) {
    (void)ctx;
    return native_input_pending() || storage_release_requested();
}
static uint64_t wall_fnv1a(uint64_t h,const void *data,size_t n) {
    const uint8_t *p=data;
    while (n--) h=(h^*p++)*UINT64_C(1099511628211);
    return h;
}
static uint64_t wall_thumb_key(const char *path,const struct stat *st,uint8_t tag) {
    uint64_t h=wall_fnv1a(UINT64_C(14695981039346656037),path,strlen(path)+1);
    int64_t sz=(int64_t)st->st_size,mt=(int64_t)st->st_mtime;
    h=wall_fnv1a(h,&sz,sizeof sz);
    h=wall_fnv1a(h,&mt,sizeof mt);
    return wall_fnv1a(h,&tag,sizeof tag);
}
static uint8_t wall_mode_tag(bool bookmark,bool crop) {
    return (uint8_t)((bookmark?2u:0u)|(crop?0u:1u));
}
static void wall_large_clear(void) {
    mogo_free(wall_large.gray);
    mogo_free(wall_large.alpha);
    memset(&wall_large,0,sizeof wall_large);
}
static void wall_ticket_cache_clear(void) {
    for (int i=0;i<TICKET_STYLE_COUNT;i++) {
        mogo_free(wall_ticket_cache.bits[i]);
        wall_ticket_cache.bits[i]=NULL;
        wall_ticket_cache.state[i]=WTHUMB_EMPTY;
    }
    wall_ticket_cache.key=0;
    wall_ticket_cache.wait_redraw=false;
}
static void wall_collage_cache_clear(void) {
    mogo_free(wall_collage_cache.bits);
    memset(&wall_collage_cache,0,sizeof wall_collage_cache);
}
static void wall_ram_clear(void) {
    for (int i=0;i<WALL_RAM_SLOTS;i++) {
        mogo_free(wall_ram[i].bits);
        memset(&wall_ram[i],0,sizeof wall_ram[i]);
    }
    wall_ram_clock=0;
}
static void album_cache_clear(void) {
    wall_large_clear();
    wall_album_wait_redraw=false;
}
static void wall_all_cache_clear(void) {
    wall_ram_clear();
    wall_large_clear();
    wall_ticket_cache_clear();
    wall_collage_cache_clear();
    wall_cover_warmed=false;
    wall_album_wait_redraw=false;
}
static wall_thumb_slot_t *wall_ram_find(const char *path,uint8_t tag,uint32_t session) {
    if (!path || !*path) return NULL;
    uint32_t rev=storage_path_revision(path);
    for (int i=0;i<WALL_RAM_SLOTS;i++) {
        if (wall_ram[i].state==WTHUMB_EMPTY) continue;
        if (wall_ram[i].mode_tag==tag && wall_ram[i].session==session &&
            wall_ram[i].rev==rev && !strcmp(wall_ram[i].path,path)) {
            wall_ram[i].used=++wall_ram_clock;
            return &wall_ram[i];
        }
    }
    return NULL;
}
static wall_thumb_slot_t *wall_ram_alloc(const char *path,uint8_t tag,uint32_t session) {
    wall_thumb_slot_t *slot=wall_ram_find(path,tag,session);
    if (!slot) {
        slot=&wall_ram[0];
        for (int i=0;i<WALL_RAM_SLOTS;i++) {
            if (wall_ram[i].state==WTHUMB_EMPTY) { slot=&wall_ram[i]; break; }
            if (wall_ram[i].used<slot->used) slot=&wall_ram[i];
        }
        mogo_free(slot->bits);
        memset(slot,0,sizeof *slot);
        snprintf(slot->path,sizeof slot->path,"%s",path);
        slot->mode_tag=tag;
        slot->session=session;
    }
    slot->rev=storage_path_revision(path);
    slot->used=++wall_ram_clock;
    return slot;
}
static bool wall_thumb_disk_load(const char *path,uint8_t tag,uint32_t session,uint8_t *bits) {
    if (!path || !*path || !bits || !storage_card_io_available() ||
        !storage_session_valid(STORAGE_SD,session) || wall_decode_cancelled(NULL)) return false;
    bool ok=false;
    storage_lock();
    struct stat st;
    if (storage_card_io_available() && storage_session_valid(STORAGE_SD,session) &&
        !storage_file_writers(path) && !stat(path,&st) && S_ISREG(st.st_mode) &&
        st.st_size>0 && (uint64_t)st.st_size<=PHOTO_BYTES_LIMIT) {
        uint64_t key=wall_thumb_key(path,&st,tag);
        char file[STORAGE_PATH_MAX];
        snprintf(file,sizeof file,WALL_THUMB_DIR "/%03u.bin",(unsigned)(key%WALL_DISK_SLOTS));
        FILE *f=fopen(file,"rb");
        if (f) {
            wall_thumb_hdr_t h={0};
            if (fread(&h,1,sizeof h,f)==sizeof h &&
                h.magic==WALL_THUMB_MAGIC && h.version==WALL_THUMB_VER &&
                h.width==WALL_TW && h.height==WALL_TH && h.mode_tag==tag && h.key==key &&
                fread(bits,1,WALL_TBYTES,f)==WALL_TBYTES &&
                storage_crc32(bits,WALL_TBYTES)==h.checksum)
                ok=true;
            fclose(f);
        }
    }
    storage_unlock();
    return ok;
}
static void wall_thumb_disk_save(const char *path,uint8_t tag,uint32_t session,const uint8_t *bits) {
    if (!path || !*path || !bits || !storage_card_io_available() ||
        !storage_session_valid(STORAGE_SD,session) || storage_release_requested()) return;
    storage_lock();
    struct stat st;
    if (storage_card_io_available() && storage_session_valid(STORAGE_SD,session) &&
        !storage_release_requested() && !storage_file_writers(path) &&
        !stat(path,&st) && S_ISREG(st.st_mode) && st.st_size>0 &&
        storage_mkdirs(WALL_THUMB_DIR)) {
        uint64_t key=wall_thumb_key(path,&st,tag);
        char file[STORAGE_PATH_MAX],tmp[STORAGE_PATH_MAX];
        snprintf(file,sizeof file,WALL_THUMB_DIR "/%03u.bin",(unsigned)(key%WALL_DISK_SLOTS));
        snprintf(tmp,sizeof tmp,"%s.tmp",file);
        wall_thumb_hdr_t h={
            .magic=WALL_THUMB_MAGIC,.version=WALL_THUMB_VER,
            .checksum=storage_crc32(bits,WALL_TBYTES),
            .width=WALL_TW,.height=WALL_TH,.mode_tag=tag,.key=key
        };
        FILE *f=fopen(tmp,"wb");
        if (f) {
            bool wrote=fwrite(&h,1,sizeof h,f)==sizeof h && fwrite(bits,1,WALL_TBYTES,f)==WALL_TBYTES;
            if (fclose(f)) wrote=false;
            if (wrote) { remove(file); if (rename(tmp,file)) remove(tmp); }
            else remove(tmp);
        }
    }
    storage_unlock();
}
static uint8_t wall_sample_bg_gray(int x,int y) {
    if (x<10 || x>=WALL_TW-10 || y<8 || y>=WALL_TH-10) return 255;
    if (y<12) return x<WALL_TW/2?187:255;
    if (y<20) return 255;
    int row=(y-20)/10,in=(y-20)%10;
    if (in>=3 || row>=18) return 255;
    int ind=(row%5==0)?18:10;
    int end=WALL_TW-10-((row%5==4)?34:((row*37)%19));
    return (x>=ind && x<end)?204:255;
}
static uint8_t *wall_thumb_pack(const uint8_t *gray,const uint8_t *alpha,unsigned w,unsigned h,
                                bool crop,bool bookmark) {
    if (!gray || !w || !h) return NULL;
    uint8_t *bits=mogo_alloc(WALL_TBYTES);
    if (!bits) return NULL;
    unsigned sx0=0,sy0=0,sw=w,sh=h;
    int dx0=0,dy0=0,dw=WALL_TW,dh=WALL_TH;
    if (crop) {
        if ((uint64_t)WALL_TW*h>=(uint64_t)WALL_TH*w) {
            sh=(unsigned)((uint64_t)WALL_TH*w/WALL_TW);
            if (!sh) sh=1;
            if (sh>h) sh=h;
            sy0=(h-sh)/2;
        } else {
            sw=(unsigned)((uint64_t)WALL_TW*h/WALL_TH);
            if (!sw) sw=1;
            if (sw>w) sw=w;
            sx0=(w-sw)/2;
        }
    } else {
        if ((uint64_t)w*WALL_TH>(uint64_t)h*WALL_TW) dh=(int)((uint64_t)h*WALL_TW/w);
        else dw=(int)((uint64_t)w*WALL_TH/h);
        if (dw<1) dw=1;
        if (dh<1) dh=1;
        dx0=(WALL_TW-dw)/2;
        dy0=(WALL_TH-dh)/2;
    }
    for (int y=0;y<WALL_TH;y++) {
        bool in_y=y>=dy0 && y<dy0+dh;
        unsigned sy=in_y?sy0+(unsigned)((uint64_t)(y-dy0)*sh/(unsigned)dh):0;
        const uint8_t *grow=gray+(size_t)sy*w;
        const uint8_t *arow=alpha?alpha+(size_t)sy*w:NULL;
        for (int x=0;x<WALL_TW;x+=2) {
            uint8_t pair=0;
            for (int k=0;k<2;k++) {
                int px=x+k;
                uint8_t out=bookmark?wall_sample_bg_gray(px,y):255;
                if (in_y && px>=dx0 && px<dx0+dw) {
                    unsigned sx=sx0+(unsigned)((uint64_t)(px-dx0)*sw/(unsigned)dw);
                    if (bookmark && arow) {
                        uint8_t a=arow[sx];
                        if (a>=8) {
                            uint8_t fg=ui_image_cover_tone(grow[sx],100);
                            out=a>=248?fg:(uint8_t)((fg*(unsigned)a+out*(255u-a)+127u)/255u);
                        }
                    } else {
                        out=ui_image_wallpaper_tone(grow[sx]);
                    }
                }
                uint8_t q=ui_image_dither_gray(out,px,y)>>4;
                pair|=(uint8_t)(k?(q<<4):q);
            }
            bits[(y*WALL_TW+x)/2]=pair;
        }
    }
    return bits;
}
static void wall_blit_thumb(mogo_canvas_t *c,mogo_rect_t r,const uint8_t *bits) {
    if (!c || !bits || r.w<=0 || r.h<=0) return;
    for (int y=0;y<r.h;y++) {
        int sy=y*WALL_TH/r.h;
        const uint8_t *row=bits+(size_t)sy*(WALL_TW/2);
        for (int x=0;x<r.w;x++) {
            int sx=x*WALL_TW/r.w;
            uint8_t b=row[sx>>1];
            mogo_pixel(c,r.x+x,r.y+y,(sx&1)?(b>>4):(b&15));
        }
    }
}
static void wall_draw_loading(mogo_canvas_t *c,mogo_rect_t r) {
    mogo_fill(c,r,15);
    ui_line_px(c,r.x+r.w/2,r.y+r.h/2,r.w-12,40,ui_px(20),
               english?"Loading":"加载中",ALIGN_CENTER,6,15,UI_FIT);
}
static bool wall_ensure_thumb(const char *path,bool bookmark,bool crop,uint32_t session,bool disk_only) {
    if (!path || !*path || !storage_card_io_available() ||
        !storage_session_valid(STORAGE_SD,session)) return false;
    uint8_t tag=wall_mode_tag(bookmark,crop);
    wall_thumb_slot_t *hit=wall_ram_find(path,tag,session);
    if (hit) return hit->state==WTHUMB_READY;
    uint8_t *bits=mogo_alloc(WALL_TBYTES);
    if (!bits) return false;
    if (wall_thumb_disk_load(path,tag,session,bits)) {
        wall_thumb_slot_t *s=wall_ram_alloc(path,tag,session);
        s->bits=bits;
        s->state=WTHUMB_READY;
        return true;
    }
    mogo_free(bits);
    if (disk_only || wall_decode_cancelled(NULL)) return false;
    bool cancelled=false;
    bits=NULL;
    if (bookmark) {
        uint8_t *g=NULL,*a=NULL;
        unsigned w=0,h=0;
        if (gallery_read_alpha_thumb(path,session,WALL_TW,WALL_TH,
                                     wall_decode_cancelled,NULL,&cancelled,&g,&a,&w,&h)) {
            bits=wall_thumb_pack(g,a,w,h,crop,true);
            mogo_free(g); mogo_free(a);
        }
    } else {
        cover_image_t im={0};
        if (gallery_read_thumb(&im,path,session,WALL_TW,WALL_TH,false,
                               wall_decode_cancelled,NULL,&cancelled)) {
            bits=wall_thumb_pack(im.gray,NULL,im.width,im.height,crop,false);
            mogo_free(im.gray);
        }
    }
    if (cancelled || wall_decode_cancelled(NULL)) {
        mogo_free(bits);
        return false;
    }
    wall_thumb_slot_t *s=wall_ram_alloc(path,tag,session);
    if (bits) {
        s->bits=bits;
        s->state=WTHUMB_READY;
        wall_thumb_disk_save(path,tag,session,bits);
        return true;
    }
    s->state=WTHUMB_FAILED;
    return false;
}
static bool album_show_all_cur(void) {
    if (off_tab) return album_show_all_off;
    return choosing_bookmark?album_show_all_cover:album_show_all_wall;
}
static void album_sample_bg(mogo_canvas_t *c,mogo_rect_t r) {
    mogo_fill(c,r,15);
    int px=r.w/12,py=r.h/14,lh=r.h/26;
    if (px<6) px=6;
    if (py<8) py=8;
    if (lh<6) lh=6;
    int bh=lh/3; if (bh<2) bh=2;
    mogo_fill(c,(mogo_rect_t){r.x+px,r.y+py/2,r.w/3,bh},11);
    int y=r.y+py+lh,mw=r.w-px*2;
    for (int i=0;y+bh<r.y+r.h-py && i<20;i++) {
        int ind=(i%5==0)?px:0;
        int w=mw-ind-((i%5==4)?mw/3:((i*37)%19)*mw/120);
        if (w<mw/4) w=mw/4;
        mogo_fill(c,(mogo_rect_t){r.x+px+ind,y,w,bh},12);
        y+=lh+(i%5==4?lh/2:0);
    }
}
static void wall_probe_album_disk(void) {
    if (!choosing || !album.count || !storage_card_io_available()) return;
    for (int i=0;i<3;i++) {
        unsigned idx=(unsigned)album_page*3u+(unsigned)i;
        if (idx>=album.count || wall_decode_cancelled(NULL)) break;
        (void)wall_ensure_thumb(album.paths[idx],choosing_bookmark,album_crop_pref,album.session,true);
    }
}
static void wall_probe_hero_disk(void) {
    if (choosing || wall_rot_open || ticket_gallery_open || !storage_card_io_available()) return;
    uint8_t mode=wall_browse[off_tab?1:0];
    bool bm=!off_tab && bookmark_wall(mode);
    if (!bm && !custom_wall(mode)) return;
    const char *path=bm?home_wallpaper_bookmark_path():home_wallpaper_path(off_tab);
    if (path && *path)
        (void)wall_ensure_thumb(path,bm,!fit_wall(mode),storage_card_session(),true);
}
static void album_open_list(void) {
    album_cache_clear();
    album_preview=-1;
    if (choosing_bookmark) album_crop_pref=!wall_bookmark_fit;
    else album_crop_pref=!wall_custom_fit[off_tab?1:0];
    bool all=album_show_all_cur();
    gallery_kind_t kind=all?GALLERY_WALL:(choosing_bookmark?GALLERY_COVERS_DIR:GALLERY_WALL_DIR);
    gallery_open(&album,STORAGE_SD_ROOT,NULL,kind);
    const char *sel=choosing_bookmark?home_wallpaper_bookmark_path():home_wallpaper_path(off_tab);
    album_page=0;
    if (sel && *sel) {
        for (unsigned i=0;i<album.count;i++) {
            if (!strcmp(album.paths[i],sel)) { album_page=(int)(i/3u); break; }
        }
    }
    wall_probe_album_disk();
}
static bool album_thumb_draw(mogo_canvas_t *c,mogo_rect_t r,int slot) {
    if (slot<0 || slot>=3) return false;
    unsigned idx=(unsigned)album_page*3u+(unsigned)slot;
    if (idx>=album.count) return false;
    uint8_t tag=wall_mode_tag(choosing_bookmark,album_crop_pref);
    wall_thumb_slot_t *s=wall_ram_find(album.paths[idx],tag,album.session);
    if (!s) {
        wall_album_wait_redraw=true;
        wall_draw_loading(c,r);
        return true;
    }
    if (s->state!=WTHUMB_READY || !s->bits) return false;
    wall_blit_thumb(c,r,s->bits);
    return true;
}
static bool album_large_matches(const char *path) {
    return wall_large.state!=WTHUMB_EMPTY &&
           wall_large.session==album.session &&
           wall_large.rev==storage_path_revision(path) &&
           wall_large.crop==album_crop_pref &&
           wall_large.bookmark==choosing_bookmark &&
           !strcmp(wall_large.path,path);
}
static bool album_large_draw(mogo_canvas_t *c,mogo_rect_t r,int slot) {
    (void)slot;
    if (album_preview<0 || (unsigned)album_preview>=album.count) return false;
    const char *path=album.paths[album_preview];
    if (!album_large_matches(path)) {
        wall_draw_loading(c,r);
        return true;
    }
    if (wall_large.state!=WTHUMB_READY || !wall_large.gray) return false;
    if (choosing_bookmark) {
        album_sample_bg(c,r);
        return bookmark_cover_draw(wall_large.gray,wall_large.alpha,
                                   wall_large.w,wall_large.h,c,r,album_crop_pref);
    }
    cover_image_t im={wall_large.gray,wall_large.w,wall_large.h};
    return gallery_render(&im,c,r,album_crop_pref,true);
}
static uint32_t wall_ticket_cache_key(uint8_t mode) {
    uint32_t k=(uint32_t)(off_tab?1u:0u)|((uint32_t)(mode==WALL_TICKET_COVER?2u:0u))|
               ((uint32_t)(english?4u:0u))|(storage_card_session()<<8);
    return k?k:1u;
}
static uint8_t *wall_render_face_thumb(uint8_t mode,uint8_t ticket_style) {
    uint8_t *buf=mogo_alloc(MOGO_PIXELS/2);
    if (!buf) return NULL;
    uint8_t *packed=NULL;
    mogo_canvas_t tmp;
    if (mogo_canvas_init(&tmp,buf,MOGO_PIXELS/2)) {
        mogo_rect_t box={0,0,WALL_TW,WALL_TH};
        mogo_fill(&tmp,box,15);
        if (native_wallpaper_preview_ex(&tmp,box,mode,off_tab,ticket_style)) {
            packed=mogo_alloc(WALL_TBYTES);
            if (packed) {
                for (int y=0;y<WALL_TH;y++)
                    for (int x=0;x<WALL_TW;x+=2)
                        packed[(y*WALL_TW+x)/2]=(uint8_t)(mogo_gray(&tmp,x,y)|(mogo_gray(&tmp,x+1,y)<<4));
            }
        }
    }
    mogo_free(buf);
    return packed;
}
static bool preview_for_ticket(mogo_canvas_t *c,mogo_rect_t r,uint8_t mode,uint8_t style) {
    if (style>=TICKET_STYLE_COUNT) return false;
    uint32_t key=wall_ticket_cache_key(mode);
    if (wall_ticket_cache.key!=key) wall_ticket_cache_clear();
    if (wall_ticket_cache.state[style]==WTHUMB_EMPTY) {
        wall_ticket_cache.wait_redraw=true;
        wall_draw_loading(c,r);
        return true;
    }
    if (wall_ticket_cache.state[style]!=WTHUMB_READY || !wall_ticket_cache.bits[style]) return false;
    wall_blit_thumb(c,r,wall_ticket_cache.bits[style]);
    return true;
}
static bool preview_for_wall(mogo_canvas_t *c,mogo_rect_t r,uint8_t mode) {
    if (calendar_wall(mode) || clock_wall(mode) || mode==WALL_DEFAULT)
        return native_wallpaper_preview_ex(c,r,mode,off_tab,home_wallpaper_ticket_style(off_tab));
    bool bm=!off_tab && bookmark_wall(mode);
    if (bm || custom_wall(mode)) {
        const char *path=bm?home_wallpaper_bookmark_path():home_wallpaper_path(off_tab);
        if (!path || !*path || !storage_card_io_available()) return false;
        uint8_t tag=wall_mode_tag(bm,!fit_wall(mode));
        wall_thumb_slot_t *s=wall_ram_find(path,tag,storage_card_session());
        if (!s) {
            wall_draw_loading(c,r);
            return true;
        }
        if (s->state!=WTHUMB_READY || !s->bits) return false;
        wall_blit_thumb(c,r,s->bits);
        return true;
    }
    if (ticket_wall(mode))
        return preview_for_ticket(c,r,mode,home_wallpaper_ticket_style(off_tab));
    if (collage_wall(mode)) {
        uint32_t sess=storage_card_session();
        if (wall_collage_cache.state==WTHUMB_EMPTY || wall_collage_cache.session!=sess ||
            wall_collage_cache.lang!=english) {
            wall_draw_loading(c,r);
            return true;
        }
        if (wall_collage_cache.state!=WTHUMB_READY || !wall_collage_cache.bits) return false;
        wall_blit_thumb(c,r,wall_collage_cache.bits);
        return true;
    }
    if (book_wall(mode)) {
        if (!wall_cover_warmed) {
            wall_draw_loading(c,r);
            return true;
        }
        return native_wallpaper_preview_ex(c,r,mode,off_tab,0);
    }
    return native_wallpaper_preview_ex(c,r,mode,off_tab,home_wallpaper_ticket_style(off_tab));
}
static int wall_ticket_slot_id(int slot) {
    static const int starts[5]={0,0,3,4,7};
    static const int counts[5]={TICKET_STYLE_COUNT,3,1,3,3};
    int sc=(ticket_scope>=0 && ticket_scope<5)?ticket_scope:0;
    int idx=ticket_page*3+slot;
    return idx>=0 && idx<counts[sc]?starts[sc]+idx:-1;
}
static bool wall_has_pending_work(bool *visible_out) {
    if (visible_out) *visible_out=false;
    if (page!=N_WALLPAPER || wall_rot_open) return false;
    if (choosing && album_preview>=0) {
        if ((unsigned)album_preview<album.count && storage_card_io_available() &&
            !album_large_matches(album.paths[album_preview])) {
            if (visible_out) *visible_out=true;
            return true;
        }
        return false;
    }
    if (choosing) {
        if (!album.count || !storage_card_io_available()) return false;
        uint8_t tag=wall_mode_tag(choosing_bookmark,album_crop_pref);
        for (int i=0;i<3;i++) {
            unsigned idx=(unsigned)album_page*3u+(unsigned)i;
            if (idx>=album.count) break;
            if (!wall_ram_find(album.paths[idx],tag,album.session)) {
                if (visible_out) *visible_out=true;
                return true;
            }
        }
        int pages=(int)((album.count+2u)/3u);
        if (pages>1) {
            unsigned next_pg=(unsigned)((album_page+1)%pages);
            for (int i=0;i<3;i++) {
                unsigned idx=next_pg*3u+(unsigned)i;
                if (idx>=album.count) break;
                if (!wall_ram_find(album.paths[idx],tag,album.session)) return true;
            }
        }
        return false;
    }
    if (ticket_gallery_open) {
        wallpaper_settings_t prefs=home_wallpaper_settings();
        uint8_t mode=off_tab?prefs.shutdown:prefs.standby;
        if (!ticket_wall(mode)) mode=WALL_TICKET_TRANS;
        uint32_t key=wall_ticket_cache_key(mode);
        for (int i=0;i<3;i++) {
            int id=wall_ticket_slot_id(i);
            if (id<0) break;
            if (wall_ticket_cache.key!=key || wall_ticket_cache.state[id]==WTHUMB_EMPTY) {
                if (visible_out) *visible_out=true;
                return true;
            }
        }
        return false;
    }
    uint8_t mode=wall_browse[off_tab?1:0];
    bool bm=!off_tab && bookmark_wall(mode);
    if (bm || custom_wall(mode)) {
        const char *path=bm?home_wallpaper_bookmark_path():home_wallpaper_path(off_tab);
        if (path && *path && storage_card_io_available() &&
            !wall_ram_find(path,wall_mode_tag(bm,!fit_wall(mode)),storage_card_session())) {
            if (visible_out) *visible_out=true;
            return true;
        }
        return false;
    }
    if (ticket_wall(mode)) {
        uint8_t st=home_wallpaper_ticket_style(off_tab);
        if (wall_ticket_cache.key!=wall_ticket_cache_key(mode) || wall_ticket_cache.state[st]==WTHUMB_EMPTY) {
            if (visible_out) *visible_out=true;
            return true;
        }
        return false;
    }
    if (collage_wall(mode)) {
        if (wall_collage_cache.state==WTHUMB_EMPTY ||
            wall_collage_cache.session!=storage_card_session() ||
            wall_collage_cache.lang!=english) {
            if (visible_out) *visible_out=true;
            return true;
        }
        return false;
    }
    if (book_wall(mode) && !wall_cover_warmed) {
        if (visible_out) *visible_out=true;
        return true;
    }
    return false;
}
bool native_wallpaper_warming(void) {
    if (page!=N_WALLPAPER || dirty || tracking || menu || toast || *notice ||
        native_background_busy() || storage_release_requested()) return false;
    return background_pending || wall_has_pending_work(NULL);
}
static void wall_preview_step(void) {
    if (page!=N_WALLPAPER || dirty || tracking || menu || toast || *notice ||
        native_background_busy() || storage_release_requested()) return;
    if (choosing && album_preview>=0) {
        if ((unsigned)album_preview>=album.count || !storage_card_io_available()) return;
        const char *path=album.paths[album_preview];
        if (album_large_matches(path)) return;
        wall_large_clear();
        bool cancelled=false;
        bool ok=false;
        if (choosing_bookmark) {
            ok=gallery_read_alpha_thumb(path,album.session,WALL_LARGE_W,WALL_LARGE_H,
                                        wall_decode_cancelled,NULL,&cancelled,
                                        &wall_large.gray,&wall_large.alpha,
                                        &wall_large.w,&wall_large.h);
        } else {
            cover_image_t im={0};
            if (gallery_read_thumb(&im,path,album.session,WALL_LARGE_W,WALL_LARGE_H,false,
                                   wall_decode_cancelled,NULL,&cancelled)) {
                wall_large.gray=im.gray;
                wall_large.w=im.width;
                wall_large.h=im.height;
                ok=true;
            }
        }
        if (cancelled || wall_decode_cancelled(NULL)) { wall_large_clear(); return; }
        snprintf(wall_large.path,sizeof wall_large.path,"%s",path);
        wall_large.session=album.session;
        wall_large.rev=storage_path_revision(path);
        wall_large.crop=album_crop_pref;
        wall_large.bookmark=choosing_bookmark;
        wall_large.state=ok?WTHUMB_READY:WTHUMB_FAILED;
        background_pending=true;
        return;
    }
    if (choosing) {
        if (!album.count || !storage_card_io_available()) return;
        uint8_t tag=wall_mode_tag(choosing_bookmark,album_crop_pref);
        for (int i=0;i<3;i++) {
            unsigned idx=(unsigned)album_page*3u+(unsigned)i;
            if (idx>=album.count) break;
            if (!wall_ram_find(album.paths[idx],tag,album.session)) {
                (void)wall_ensure_thumb(album.paths[idx],choosing_bookmark,album_crop_pref,album.session,false);
                if (wall_decode_cancelled(NULL)) return;
                bool all_done=true;
                for (int k=0;k<3;k++) {
                    unsigned j=(unsigned)album_page*3u+(unsigned)k;
                    if (j>=album.count) break;
                    if (!wall_ram_find(album.paths[j],tag,album.session)) { all_done=false; break; }
                }
                if (all_done && wall_album_wait_redraw) {
                    wall_album_wait_redraw=false;
                    background_pending=true;
                }
                return;
            }
        }
        if (wall_album_wait_redraw) {
            wall_album_wait_redraw=false;
            background_pending=true;
            return;
        }
        int pages=(int)((album.count+2u)/3u);
        if (pages>1) {
            unsigned next_pg=(unsigned)((album_page+1)%pages);
            for (int i=0;i<3;i++) {
                unsigned idx=next_pg*3u+(unsigned)i;
                if (idx>=album.count) break;
                if (!wall_ram_find(album.paths[idx],tag,album.session)) {
                    (void)wall_ensure_thumb(album.paths[idx],choosing_bookmark,album_crop_pref,album.session,false);
                    return;
                }
            }
        }
        return;
    }
    if (ticket_gallery_open) {
        wallpaper_settings_t prefs=home_wallpaper_settings();
        uint8_t mode=off_tab?prefs.shutdown:prefs.standby;
        if (!ticket_wall(mode)) mode=WALL_TICKET_TRANS;
        uint32_t key=wall_ticket_cache_key(mode);
        if (wall_ticket_cache.key!=key) { wall_ticket_cache_clear(); wall_ticket_cache.key=key; }
        if (!wall_cover_warmed) { home_wallpaper_preview(true); wall_cover_warmed=true; }
        for (int i=0;i<3;i++) {
            int id=wall_ticket_slot_id(i);
            if (id<0) break;
            if (wall_ticket_cache.state[id]==WTHUMB_EMPTY) {
                uint8_t *bits=wall_render_face_thumb(mode,(uint8_t)id);
                wall_ticket_cache.bits[id]=bits;
                wall_ticket_cache.state[id]=bits?WTHUMB_READY:WTHUMB_FAILED;
                bool all_done=true;
                for (int k=0;k<3;k++) {
                    int jd=wall_ticket_slot_id(k);
                    if (jd>=0 && wall_ticket_cache.state[jd]==WTHUMB_EMPTY) { all_done=false; break; }
                }
                if (all_done && wall_ticket_cache.wait_redraw) {
                    wall_ticket_cache.wait_redraw=false;
                    background_pending=true;
                }
                return;
            }
        }
        if (wall_ticket_cache.wait_redraw) { wall_ticket_cache.wait_redraw=false; background_pending=true; }
        return;
    }
    uint8_t mode=wall_browse[off_tab?1:0];
    bool bm=!off_tab && bookmark_wall(mode);
    if (bm || custom_wall(mode)) {
        const char *path=bm?home_wallpaper_bookmark_path():home_wallpaper_path(off_tab);
        if (path && *path && storage_card_io_available()) {
            uint32_t sess=storage_card_session();
            uint8_t tag=wall_mode_tag(bm,!fit_wall(mode));
            if (!wall_ram_find(path,tag,sess)) {
                (void)wall_ensure_thumb(path,bm,!fit_wall(mode),sess,false);
                if (!wall_decode_cancelled(NULL)) background_pending=true;
            }
        }
        return;
    }
    if (ticket_wall(mode)) {
        uint32_t key=wall_ticket_cache_key(mode);
        if (wall_ticket_cache.key!=key) { wall_ticket_cache_clear(); wall_ticket_cache.key=key; }
        uint8_t st=home_wallpaper_ticket_style(off_tab);
        if (wall_ticket_cache.state[st]==WTHUMB_EMPTY) {
            if (!wall_cover_warmed) { home_wallpaper_preview(true); wall_cover_warmed=true; }
            uint8_t *bits=wall_render_face_thumb(mode,st);
            wall_ticket_cache.bits[st]=bits;
            wall_ticket_cache.state[st]=bits?WTHUMB_READY:WTHUMB_FAILED;
            wall_ticket_cache.wait_redraw=false;
            background_pending=true;
        }
        return;
    }
    if (collage_wall(mode)) {
        uint32_t sess=storage_card_session();
        if (wall_collage_cache.state==WTHUMB_EMPTY ||
            wall_collage_cache.session!=sess || wall_collage_cache.lang!=english) {
            wall_collage_cache_clear();
            uint8_t *bits=wall_render_face_thumb(mode,0);
            wall_collage_cache.bits=bits;
            wall_collage_cache.state=bits?WTHUMB_READY:WTHUMB_FAILED;
            wall_collage_cache.session=sess;
            wall_collage_cache.lang=english;
            background_pending=true;
        }
        return;
    }
    if (book_wall(mode) && !wall_cover_warmed) {
        home_wallpaper_preview(true);
        wall_cover_warmed=true;
        background_pending=true;
    }
}
static uint32_t toast_at;
static uint8_t previous_light=30;
static unsigned settings_tab;
static bool wifi_from_guide,wifi_from_files,wifi_from_tts,tts_joining;
static bool in_settings;
static power_dialog_t power_dialog;
static quick_layout_t layout;
static quick_status_t quick;
static bool opening,settled;
static uint32_t menu_checked,pull_at;
static light_drag_t drag;
static home_status_t settings_status;
#define QUICK_PREF STORAGE_FLASH_ROOT "/mogo/quick.bin"
#define QUICK_MAGIC 0x31514f4du
#define READER_REFRESH_FILE STORAGE_FLASH_ROOT "/mogo/reader-refresh.bin"
#define READER_REFRESH_MAGIC 0x31524658u
#define READER_REFRESH_DEFAULT 15u
static uint8_t reader_full_pages=READER_REFRESH_DEFAULT;
static bool partial_redraw;
static bool reader_refresh_valid(uint8_t value) {
    return value==0 || value==5 || value==10 || value==15 || value==30;
}
static void mark_background_dirty(void) {
    if (!dirty) { dirty=true; partial_redraw=true; }
}
static point_t origin;
static uint32_t activity, checked, notice_at;
#define TR(zh,en) (english?(en):(zh))

touch_scope_t native_touch_scope(void) {
    touch_scope_t s={.tab=-1};
    if (page==N_HOME_VIEW) s=home_touch_scope();
    else {
        s.layer=0x10000u+page;
        s.blocked=page==N_LOCK;
        if (page==N_POWER) s.capture=true;
        if (page==N_SETTINGS) { s.tab=3; s.detail=settings_tab; s.session=storage_card_session(); }
        if (page==N_PREF_DETAIL) settings_detail_scope(&s);
        if (page==N_PASSWORD) wifi_password_scope(&s);
        if (page==N_WALLPAPER)
            s.detail=(choosing+2*off_tab+4*wall_rot_open+8*ticket_gallery_open+16*(album_preview>=0)) |
                     ((uint32_t)wall_browse[off_tab?1:0]<<8);
        if (page==N_WIFI) wifi_screen_scope(&s);
        if (page==N_USAGE) s.detail=show_diagnostic?2:usage.week;
        if (page==N_UPGRADE) {
            s.detail=4*upgrade.state+upgrade_mode;
            s.session=upgrade_session;
            s.layout=upgrade.revision;
        }
        if (page==N_LOG_VIEW) {
            s.detail=confirm_clear+2*log_view.enabled+4*log_view.ready+8*upload.phase;
            s.session=log_view.session;
            if (upload.phase==SEND_CONFIRM) s.layout=upload.size;
        }
    }
    if (s.tab>=0 && (storage_changing() || usb_card_reader_active())) s.tab=-1;
    if (menu || toast || *notice || (canvas && canvas->rotation)) {
        s.layer|=menu?1u<<24:toast?1u<<25:*notice?1u<<26:1u<<27;
        s.tab=-1;
        s.keys_top=0;
        s.capture=false;
    }
    if (drag.active) s.capture=true;
    return s;
}

static void text(int x,int y,int limit,const char *s,unsigned size)
{
    int px=size==2?36:28;
    ui_line(canvas,x,y+px*2/3,limit-x,56,px-2,s,ALIGN_LEFT,0,15);
}
static void row(int i,const char *name,const char *value)
{
    int y=162+i*96;
    text(44,y,value?390:648,name,1);
    text(404,y,662,value,1);
    mogo_fill(canvas,(mogo_rect_t){36,y+66,612,1},10);
}

void native_notice(const char *message)
{
    snprintf(notice,sizeof notice,"%s",message);
    notice_at=native_ms();
    mark_background_dirty();
}
void native_redraw(void)
{
    if (page==N_POWER) power_dialog=(power_dialog_t){0};
    if (menu || toast || edge || side_edge || drag.active || page==N_POWER) tracking=false;
    light_drag_finish(&drag,false,&previous_light);
    menu=toast=edge=side_deferred=root_zone=false;
    side_edge=SIDE_NONE;
    if (page==N_HOME_VIEW) home_resume();
    background_pending=false;
    partial_redraw=false;
    dirty=true;
}

static bool present_cover(native_face_t face,bool first_lock);

static void switch_page(native_page_t next,bool lock_changed)
{
    ui_keyboard_hint_release(true,native_ms());
    if (page==N_UPGRADE && next!=N_UPGRADE) {
        if (upgrade_consent.release) epd_ota_pause_download();
        upgrade_consent=(upgrade_consent_t){0};
        show_offer=false;
        upgrade_mode=UPGRADE_VIEW_MAIN;
    }
    tracking=false;
    side_edge=SIDE_NONE;
    side_deferred=root_zone=false;
    device_log_event(LOG_PAGE_CHANGE,next,page,0);
    page=next;
    if (lock_changed) native_input_lock(page==N_LOCK);
    activity=native_ms();
    notice[0]=0;
    native_redraw();
    native_input_barrier();
}

void native_open(native_page_t next)
{
    /* Keep the base page alive under the power dialog. In particular, cancel
     * must not close a settings detail, reset a form or lose a gallery page. */
    if (next==N_POWER) {
        if (page==N_POWER) return;
        before_power=page;
        if (page!=N_LOCK) {
            home_pause();
            switch_page(N_POWER,false);
            return;
        }
    } else if (page==N_POWER && before_power!=N_LOCK) {
        if (next==before_power) {
            switch_page(next,false);
            return;
        }
        /* Auto-lock and other transitions still clean up the underlying page. */
        page=before_power;
    }
    bool entering_lock=next==N_LOCK && page!=N_LOCK;
    bool leaving_lock=page==N_LOCK && next!=N_LOCK;
    if (page==N_PREF_DETAIL && next!=page) settings_detail_close();
    if (next==N_HOME_VIEW) in_settings=false;
    if (next==N_SETTINGS) {
        if (!in_settings && !home_returning_settings()) settings_tab=0;
        in_settings=true;
    }
    if ((page==N_TTS_SETUP || page==N_WIFI_TRANSFER || page==N_HOTSPOT) && next!=page)
        tts_setup_leave();
    portal_web_select(next==N_WIFI_TRANSFER || next==N_TTS_SETUP ? PORTAL_WEB_LAN :
                      next==N_HOTSPOT ? PORTAL_WEB_AP : PORTAL_WEB_OFF);
    if (page==N_PASSWORD && next!=page) wifi_password_close();
    if (next==N_LOCK && page!=N_LOCK && page!=N_POWER)
        before_lock=page==N_PASSWORD?N_WIFI:page==N_PREF_DETAIL?(oobe_blocks_apps()?N_PREF_DETAIL:N_SETTINGS):page;
    bool power_off=false;
    if (entering_lock || leaving_lock) power_off=native_power_lock_changed(entering_lock);
    if (next==N_USAGE && page!=N_LOCK) {
        usage=(ui_power_selection_t){false,23};
        show_diagnostic=false;
    }
    if (next==N_UPGRADE) {
        upgrade_mode=UPGRADE_VIEW_MAIN;
        show_offer=true;
        upgrade_from_home=false;
    }
    if (page==N_LOG_VIEW && next!=N_LOG_VIEW && log_send_busy()) log_send_cancel();
    if (next==N_LOG_VIEW) {
        upload=(log_send_view_t){0};
        if (log_send_busy()) log_send_poll(&upload);
        else log_send_last(upload.code);
        log_view=device_log_status();
        confirm_clear=false;
        log_checked=native_ms();
    }
    bool finish_pause=entering_lock && home_pause_begin();
    if (!entering_lock && next!=N_HOME_VIEW) home_pause();
    if (page==N_WALLPAPER && next!=page) {
        gallery_close(&album); wall_all_cache_clear(); album_preview=-1;
        choosing=choosing_bookmark=false; wall_rot_open=false; ticket_gallery_open=false;
        home_wallpaper_preview(false);
    }
    if ((page==N_LOCK || (page==N_POWER && before_power==N_LOCK)) && next!=N_LOCK && next!=N_POWER)
        home_wallpaper_unlocked();
    if (next==N_WALLPAPER && page!=next) {
        if (page==N_SETTINGS) off_tab=false;
        if (page!=N_LOCK && page!=N_POWER) {
            wallpaper_settings_t wp=home_wallpaper_settings();
            wall_browse[0]=wp.standby;
            wall_browse[1]=wp.shutdown;
            wall_custom_fit[0]=custom_wall(wp.standby)?fit_wall(wp.standby):false;
            wall_custom_fit[1]=custom_wall(wp.shutdown)?fit_wall(wp.shutdown):false;
            wall_bookmark_fit=bookmark_wall(wp.standby)?fit_wall(wp.standby):true;
        }
        wall_rot_open=false; ticket_gallery_open=false; choosing=choosing_bookmark=false;
        album_preview=-1;
        wall_probe_hero_disk();
    }
    if (next!=N_WIFI_TRANSFER && next!=N_POWER) transfer_screen_close();
    if (file_transfer_page(next) && page!=N_LOCK && page!=N_POWER && page!=next)
        transfer_screen_open(next);
    else if (next==N_WIFI_TRANSFER && (page==N_LOCK || page==N_POWER))
        transfer_screen_resume();
    if (next==N_TTS_SETUP && next!=page) tts_setup_enter();
    if (next==N_WIFI) {
        if (page!=N_PASSWORD && page!=N_LOCK && page!=N_POWER && page!=N_WIFI) {
            wifi_from_guide=page==N_PREF_DETAIL;
            wifi_from_files=page==N_WIFI_TRANSFER;
            wifi_from_tts=page==N_TTS_SETUP;
            tts_joining=false;
            wifi_screen_open();
        }
    }
    if (next==N_PASSWORD && page!=next) wifi_password_open();
    if (leaving_lock) native_lock_leave();
    if (page==N_LOCK || next==N_LOCK) epd_wave_request_full();
    if (page==N_LOCK || next==N_LOCK) frontlight_set_locked(next==N_LOCK);
    switch_page(next,entering_lock || leaving_lock);
    if (entering_lock) {
        /* Keep saves on the UI thread, before any sleep/storage handoff.
         * Even a failed first scan must drain them, then retry normally. */
        english=!strcmp(epd_locale_get(),"en_us");
        /* Immediate shutdown owns its own full frame. Leave the lock dirty
         * for recovery if the board declines or cancels the request. */
        if (!power_off) dirty=!present_cover(FACE_STANDBY,true);
        if (finish_pause) home_pause_finish();
        if (!system_reset_blocks_apps() && !battery_low_shutdown_requested()) {
            power_history_flush(native_ms());
            device_log_flush();
            if (power_off && !board_power_pending()) (void)board_power_request(false);
        }
    }
}
bool native_oobe_complete(void) { return oobe_mark_complete()==RT_EOK; }
void native_start(mogo_canvas_t *c)
{
    canvas=c;
    if (!storage_record_load(QUICK_PREF,QUICK_MAGIC,1,&layout,sizeof layout) || !quick_layout_valid(&layout))
        layout=(quick_layout_t)QUICK_DEFAULT;
    if (!storage_record_load(READER_REFRESH_FILE,READER_REFRESH_MAGIC,1,&reader_full_pages,sizeof reader_full_pages) ||
        !reader_refresh_valid(reader_full_pages))
        reader_full_pages=READER_REFRESH_DEFAULT;
    settings_init();
    if (system_reset_blocks_apps()) native_open(N_RESET);
    else if (oobe_blocks_apps()) settings_start_oobe();
    else native_open(app_recovery_active()?N_SETTINGS:N_HOME_VIEW);
}

bool epd_lock_active(void) { return page==N_LOCK; }
bool native_lock_frame_ready(void) { return page==N_LOCK && !dirty && !canvas->dirty.w; }
void native_unlock(void) { if (page==N_LOCK) native_open(before_lock); }
bool epd_lock_enter(void)
{
    if (storage_release_requested() || system_reset_blocks_apps()) return false;
    if (!epd_lock_active()) native_open(N_LOCK);
    return true;
}
bool native_busy(void) {
    return page==N_POWER || page==N_RESET || tracking || toast || edge_feedback_pending() ||
           native_input_pending() || (home_reader_timing() && !home_reader_wait());
}
unsigned native_refresh_count(void) { return reader_full_pages; }
bool native_refresh_cycle(void) {
    static const uint8_t options[]={5,10,15,30,0};
    unsigned next=0;
    for (unsigned i=0;i<sizeof options;i++)
        if (reader_full_pages==options[i]) { next=(i+1)%sizeof options; break; }
    uint8_t value=options[next];
    if (!storage_record_save(READER_REFRESH_FILE,READER_REFRESH_MAGIC,1,&value,sizeof value)) return false;
    reader_full_pages=value;
    return true;
}
bool native_light_toggle(void) {
    frontlight_snapshot_t light;
    frontlight_get(&light);
    if (!light.available) return false;
    if (light.committed_percent) previous_light=light.committed_percent;
    return frontlight_commit(light.committed_percent?0:previous_light);
}
bool native_bluetooth_enabled(void) { return ui_settings_enabled(UI_SETTING_BLUETOOTH); }
bool native_wifi_connected(void) {
    bool enabled=false,connected=false;
    return wlan_service_radio_state(&enabled,&connected)==RT_EOK && enabled && connected;
}
bool native_reader_clear(void) {
    return page==N_HOME_VIEW && !menu && !toast && !tracking && !*notice && !native_input_pending();
}

uint32_t native_reader_wait(void) {
    if (page!=N_HOME_VIEW || edge_feedback_pending()) return 0;
    uint32_t delay=home_reader_wait();
    if (!delay) return 0;
    unsigned timeout=ui_settings_lock_timeout_ms();
    uint32_t idle=native_elapsed(activity);
    if (timeout && idle>=timeout) return 1;
    return timeout && timeout-idle<delay?timeout-idle:delay;
}

lock_face_t native_lock_sample(bool need_time)
{
    battery_snapshot_t battery={0};
    battery_get_snapshot(&battery);
    lock_face_t face={0};
    face.charge=lock_charge_sample(battery.running && battery.percentage_valid && battery.charge_valid,
                                  battery.percentage,battery.usb_present,battery.charging);
    struct tm tm;
    if (need_time && system_time_get_local(&tm)) {
        face.valid=true;
        face.year=tm.tm_year+1900; face.hour=tm.tm_hour; face.minute=tm.tm_min;
        face.month=tm.tm_mon+1; face.day=tm.tm_mday; face.weekday=tm.tm_wday;
    }
    return face;
}
bool native_cover(native_face_t face) { return present_cover(face,false); }
static bool present_cover(native_face_t face,bool first_lock)
{
    if (!canvas) return false;
    bool rotated=native_wallpaper_render(canvas,face,!strcmp(epd_locale_get(),"en_us"));
    epd_wave_request_full();
    uint32_t painted=native_ms();
    bool presented=native_present(canvas);
    if (first_lock) native_power_lock_frame(painted,presented);
    if (face==FACE_STANDBY) native_lock_confirm(presented);
    if (!presented) return false;
    if (rotated) home_wallpaper_presented();
    return true;
}

static void wifi_view(void) {
    home_status_draw(canvas,native_status_sample());
    if (!wifi_from_guide) home_nav_draw(canvas,wifi_from_files?2:3);
    wifi_screen_draw(canvas,english);
}
static void sync_hotspot_view(void)
{
    portal_snapshot_t s={0};
    portal_snapshot(&s);
    row(0,TR("传书热点","Hotspot"),s.hotspot_requested?TR("关闭","Stop"):TR("开启","Start"));
    if (s.phase==PORTAL_ON) {
        row(1,s.ssid,NULL);
        row(2,s.password,NULL);
    }
    if (s.phase==PORTAL_ERROR) row(6,TR("热点启动失败","Hotspot failed"),NULL);
}
static void draw(bool background)
{
    tab_mark(TT_PAINT);
    english=!strcmp(epd_locale_get(),"en_us");
    if (page==N_LOCK) { dirty=!native_cover(FACE_STANDBY); return; }
    uint8_t *saved=NULL;
    home_status_t old_status=settings_status;
    if (background && !canvas->dirty.w && mogo_available()>MOGO_PIXELS) {
        saved=mogo_alloc(MOGO_PIXELS/2);
        if (saved) memcpy(saved,canvas->bits,MOGO_PIXELS/2);
    }
    if (page!=N_HOME_VIEW) {
        if (page!=N_POWER) { uint32_t t0=tab_sub_start(); mogo_fill(canvas,(mogo_rect_t){0,0,WIDTH,HEIGHT},15); tab_sub_stop(CLEAR,t0); }
        if (page==N_USAGE || page==N_LOG_VIEW || page==N_UPGRADE) {
            home_status_draw(canvas,native_status_sample());
            const char *hdr=(page==N_UPGRADE && upgrade_mode==UPGRADE_VIEW_HISTORY)
                ? TR("更新日志","Release notes")
                : pref_label(page==N_USAGE?PREF_USAGE:page==N_LOG_VIEW?PREF_LOG:PREF_UPGRADE,english);
            pref_header(canvas,english,hdr);
            if (page!=N_LOG_VIEW || upload.phase==SEND_IDLE) home_nav_draw(canvas,3);
        } else if (page==N_LIGHT || page==N_TRANSFER) {
            page_back_icon_at(canvas,34,51);
            text(230,55,648,"mogo",2);
        } else if (page==N_INTRO || page==N_RESET) text(230,55,648,"mogo",2);
        switch (page) {
        case N_INTRO:
            text(42,268,652,"墨云芯 X7pro",2);
            text(42,443,658,TR("将 TXT 或 EPUB 复制到 TF 卡的 books 目录。","Copy TXT or EPUB files to /books."),1);
            text(42,520,658,TR("滑动或用侧键翻页，底部上滑打开工具栏。","Swipe up from the bottom for tools."),1);
            mogo_fill(canvas,(mogo_rect_t){42,955,600,112},0);
            mogo_fill(canvas,(mogo_rect_t){45,958,594,106},15);
            text(252,980,630,TR("开始阅读","Start reading"),2);
            break;
        case N_PREF_DETAIL:
            settings_detail_draw(canvas,english);
            break;
        case N_SETTINGS:
            tab_mark(TT_BODY);
            settings_body(canvas,settings_tab,english,pref_shelf_name(home_shelf_settings().style,english));
            pref_title(canvas,english);
            { uint32_t t0=tab_sub_start(); settings_status=native_status_sample(); home_status_draw(canvas,settings_status); tab_sub_stop(STATUS,t0); }
            { uint32_t t0=tab_sub_start(); home_settings_art(canvas); tab_sub_stop(THEME,t0); }
            tab_mark(TT_PAINTED);
            { uint32_t t0=tab_sub_start(); home_nav_draw(canvas,3); tab_sub_stop(NAV,t0); }
            break;
        case N_QUICK: {
            const char *names[]={ "Wi-Fi",TR("蓝牙","Bluetooth"),TR("全刷","Refresh"),TR("前光","Light"),
                TR("清理内存","Memory"),TR("锁屏","Lock"),TR("截屏","Screenshot"),TR("自动旋转","Rotation") };
            const char *ordered[Q_NONE];
            for (int i=0;i<Q_NONE;i++) ordered[i]=names[layout.order[i]];
            home_status_draw(canvas,native_status_sample());
            pref_quick_draw(canvas,english,ordered,layout.count,Q_NONE);
            home_nav_draw(canvas,3);
            break;
        }
        case N_WALLPAPER: {
            wallpaper_settings_t prefs=home_wallpaper_settings();
            painter_t p={canvas,glyph};
            if (choosing && album_preview>=0) {
                const char *fp=(unsigned)album_preview<album.count?album.paths[album_preview]:"";
                const char *bn=strrchr(fp,'/');
                home_status_draw(canvas,native_status_sample());
                pref_header(canvas,english,TR("图片预览","Preview"));
                wallpaper_album_preview_draw(p,bn?bn+1:fp,english,album_large_draw);
                home_nav_draw(canvas,3);
            } else if (choosing) {
                const char *names[3]={NULL,NULL,NULL};
                const char *sel=choosing_bookmark?home_wallpaper_bookmark_path():home_wallpaper_path(off_tab);
                uint8_t mode=off_tab?prefs.shutdown:prefs.standby;
                bool style_on=choosing_bookmark?bookmark_wall(mode):custom_wall(mode);
                int active_slot=-1;
                for (int i=0;i<3;i++) {
                    unsigned idx=(unsigned)album_page*3u+(unsigned)i;
                    if (idx>=album.count) break;
                    const char *bn=strrchr(album.paths[idx],'/');
                    names[i]=bn?bn+1:album.paths[idx];
                    if (style_on && sel && *sel && !strcmp(album.paths[idx],sel)) active_slot=i;
                }
                home_status_draw(canvas,native_status_sample());
                pref_header(canvas,english,pref_label(PREF_WALL,english));
                wallpaper_settings_t view_prefs=prefs;
                uint8_t *vm=off_tab?&view_prefs.shutdown:&view_prefs.standby;
                *vm=choosing_bookmark?(album_crop_pref?WALL_BOOKMARK_CROP:WALL_BOOKMARK_FIT)
                    :off_tab?(album_crop_pref?WALL_OFF_CROP:WALL_OFF_FIT)
                            :(album_crop_pref?WALL_ART_CROP:WALL_ART_FIT);
                wallpaper_album_draw(p,view_prefs,off_tab,choosing_bookmark,album_show_all_cur(),
                                     storage_card_io_available(),album_page,(int)album.count,
                                     names,active_slot,NULL,english,album_thumb_draw);
                home_nav_draw(canvas,3);
            } else if (wall_rot_open) {
                home_status_draw(canvas,native_status_sample());
                pref_header(canvas,english,TR("自动轮换","Auto rotation"));
                wallpaper_rotation_draw(p,home_wallpaper_order(),wall_rot_count,
                                        storage_card_io_available(),english);
                home_nav_draw(canvas,3);
            } else if (ticket_gallery_open) {
                home_status_draw(canvas,native_status_sample());
                pref_header(canvas,english,TR("阅读票根","Reading ticket"));
                wallpaper_ticket_gallery_draw(p,prefs,off_tab,home_wallpaper_ticket_style(off_tab),
                                              ticket_scope,ticket_page,english,preview_for_ticket);
                home_nav_draw(canvas,3);
            } else {
                home_status_draw(canvas,native_status_sample());
                pref_header(canvas,english,pref_label(PREF_WALL,english));
                wallpaper_picker_v3(p,prefs,wall_browse[off_tab?1:0],off_tab,
                                    storage_card_io_available(),english,preview_for_wall,
                                    home_wallpaper_path(off_tab),home_wallpaper_bookmark_path(),
                                    home_wallpaper_ticket_style(off_tab),home_wallpaper_order());
                home_nav_draw(canvas,3);
            }
        }
            break;
        case N_SHELF_STYLE:
            home_status_draw(canvas,native_status_sample());
            pref_shelf_draw(canvas,english,home_shelf_settings());
            home_nav_draw(canvas,3);
            break;
        case N_LIGHT: {
            frontlight_snapshot_t light;
            frontlight_get(&light);
            char value[16];
            snprintf(value,sizeof value,"%u%%",light.committed_percent);
            row(0,TR("前光亮度","Frontlight"),value);
            mogo_fill(canvas,(mogo_rect_t){42,325,600,6},10);
            mogo_fill(canvas,(mogo_rect_t){42,316,6*light.committed_percent,24},0);
            row(3,"0%","100%");
            break;
        }
        case N_USB: case N_WIFI_TRANSFER: case N_HOTSPOT:
            transfer_screen_draw(canvas,english);
            break;
        case N_TTS_SETUP: tts_setup_paint(canvas); break;
        case N_WIFI: wifi_view(); break;
        case N_TRANSFER: sync_hotspot_view(); break;
        case N_PASSWORD: wifi_password_draw(canvas,english); break;
        case N_POWER:
            power_dialog_draw(canvas,english);
            break;
        case N_UPGRADE: {
            system_info_t device;
            system_info_identity(&device);
            epd_ota_history_t history;
            epd_ota_last_changelog(&history);
            uint32_t previous=upgrade.revision;
            epd_ota_get_snapshot(&upgrade);
            if (previous!=upgrade.revision || upgrade_session!=storage_card_session()) {
                if (upgrade_confirming(upgrade_mode)) upgrade_mode=UPGRADE_VIEW_MAIN;
            }
            if (show_offer && upgrade.state!=EPD_OTA_CHECKING) {
                upgrade_mode=upgrade.state==EPD_OTA_AVAILABLE?UPGRADE_VIEW_CONFIRM:UPGRADE_VIEW_MAIN;
                show_offer=false;
            }
            if (upgrade_mode==UPGRADE_VIEW_HISTORY && !history.valid) upgrade_mode=UPGRADE_VIEW_MAIN;
            if (upgrade_confirming(upgrade_mode)) epd_ota_prompt_seen(upgrade.revision);
            if (upgrade_consent.release && upgrade.state==EPD_OTA_READY_TO_INSTALL)
                upgrade.state=EPD_OTA_VERIFYING;
            progress_at=native_ms();
            upgrade_session=storage_card_session();
            upgrade_draw(canvas,&upgrade,history.valid?&history:NULL,device.ui_version,
                         device.build_date,epd_ota_configured(),epd_ota_automatic(),
                         upgrade_mode,english);
            break;
        }
        case N_LOG_VIEW:
            log_view_draw(canvas,&log_view,confirm_clear,english,log_send_available(),&upload);
            break;
        case N_USAGE:
            energy_draw(false);
            break;
        case N_RESET:
            row(0,TR("正在恢复设备","Restoring device"),NULL);
            row(1,TR("重试","Retry"),NULL);
            break;
        default: break;
        }
    }
    if (*notice) {
        int y=page==N_POWER?1020:860;
        mogo_fill(canvas,(mogo_rect_t){24,y,636,78},15);
        text(46,y+12,645,notice,1);
    }
    if (saved && !dirty && !*notice) mogo_changed_area(canvas,saved);
    if (saved && !dirty && !*notice && native_background_busy()) {
        memcpy(canvas->bits,saved,MOGO_PIXELS/2);
        canvas->dirty=(mogo_rect_t){0};
        settings_status=old_status;
        mogo_free(saved);
        return;
    }
    mogo_free(saved);
    background_pending=false;
    bool partial=partial_redraw || background;
    partial_redraw=false;
    dirty=!(partial?native_present_partial(canvas):native_present(canvas));
    checked=native_ms();
}

static void choose_photo(point_t p,int step) {
    if (step) {
        int pages=(int)((album.count+2u)/3u);
        if (pages>1) {
            album_page=(album_page+step+pages)%pages;
            wall_album_wait_redraw=false;
            wall_probe_album_disk();
            partial_redraw=false;
            dirty=true;
        }
        return;
    }
    if (album_preview>=0) {
        if (p.y<190) { album_preview=-1; partial_redraw=false; dirty=true; }
        return;
    }
    wallpaper_settings_t prefs=home_wallpaper_settings();
    wallpaper_settings_t view_prefs=prefs;
    uint8_t *vm=off_tab?&view_prefs.shutdown:&view_prefs.standby;
    *vm=choosing_bookmark?(album_crop_pref?WALL_BOOKMARK_CROP:WALL_BOOKMARK_FIT)
        :off_tab?(album_crop_pref?WALL_OFF_CROP:WALL_OFF_FIT)
                :(album_crop_pref?WALL_ART_CROP:WALL_ART_FIT);
    int slot=-1;
    wall_album_action_t act=wallpaper_album_tap(&view_prefs,&off_tab,choosing_bookmark,
                                                &album_page,(int)album.count,&slot,p.x,p.y);
    if (act==WALL_ALBUM_NONE) return;
    if (act==WALL_ALBUM_TAB) {
        gallery_close(&album); album_cache_clear(); choosing=choosing_bookmark=false;
        wall_probe_hero_disk();
    } else if (act==WALL_ALBUM_EXIT) {
        gallery_close(&album); album_cache_clear(); choosing=choosing_bookmark=false;
        wall_probe_hero_disk();
    } else if (act==WALL_ALBUM_PAGE) {
        wall_album_wait_redraw=false;
        wall_probe_album_disk();
    } else if (act==WALL_ALBUM_SCOPE) {
        if (off_tab) album_show_all_off=!album_show_all_off;
        else if (choosing_bookmark) album_show_all_cover=!album_show_all_cover;
        else album_show_all_wall=!album_show_all_wall;
        album_open_list();
    } else if (act==WALL_ALBUM_SELECT && slot>=0) {
        unsigned idx=(unsigned)album_page*3u+(unsigned)slot;
        if (idx<album.count) {
            bool ok=false;
            if (choosing_bookmark) {
                ok=home_wallpaper_set_bookmark(album.paths[idx],album.session);
                if (ok) {
                    uint8_t next_mode=album_crop_pref?WALL_BOOKMARK_CROP:WALL_BOOKMARK_FIT;
                    wallpaper_settings_t cur=home_wallpaper_settings();
                    cur.standby=next_mode;
                    if (home_wallpaper_apply(cur)) {
                        wall_browse[0]=next_mode;
                        wall_bookmark_fit=!album_crop_pref;
                    }
                }
            } else if (gallery_select(&album,idx)) {
                ok=home_wallpaper_set_image(&album.photo,off_tab);
                if (ok) {
                    int ti=off_tab?1:0;
                    uint8_t next_mode=off_tab?(album_crop_pref?WALL_OFF_CROP:WALL_OFF_FIT)
                                             :(album_crop_pref?WALL_ART_CROP:WALL_ART_FIT);
                    wallpaper_settings_t cur=home_wallpaper_settings();
                    if (off_tab) cur.shutdown=next_mode;
                    else cur.standby=next_mode;
                    if (home_wallpaper_apply(cur)) {
                        wall_browse[ti]=next_mode;
                        wall_custom_fit[ti]=!album_crop_pref;
                    }
                }
            }
            if (!ok) native_notice(TR("图片无法加载，请换一张","Image unavailable"));
        }
    } else if (act==WALL_ALBUM_FIT) {
        int ti=off_tab?1:0;
        uint8_t next_mode=off_tab?view_prefs.shutdown:view_prefs.standby;
        album_crop_pref=!fit_wall(next_mode);
        wall_browse[ti]=next_mode;
        if (choosing_bookmark) wall_bookmark_fit=fit_wall(next_mode);
        else wall_custom_fit[ti]=fit_wall(next_mode);
        wall_album_wait_redraw=false;
        wall_probe_album_disk();
        const char *saved=choosing_bookmark?home_wallpaper_bookmark_path():home_wallpaper_path(off_tab);
        if (saved && *saved) {
            if (off_tab) prefs.shutdown=next_mode;
            else prefs.standby=next_mode;
            if (!home_wallpaper_apply(prefs)) native_notice(TR("保存失败，请重试","Save failed"));
        }
    } else if (act==WALL_ALBUM_HINT) {
        prefs.hint=view_prefs.hint;
        if (!home_wallpaper_apply(prefs)) native_notice(TR("保存失败，请重试","Save failed"));
    }
    partial_redraw=false;
    dirty=true;
}
void native_select_tab(int tab) {
    if ((unsigned)tab>3 || menu || toast || tracking) return;
    activity=native_ms();
    if (page==N_SETTINGS && tab!=3) native_open(N_HOME_VIEW);
    if (page==N_HOME_VIEW) home_select_tab(tab);
}
static void switch_settings(unsigned tab,int dx) {
    if (tab>=PREF_TABS || tab==settings_tab || dirty || *notice) return;
    tab_settings_switch(settings_tab,tab,dx!=0);
    /* Coalesce periodic settings updates for one polling interval after
     * a switch. Otherwise a status repaint can immediately fence the next tap. */
    background_pending=false;
    settings_tab=tab;
    settings_body(canvas,tab,english,pref_shelf_name(home_shelf_settings().style,english));
    tab_mark(TT_PAINTED);
    dirty=!(dx?native_present_settings_swipe(canvas,dx<0):native_present_settings_tab(canvas));
    checked=native_ms();
    /* native_input_frame fences the new detail on successful presentation. */
    if (dirty) native_input_barrier();
}
bool native_replay_settings_swipe(point_t a,point_t b) {
    if (page!=N_SETTINGS || tracking || dirty || native_touch_scope().tab!=3) return false;
    if (settings_gestures()) {
        int margin=settings_gesture_edge_px();
        if (a.x<margin || a.x>=WIDTH-margin) return false;
    }
    int tab=pref_swipe(settings_tab,a.x,a.y,b.x,b.y);
    if (tab<0) return false;
    activity=native_ms();
    switch_settings(tab,b.x-a.x);
    return true;
}
static void tap(point_t p)
{
    partial_redraw=false;
    if (page==N_TTS_SETUP) { tts_setup_back(); return; }
    if (file_transfer_page(page)) {
        if (transfer_screen_input(origin,p,true,english)) dirty=true;
        return;
    }
    if (page==N_PREF_DETAIL) {
        settings_detail_touch(p,p);
        dirty=true;
        return;
    }
    if (page==N_SETTINGS) {
        if (!p.x && !p.y) { native_open(N_HOME_VIEW); return; }
        if (p.y>=UI_NAV_TOUCH_TOP || origin.y>=UI_NAV_TOUCH_TOP) {
            int tab=nav_tab(origin.x,origin.y,p.x,p.y);
            if (tab>=0 && tab<3) { native_open(N_HOME_VIEW); home_select_tab(tab); }
            return;
        }
        if (dirty || *notice) return;
        pref_action_t action=pref_hit(settings_tab,p.x,p.y);
        if (!action || action!=pref_hit(settings_tab,origin.x,origin.y)) return;
        if (action<PREF_PROFILE) switch_settings(action-PREF_TAB,0);
        else { settings_select(action); dirty=true; }
        return;
    }
    int i=p.y<140?-1:(p.y-140)/96;
    bool ok=true;
    if (page==N_LOCK) return;
    if (page==N_INTRO) {
        if (p.x>=42 && p.x<642 && p.y>=955 && p.y<1067) {
            if (oobe_mark_complete()==RT_EOK) native_open(N_HOME_VIEW);
            else native_notice(TR("无法保存设置","Cannot save settings"));
        }
        return;
    }
    if (page==N_RESET) {
        if (i==1) system_reset_retry();
        return;
    }
    if (page==N_WALLPAPER && p.y>=UI_NAV_TOUCH_TOP) {
        int tab=nav_tab(origin.x,origin.y,p.x,p.y);
        if (tab>=0 && tab<3) { native_open(N_HOME_VIEW); home_select_tab(tab); return; }
        if (tab==3) { native_open(N_SETTINGS); return; }
    }
    if (page==N_WALLPAPER && choosing) {
        if (p.x<120 && p.y<160) {
            if (album_preview>=0) album_preview=-1;
            else { gallery_close(&album); album_cache_clear(); choosing=choosing_bookmark=false; wall_probe_hero_disk(); }
            dirty=true;
            return;
        }
        choose_photo(p,0);
        return;
    }
    if (page==N_UPGRADE && upgrade.state==EPD_OTA_REBOOTING) return;
    if (page==N_UPGRADE && i>=0) {
        if (dirty || *notice) return;
        if (p.y>=UI_NAV_TOUCH_TOP) {
            int tab=nav_tab(origin.x,origin.y,p.x,p.y);
            if (tab>=0 && tab<3) { native_open(N_HOME_VIEW); home_select_tab(tab); }
            else if (tab==3) native_open(N_SETTINGS);
            return;
        }
        bool configured=epd_ota_configured();
        epd_ota_history_t history;
        bool has_history=epd_ota_last_changelog(&history);
        epd_ota_snapshot_t current;
        epd_ota_get_snapshot(&current);
        if (current.state!=upgrade.state || current.offer.release_id!=upgrade.offer.release_id ||
            (current.state!=EPD_OTA_DOWNLOADING && current.revision!=upgrade.revision) ||
            storage_card_session()!=upgrade_session) {
            if (upgrade_confirming(upgrade_mode)) upgrade_mode=UPGRADE_VIEW_MAIN;
            dirty=true;
            return;
        }
        upgrade_action_t action=upgrade_hit(current.state,upgrade_mode,configured,has_history,p.x,p.y);
        if (action!=upgrade_hit(current.state,upgrade_mode,configured,has_history,origin.x,origin.y)) return;
        switch (action) {
            case UPGRADE_CHECK: show_offer=ok=epd_ota_check_now(); break;
            case UPGRADE_SHARE_ONCE:
                upgrade_mode=upgrade_mode==UPGRADE_VIEW_SHARE?UPGRADE_VIEW_CONFIRM:UPGRADE_VIEW_SHARE;
                break;
            case UPGRADE_DOWNLOAD:
                ok=epd_ota_start_reviewed(upgrade.revision,upgrade_session,upgrade_mode==UPGRADE_VIEW_SHARE);
                upgrade_mode=UPGRADE_VIEW_MAIN;
                if (ok) upgrade_consent=(upgrade_consent_t){upgrade.offer.release_id,upgrade_session};
                break;
            case UPGRADE_PAUSE:
                upgrade_consent=(upgrade_consent_t){0};
                epd_ota_pause_download();
                break;
            case UPGRADE_CONFIRM: upgrade_mode=UPGRADE_VIEW_CONFIRM; break;
            case UPGRADE_LATER:
                upgrade_mode=UPGRADE_VIEW_MAIN;
                if (upgrade_from_home) native_open(N_HOME_VIEW);
                break;
            case UPGRADE_TOGGLE: ok=epd_ota_set_automatic(!epd_ota_automatic()); break;
            case UPGRADE_HISTORY: upgrade_mode=UPGRADE_VIEW_HISTORY; break;
            case UPGRADE_CLOSE_HISTORY: upgrade_mode=UPGRADE_VIEW_MAIN; break;
            default: return;
        }
        if (!ok) native_notice(TR("请检查设备状态","Check device status"));
        dirty=true;
        return;
    }
    if (page==N_LOG_VIEW && upload.phase!=SEND_IDLE) {
        if (dirty || *notice) return;
        log_action_t action=i<0?LOG_CLOSE:log_send_hit(upload.phase,p.x,p.y);
        if (action==LOG_CLOSE) {
            if (upload.phase==SEND_ACTIVE) log_send_cancel();
            else {
                upload=(log_send_view_t){0};
                log_send_last(upload.code);
            }
        } else if (action==LOG_ACCEPT && log_send_hit(upload.phase,origin.x,origin.y)==LOG_ACCEPT) {
            device_log_status_t current=device_log_status();
            if (log_confirm_current(&upload,&current)) {
                log_send_start(upload.session,upload.size);
                log_send_poll(&upload);
            }
        } else return;
        dirty=true;
        return;
    }
    if ((page==N_USAGE || page==N_LOG_VIEW || page==N_WALLPAPER || page==N_SHELF_STYLE ||
         page==N_QUICK || (page==N_WIFI && !wifi_from_guide)) &&
        (p.y>=UI_NAV_TOUCH_TOP || (p.y && origin.y>=UI_NAV_TOUCH_TOP))) {
        int tab=nav_tab(origin.x,origin.y,p.x,p.y);
        if (tab==3) native_open(N_SETTINGS);
        else if (tab>=0) { native_open(N_HOME_VIEW); home_select_tab(tab); }
        return;
    }
    if (page==N_LOG_VIEW && i>=0) {
        if (dirty || *notice) return;
        log_action_t action=log_view_hit(p.x,p.y);
        bool clearing=action==LOG_CLEAR && confirm_clear;
        confirm_clear=false;
        if (action==LOG_SEND && log_view_hit(origin.x,origin.y)==LOG_SEND && log_send_available()) {
            device_log_flush();
            device_log_status_t current=device_log_status();
            log_send_phase_t phase=!current.ready || current.session!=log_view.session?SEND_CARD:
                current.bytes?SEND_CONFIRM:current.enabled && current.errors?SEND_WRITE_ERROR:SEND_EMPTY;
            upload=(log_send_view_t){.phase=phase,.size=current.bytes,.session=current.session};
        }
        if (action==LOG_TOGGLE) ok=device_log_enable(!log_view.enabled);
        if (action==LOG_CLEAR) {
            if (!log_view.ready) ok=false;
            else if (clearing) {
                ok=device_log_clear(log_view.session);
                if (ok) native_notice(TR("系统日志已清空","System log cleared"));
            } else confirm_clear=true;
        }
        device_log_status_t status=device_log_status();
        if (!status.ready || status.session!=log_view.session) confirm_clear=false;
        log_view=status;
        if (!ok) native_notice(TR("操作失败，请检查存储","Check storage"));
        dirty=true;
        return;
    }
    if (page==N_USAGE && show_diagnostic) {
        if (i<0 || (origin.y>=188 && origin.y<268 && p.y>=188 && p.y<268)) {
            show_diagnostic=false;
            dirty=true;
        }
        return;
    }
    if (page==N_USAGE && i>=0) {
        if (!dirty && !*notice && ui_power_diagnostic_hit(origin.x,origin.y) &&
            ui_power_diagnostic_hit(p.x,p.y)) {
            show_diagnostic=true;
            dirty=true;
            return;
        }
        bool week=usage.week;
        if (!dirty && !*notice && ui_power_usage_tap(&usage,p.x,p.y)) {
            energy_draw(week==usage.week);
            dirty=!native_present_partial(canvas);
        }
        return;
    }
    if (i<0) {
        if (page==N_UPGRADE && upgrade_mode!=UPGRADE_VIEW_MAIN) {
            bool from_confirm=(upgrade_confirming(upgrade_mode));
            upgrade_mode=UPGRADE_VIEW_MAIN;
            if (from_confirm && upgrade_from_home) native_open(N_HOME_VIEW);
            dirty=true;
            return;
        }
        if (page==N_WALLPAPER && wall_rot_open) { wall_rot_open=false; wall_probe_hero_disk(); dirty=true; return; }
        if (page==N_WALLPAPER && ticket_gallery_open) { ticket_gallery_open=false; wall_probe_hero_disk(); dirty=true; return; }
        if (page==N_WIFI && wifi_screen_back()) { dirty=true; return; }
        native_page_t parent=in_settings?N_SETTINGS:N_HOME_VIEW;
        if (page==N_USAGE || page==N_LOG_VIEW || page==N_UPGRADE) parent=N_SETTINGS;
        else if (page==N_PASSWORD) parent=N_WIFI;
        else if (page==N_WIFI && wifi_from_guide) parent=N_PREF_DETAIL;
        else if (page==N_WIFI && wifi_from_files) parent=N_WIFI_TRANSFER;
        else if (page==N_WIFI && wifi_from_tts) parent=N_TTS_SETUP;
        native_open(parent);
        return;
    }
    switch (page) {
    case N_WALLPAPER: {
        wallpaper_settings_t prefs=home_wallpaper_settings();
        if (wall_rot_open) {
            wall_order_t cur=home_wallpaper_order(),next=cur;
            if (wallpaper_rotation_tap(&next,p.x,p.y)) {
                bool changed=(next.interval==cur.interval && next.shuffle!=cur.shuffle)
                    ? home_wallpaper_rotate(true)
                    : home_wallpaper_set_rotation_ex(next.interval,next.shuffle,!wall_custom_fit[0]);
                if (changed) {
                    wallpaper_settings_t updated=home_wallpaper_settings();
                    if (custom_wall(updated.standby)) wall_browse[0]=updated.standby;
                } else {
                    native_notice(TR("请检查轮换目录和存储","Check the folder and storage"));
                }
            }
        } else if (ticket_gallery_open) {
            if (p.y>=148 && p.y<230 && p.x>=36 && p.x<648) {
                bool want=p.x>=342;
                if (want==off_tab) return;
                off_tab=want;
                ticket_gallery_open=false;
            } else {
                uint8_t style=home_wallpaper_ticket_style(off_tab);
                int act=wallpaper_ticket_gallery_tap(&prefs,off_tab,&style,&ticket_scope,&ticket_page,p.x,p.y);
                if (!act) return;
                if (act==2) ok=home_wallpaper_set_ticket_style(off_tab,style);
                else if (act==3) ok=home_wallpaper_apply(prefs);
                if (ok && (act==2 || act==3)) {
                    wallpaper_settings_t updated=home_wallpaper_settings();
                    wall_browse[off_tab?1:0]=off_tab?updated.shutdown:updated.standby;
                }
            }
        } else {
            const char *saved_path=home_wallpaper_path(off_tab);
            const char *bm_path=home_wallpaper_bookmark_path();
            int ti=off_tab?1:0;
            wall_ui_action_t act=wallpaper_tap_v3(&prefs,&wall_browse[ti],&off_tab,
                                                  saved_path && *saved_path,
                                                  bm_path && *bm_path,
                                                  wall_custom_fit[ti],wall_bookmark_fit,p.x,p.y);
            if (act==WALL_UI_NONE) return;
            if (act==WALL_UI_BROWSE || act==WALL_UI_CHANGED) {
                if (!off_tab && bookmark_wall(wall_browse[0]))
                    wall_bookmark_fit=fit_wall(wall_browse[0]);
                else if (custom_wall(wall_browse[ti]))
                    wall_custom_fit[ti]=fit_wall(wall_browse[ti]);
            }
            if (act==WALL_UI_PICK_IMAGE || act==WALL_UI_PICK_BOOKMARK) {
                choosing_bookmark=(act==WALL_UI_PICK_BOOKMARK);
                album_open_list();
                choosing=true;
                ok=true;
            } else if (act==WALL_UI_ROTATION) {
                gallery_t tmp={0};
                gallery_open(&tmp,STORAGE_SD_ROOT,NULL,GALLERY_ROTATE);
                wall_rot_count=tmp.count;
                gallery_close(&tmp);
                wall_rot_open=true;
            } else if (act==WALL_UI_TICKET_GALLERY) {
                ticket_gallery_open=true;
                ticket_scope=0;
                ticket_page=home_wallpaper_ticket_style(off_tab)/3;
            } else if (act==WALL_UI_CHANGED) {
                ok=home_wallpaper_apply(prefs);
                if (!ok) {
                    wallpaper_settings_t updated=home_wallpaper_settings();
                    wall_browse[ti]=off_tab?updated.shutdown:updated.standby;
                }
            }
            if (act==WALL_UI_TAB || act==WALL_UI_BROWSE || act==WALL_UI_CHANGED)
                wall_probe_hero_disk();
        }
        break;
    }
    case N_QUICK: {
        quick_layout_t next=layout;
        int hit=pref_quick_hit(p.x,p.y,Q_NONE);
        if (hit<0 || hit!=pref_quick_hit(origin.x,origin.y,Q_NONE)) return;
        if (hit==3*Q_NONE) next=(quick_layout_t)QUICK_DEFAULT;
        else if (!quick_edit(&next,hit/3,p.x)) return;
        ok=storage_record_save(QUICK_PREF,QUICK_MAGIC,1,&next,sizeof next);
        if (ok) layout=next;
        break;
    }
    case N_SHELF_STYLE: {
        shelf_settings_t prefs=home_shelf_settings();
        int hit=pref_shelf_hit(p.x,p.y);
        if (hit!=pref_shelf_hit(origin.x,origin.y) || !pref_shelf_change(&prefs,hit)) return;
        ok=home_shelf_apply(prefs);
        if (ok && hit<4) native_open(N_SETTINGS);
        }
        break;
    case N_LIGHT: return;
    case N_WIFI: case N_PASSWORD:
        if (dirty || *notice) return;
        ok=page==N_WIFI?wifi_screen_tap(origin,p):wifi_password_tap(origin,p);
        break;
    case N_TRANSFER:
        if (i==0) {
            portal_snapshot_t s={0};
            portal_snapshot(&s);
            if (s.hotspot_requested) portal_stop();
            else ok=portal_start()==RT_EOK;
        }
        break;
    default: break;
    }
    if (!ok) native_notice(TR("操作失败，请检查设备状态","Operation failed"));
    dirty=true;
}

static bool clean_frame(void)
{
    return quick_allowed(page) && !canvas->rotation && !canvas->dirty.w && !*notice &&
           !system_reset_blocks_apps() && !storage_release_requested() &&
           (page==N_HOME_VIEW?home_frame_ready():!dirty);
}
static bool dismiss(void)
{
    if (!menu && !toast) return true;
    bool was_menu=menu;
    menu=toast=false;
    bool restored=quick_hide(canvas,was_menu?quick.shown_height:0);
    native_input_barrier();
    if (restored) return true;
    native_redraw();
    return false;
}
void native_capture(void)
{
    home_reader_interrupt();
    if (!clean_frame()) return;
    bool en=!strcmp(epd_locale_get(),"en_us");
    const char *message;
    struct tm local;
    if (usb_card_reader_active()) message=en?"USB transfer active":"截屏失败：USB 传输中";
    else if (!storage_card_io_available()) message=en?"No TF card":"截屏失败：未插入 TF 卡";
    else {
        bool valid=system_time_get_utc()>=1704067200 && system_time_get_local(&local);
        bool ok=screenshot_save(canvas,STORAGE_SD_ROOT,valid?&local:NULL);
        message=ok?(en?"Screenshot saved":"已截屏"):(en?"Write failed":"截屏失败：写入失败");
    }
    toast=quick_show(canvas,NULL,message);
    native_input_barrier();
    toast_at=native_ms();
    if (!toast) { native_redraw(); native_notice(message); }
}
static void sample_menu(void) {
    frontlight_snapshot_t light;
    frontlight_get(&light);
    quick.frontlight=light.available;
    quick.mode_available=light.mode_available;
    quick.light=light.committed_percent!=0;
    quick.brightness=quick.light?light.committed_percent:previous_light;
    quick.temperature=light.mode==FRONTLIGHT_COOL?0:light.mode==FRONTLIGHT_WARM?100:50;
    quick.english=english;
    quick.wifi=ui_settings_enabled(UI_SETTING_WIFI);
    quick.status=native_status_sample();
    menu_checked=native_ms();
}
static void redraw_menu(const char *message) {
    quick.notice=message;
    menu_checked=native_ms();
    if (!quick_show(canvas,&quick,NULL)) {
        native_redraw();
        native_input_barrier();
    }
}
static bool manual_night_clean(void)
{
    if (page!=N_HOME_VIEW || !home_reader_night_body()) return false;
    /* The overlay has already restored the canvas in memory. Skip the
     * intermediate hide scan and let INIT replace it on the panel. */
    if (menu || toast) {
        menu=toast=false;
        native_input_barrier();
    }
    if (!native_present_night_clean(canvas)) native_redraw();
    return true;
}
static void quick_action(quick_action_t item,bool hold)
{
    if (!clean_frame()) { dismiss(); return; }
    if (!hold && (item==Q_WIFI || item==Q_BLUETOOTH || item==Q_LIGHT)) {
        bool ok=item==Q_LIGHT?native_light_toggle():
            ui_settings_cycle(item==Q_WIFI?UI_SETTING_WIFI:UI_SETTING_BLUETOOTH);
        if (item==Q_LIGHT && ok) quick.expanded=false;
        sample_menu();
        redraw_menu(ok?NULL:TR("操作失败","Operation failed"));
        return;
    }
    if (item==Q_ROTATION) {
        redraw_menu(TR("当前不支持自动旋转","Auto-rotation unavailable"));
        return;
    }
    if (item==Q_MEMORY) {
        static char memory[64];
        if (!hold) home_trim_cache();
        snprintf(memory,sizeof memory,TR("可用内存 %u KB","Free memory %u KB"),(unsigned)(mogo_available()/1024));
        redraw_menu(memory);
        return;
    }
    /* The overlay already restored the canvas in memory. The lock frame
     * replaces it on glass, so don't scan the underlying page first. */
    if (item==Q_LOCK) {
        if (!epd_lock_enter()) dismiss();
        return;
    }
    if (item==Q_REFRESH && manual_night_clean()) return;
    if (!dismiss()) return;
    switch (item) {
    case Q_CAPTURE: native_capture(); break;
    case Q_REFRESH:
        epd_wave_request_full();
        canvas->dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
        if (!native_present(canvas)) native_redraw();
        break;
    case Q_WIFI: native_open(N_WIFI); break;
    case Q_BLUETOOTH:
        if (ui_keyboard_layout_id()) native_notice(TR("请先完成当前编辑","Finish editing first"));
        else { settings_tab=0; native_open(N_SETTINGS); settings_select(PREF_BT); }
        break;
    case Q_LIGHT: native_open(N_LIGHT); break;
    default: break;
    }
}
static void show_menu(point_t p,bool continuing)
{
    if (!clean_frame()) { tracking=false; return; }
    english=!strcmp(epd_locale_get(),"en_us");
    quick=(quick_status_t){.layout=layout};
    sample_menu();
    menu=quick_show(canvas,&quick,NULL);
    tracking=menu && continuing && quick.frontlight && !quick.light;
    opening=tracking;
    if (tracking) {
        origin=p;
        pull_at=native_ms();
        settled=false;
        native_input_continue_pull();
    } else native_input_barrier();
    if (!menu) native_redraw();
}
static void finish_slider(bool commit,bool failed) {
    tracking=false;
    bool ok=light_drag_finish(&drag,commit,&previous_light) && !failed;
    const char *message=ok?NULL:TR("前光调节失败","Light adjustment failed");
    if (!menu) {
        if (message) native_notice(message);
        dirty=true;
        return;
    }
    quick_status_t old=quick;
    sample_menu();
    bool unchanged=drag.item==Q_TEMPERATURE && !drag.submitted && old.temperature==quick.temperature;
    if (message || quick.notice || old.wifi!=quick.wifi || old.light!=quick.light || old.frontlight!=quick.frontlight ||
        old.mode_available!=quick.mode_available || home_status_changed(old.status,quick.status)) redraw_menu(message);
    else if (!unchanged && !quick_update_slider(canvas,&quick,drag.item)) redraw_menu(NULL);
}
static void menu_touch(touch_event_t event,point_t p) {
    int dx=abs(origin.x-p.x),dy=p.y-origin.y;
    if (event==N_UP) tracking=false;
    if (opening) {
        // The opening flick is never a button press or a second pull.
        if (!settled && native_elapsed(pull_at)>=300) settled=true;
        if (!settled && (dx>12 || abs(dy)>12)) { origin=p; pull_at=native_ms(); }
        if (settled && dy>=72 && dy>=2*dx) {
            quick.expanded=true;
            tracking=false;
            redraw_menu(NULL);
        }
        return;
    }
    quick_action_t item=quick_hit(&quick,origin);
    if (event==N_DOWN && (item==Q_BRIGHTNESS || item==Q_TEMPERATURE)) {
        light_drag_start(&drag,&quick,item,p.x);
        return;
    }
    if (dy<=-72 && -dy>=2*dx) {
        tracking=false;
        dismiss();
    } else if (quick.frontlight && !quick.light && !quick.expanded && origin.y<quick.shown_height &&
               dy>=72 && dy>=2*dx && native_elapsed(pull_at)<=1500) {
        quick.expanded=true;
        tracking=false;
        redraw_menu(NULL);
    } else if (dx<28 && abs(dy)<28 && item==quick_hit(&quick,p)) {
        if (event==N_HOLD && (item==Q_WIFI || item==Q_BLUETOOTH || item==Q_MEMORY || item==Q_LIGHT)) {
            tracking=false;
            quick_action(item,true);
        } else if (event==N_UP) {
            if (item!=Q_NONE) quick_action(item,false);
            else if (p.y>=quick.shown_height && origin.y>=quick.shown_height) dismiss();
        }
    }
}
void native_key(int key,unsigned gesture,uint32_t released)
{
    if (page==N_POWER || (page==N_LOCK && key!=1)) return;
    bool held=gesture==RC_HOLD;
    activity=native_ms();
    bool was_menu=menu;
    if (tracking) native_touch(N_CANCEL,origin);
    if (key==1 && !held && page==N_HOME_VIEW && !menu && home_tts_power()) return;
    if (key==1 && !held && page!=N_LOCK) {
        if (epd_lock_enter()) native_power_lock_release(released);
        else dismiss();
        return;
    }
    bool restored=dismiss();
    if (key==1) {
        if (held) native_open(N_POWER);
        else if (page==N_LOCK) native_unlock();
        else epd_lock_enter();
    } else if (!was_menu && restored && page==N_HOME_VIEW && home_reader_gesture(key,gesture,released)) {
        return;
    } else if (held && key==settings_shot_key() && quick_allowed(page)) {
        if (restored) native_capture();
    } else if (!was_menu && restored) {
        if (page==N_HOME_VIEW) home_key(key==2,held);
        else if (page!=N_LOCK && page!=N_INTRO && page!=N_RESET) tap((point_t){0,0});
    }
}
static bool perform_edge_back(void) {
    switch (page) {
    case N_HOME_VIEW:
        return home_edge_back();
    case N_SETTINGS: case N_LOCK: case N_INTRO: case N_RESET:
        return false;
    case N_PREF_DETAIL:
        if (!settings_detail_back()) return false;
        dirty=true;
        return true;
    case N_WALLPAPER:
        if (choosing && album_preview>=0) { album_preview=-1; dirty=true; return true; }
        if (choosing) {
            gallery_close(&album); album_cache_clear(); choosing=choosing_bookmark=false;
            wall_probe_hero_disk(); dirty=true; return true;
        }
        if (wall_rot_open) { wall_rot_open=false; wall_probe_hero_disk(); dirty=true; return true; }
        if (ticket_gallery_open) { ticket_gallery_open=false; wall_probe_hero_disk(); dirty=true; return true; }
        native_open(N_SETTINGS);
        return true;
    case N_WIFI:
        if (wifi_screen_back()) { dirty=true; return true; }
        native_open(wifi_from_guide?N_PREF_DETAIL:wifi_from_files?N_WIFI_TRANSFER:wifi_from_tts?N_TTS_SETUP:N_SETTINGS);
        return true;
    case N_PASSWORD:
        native_open(N_WIFI);
        return true;
    case N_TTS_SETUP: tts_setup_back(); return true;
    case N_USB: case N_WIFI_TRANSFER: case N_HOTSPOT:
        return transfer_screen_back(english);
    case N_TRANSFER: case N_LIGHT: case N_SHELF_STYLE: case N_QUICK:
        native_open(in_settings?N_SETTINGS:N_HOME_VIEW);
        return true;
    case N_USAGE:
        if (show_diagnostic) { show_diagnostic=false; dirty=true; return true; }
        native_open(N_SETTINGS);
        return true;
    case N_LOG_VIEW:
        if (upload.phase==SEND_ACTIVE) return false;
        if (upload.phase!=SEND_IDLE) {
            upload=(log_send_view_t){0};
            log_send_last(upload.code);
            dirty=true;
            return true;
        }
        if (confirm_clear) { confirm_clear=false; dirty=true; return true; }
        native_open(N_SETTINGS);
        return true;
    case N_UPGRADE: {
        epd_ota_snapshot_t current;
        epd_ota_get_snapshot(&current);
        if (upgrade_mode!=UPGRADE_VIEW_MAIN) {
            bool from_confirm=(upgrade_confirming(upgrade_mode));
            upgrade_mode=UPGRADE_VIEW_MAIN;
            if (from_confirm && upgrade_from_home) native_open(N_HOME_VIEW);
            dirty=true;
            return true;
        }
        if (current.state==EPD_OTA_CHECKING || current.state==EPD_OTA_DOWNLOADING ||
            current.state==EPD_OTA_VERIFYING || current.state==EPD_OTA_REBOOTING) return false;
        native_open(N_SETTINGS);
        return true;
    }
    default:
        return false;
    }
}
static uint8_t side_edge_for(point_t p) {
    if (!settings_gestures() || menu || *notice ||
        page==N_LOCK || page==N_RESET || page==N_INTRO) return SIDE_NONE;
    touch_scope_t scope=native_touch_scope();
    if (scope.tab>=0 && p.y>=UI_NAV_TOUCH_TOP) return SIDE_NONE;
    int margin=settings_gesture_edge_px();
    if (p.x<margin) return SIDE_LEFT;
    if (p.x>=WIDTH-margin) return SIDE_RIGHT;
    return SIDE_NONE;
}
static void power_touch(touch_event_t event,point_t p)
{
    power_action_t old=power_dialog.target,action=POWER_NONE;
    if (event==N_DOWN) {
        if (dirty || *notice || canvas->dirty.w || board_power_pending()) return;
        tracking=true;
        power_dialog_press(&power_dialog,p.x,p.y);
    } else if (!tracking || event==N_HOLD) return;
    else if (event==N_CANCEL) {
        tracking=false;
        power_dialog.target=POWER_NONE;
    } else {
        tracking=event!=N_UP;
        action=power_dialog_move(&power_dialog,p.x,p.y,!tracking);
    }
    if (action==POWER_CANCEL) {
        native_open(before_power);
        return;
    }
    if (action!=POWER_NONE) {
        power_button_draw(canvas,action,POWER_BUSY_VIEW,english);
        (void)native_present_button(canvas);
        native_input_clear();
        if (!board_power_request(action==POWER_RESTART)) {
            native_redraw();
            native_notice(TR("操作失败，请检查设备状态","Operation failed"));
        }
        return;
    }
    if (old==power_dialog.target) return;
    if (old!=POWER_NONE) power_button_draw(canvas,old,POWER_IDLE_VIEW,english);
    if (power_dialog.target!=POWER_NONE) power_button_draw(canvas,power_dialog.target,POWER_PRESSED_VIEW,english);
    if (!native_present_button(canvas)) native_redraw();
}

static void keyboard_redraw(void)
{
    if (page==N_HOME_VIEW) home_keyboard_redraw();
    else dirty=true;
}

void native_touch(touch_event_t event,point_t p)
{
    if (page==N_LOCK || (page==N_HOME_VIEW && home_tts_locked())) return;
    if (page==N_POWER) {
        activity=native_ms();
        power_touch(event,p);
        return;
    }
    if (page==N_HOME_VIEW && home_reader_locked() && event!=N_CANCEL) return;
    activity=native_ms();
    if (event==N_CANCEL || event==N_UP || (event==N_MOVE &&
        (abs(origin.x-p.x)>RC_SLOP || abs(origin.y-p.y)>RC_SLOP))) {
        if (ui_keyboard_hint_release(event!=N_UP,activity)) keyboard_redraw();
    }
    if (event==N_DOWN) {
        home_reader_interrupt();
        if (toast && !dismiss()) return;
        origin=p;
        tracking=true;
        edge=!menu && p.y<32 && clean_frame();
        side_edge=SIDE_NONE;
        side_deferred=root_zone=false;
        opening=false;
        pull_at=native_ms();
        if (menu) { menu_touch(event,p); return; }
        if (edge) return;
        if (page==N_LIGHT && p.y>=236 && p.y<524 && clean_frame()) {
            light_drag_start(&drag,NULL,Q_BRIGHTNESS,p.x);
            return;
        }
        bool captured=page==N_HOME_VIEW && home_gesture_capture(p);
        if (!captured) side_edge=side_edge_for(p);
        if (side_edge!=SIDE_NONE) {
            side_deferred=true;
            return;
        }
        root_zone=!captured && page==N_HOME_VIEW && settings_gestures() &&
                  home_horizontal_zone(p)==HOME_ZONE_ROOT;
        if (ui_keyboard_layout_id()) {
            touch_scope_t scope=native_touch_scope();
            if (native_keyboard_ready(scope) && ui_keyboard_hint_press(p.x,p.y,scope.keys_top))
                keyboard_redraw();
        }
    } else if (!tracking) return;
    if (drag.active) {
        drag.x=p.x;
        if (event==N_UP || event==N_CANCEL) finish_slider(event==N_UP,false);
        return;
    }
    if (event==N_CANCEL) {
        bool was_deferred=side_deferred;
        tracking=edge=side_deferred=root_zone=false;
        side_edge=SIDE_NONE;
        if (!menu && !was_deferred && page==N_HOME_VIEW) home_touch(event,p);
        return;
    }
    if (menu) { menu_touch(event,p); return; }
    if (edge) {
        if (quick_pull(origin,p) && native_elapsed(pull_at)<=1500) {
            edge=false;
            show_menu(p,event!=N_UP);
            return;
        }
        if (event==N_MOVE && abs(p.x-origin.x)<72) return;
        edge=false;
        if (page==N_HOME_VIEW) home_touch(N_DOWN,origin);
    }
    if (side_edge!=SIDE_NONE) {
        int dx=p.x-origin.x,dy=p.y-origin.y;
        int ax=abs(dx),ay=abs(dy);
        if (event==N_HOLD) {
            side_edge=SIDE_NONE;
            if (side_deferred) {
                side_deferred=false;
                if (page==N_HOME_VIEW) home_touch(N_DOWN,origin);
            }
        } else if (event==N_MOVE) {
            if (ay>ax && ay>RC_SLOP) {
                side_edge=SIDE_NONE;
                if (side_deferred) {
                    side_deferred=false;
                    if (page==N_HOME_VIEW) home_touch(N_DOWN,origin);
                }
            } else return;
        } else if (event==N_UP) {
            uint8_t side=side_edge;
            side_edge=SIDE_NONE;
            side_deferred=false;
            if (ax>=RC_SWIPE && ax>ay) {
                tracking=false;
                bool inward=(side==SIDE_LEFT && dx>0) || (side==SIDE_RIGHT && dx<0);
                if (inward) {
                    bool ready=canvas && !canvas->dirty.w && !*notice &&
                               (page==N_HOME_VIEW?home_frame_ready():!dirty);
                    if (perform_edge_back()) {
                        if (ready) edge_feedback_show(canvas,side==SIDE_RIGHT,origin.y);
                        native_gesture_swipe(dx);
                    }
                }
                return;
            }
            if (ax*ax+ay*ay>RC_SLOP*RC_SLOP && ax>=ay) {
                tracking=false;
                return;
            }
            if (page==N_HOME_VIEW) home_touch(N_DOWN,origin);
        }
    }
    if (root_zone) {
        int dx=p.x-origin.x,dy=p.y-origin.y;
        int ax=abs(dx),ay=abs(dy);
        if (event==N_HOLD || (event==N_MOVE && ay>ax && ay>RC_SLOP)) root_zone=false;
        else if (event==N_UP) {
            root_zone=false;
            if (ax>=RC_SWIPE && ax>ay) {
                int tab=native_touch_scope().tab;
                if (tab>=0) {
                    int next=(tab+(dx<0?1:3))%4;
                    home_touch(N_CANCEL,p);
                    tracking=false;
                    native_select_tab(next);
                    native_gesture_swipe(dx);
                    return;
                }
            }
        }
    }
    if (page==N_HOME_VIEW) home_touch(event,p);
    else if (event==N_HOLD && page==N_WALLPAPER && choosing && album_preview<0 &&
             abs(origin.x-p.x)<28 && abs(origin.y-p.y)<28) {
        int card=wallpaper_album_hit_card(p.x,p.y);
        if (card>=0 && (unsigned)album_page*3u+(unsigned)card<album.count) {
            album_preview=(int)((unsigned)album_page*3u+(unsigned)card);
            tracking=false;
            dirty=true;
        }
    }
    else if (event==N_UP) {
        int target_tab=page==N_SETTINGS?pref_swipe(settings_tab,origin.x,origin.y,p.x,p.y):-1;
        if (page==N_PREF_DETAIL) {
            if (!*notice) { settings_detail_touch(origin,p); dirty=true; }
        }
        else if (page==N_TTS_SETUP) { if (tts_setup_input(origin,p)) dirty=true; }
        else if (file_transfer_page(page)) {
            if (!*notice && transfer_screen_input(origin,p,false,english)) dirty=true;
        }
        else if (target_tab>=0) switch_settings(target_tab,p.x-origin.x);
        else if (page==N_WALLPAPER && !choosing && !wall_rot_open && !ticket_gallery_open &&
                 settings_gestures() && origin.y<UI_NAV_TOUCH_TOP &&
                 abs(origin.x-p.x)>=RC_SWIPE && abs(origin.x-p.x)>abs(origin.y-p.y)) {
            bool want=p.x<origin.x;
            if (want!=off_tab) { off_tab=want; wall_probe_hero_disk(); dirty=true; }
        }
        else if (page==N_WALLPAPER && choosing && album_preview<0 &&
                 origin.y>=346 && origin.y<881 &&
                 abs(origin.x-p.x)>65 && abs(origin.x-p.x)>abs(origin.y-p.y))
            choose_photo(p,p.x<origin.x?1:-1);
        else if (page==N_WALLPAPER && ticket_gallery_open &&
                 origin.y>=252 && origin.y<812 &&
                 abs(origin.x-p.x)>65 && abs(origin.x-p.x)>abs(origin.y-p.y)) {
            int pages=(ticket_scope==0?4:ticket_scope==2?1:1);
            if (pages>1) {
                ticket_page=(ticket_page+(p.x<origin.x?1:-1)+pages)%pages;
                dirty=true;
            }
        }
        else if (abs(origin.x-p.x)<28 && abs(origin.y-p.y)<28) tap(p);
    }
    if (event==N_UP) tracking=false;
}
static void remote_input(void) {
    bt_action_t action=bluetooth_poll();
    if (action==BT_NONE || tracking || menu || toast || page==N_LOCK || page==N_RESET ||
        page==N_POWER || page==N_PASSWORD || page==N_INTRO || ui_keyboard_layout_id()) return;
    activity=native_ms();
    if (action==BT_LOCK) epd_lock_enter();
    else if (action==BT_LIGHT) native_light_toggle();
    else if (action==BT_CAPTURE && quick_allowed(page)) native_capture();
    else if (action==BT_REFRESH && clean_frame()) {
        if (manual_night_clean()) return;
        epd_wave_request_full();
        canvas->dirty=(mogo_rect_t){0,0,WIDTH,HEIGHT};
        if (!native_present(canvas)) native_redraw();
    } else if (action==BT_BACK && page!=N_HOME_VIEW) tap((point_t){0,0});
    else if (action<=BT_BACK && page==N_HOME_VIEW && !home_reader_locked()) {
        home_reader_interrupt();
        home_key(action==BT_PREVIOUS,action==BT_BACK);
    }
}
void native_pages_process(void)
{
    if (tts_setup_tick(page)) dirty=true;
    if (tts_busy()) activity=native_ms();
    if (!home_tts_locked()) remote_input();
    if (ui_keyboard_hint_expire(native_ms())) keyboard_redraw();
    if (page==N_RESET && !system_reset_blocks_apps()) {
        if (oobe_blocks_apps()) settings_start_oobe();
        else native_open(N_HOME_VIEW);
    }
    if (*notice && native_elapsed(notice_at)>=2000) { *notice=0; native_redraw(); }
    unsigned timeout=ui_settings_lock_timeout_ms();
    if (page==N_UPGRADE && (upgrade_consent.release || upgrade.state==EPD_OTA_REBOOTING))
        activity=native_ms();
    if (!tracking && page!=N_LOCK && page!=N_RESET && page!=N_INTRO && !oobe_blocks_apps() && timeout &&
        native_elapsed(activity)>=timeout) epd_lock_enter();
    if (board_power_pending()) return;
    if (toast && native_elapsed(toast_at)>=1200) dismiss();
    if ((menu || drag.active) && (system_reset_blocks_apps() || storage_release_requested())) {
        native_redraw();
        return;
    }
    if (drag.active && !light_drag_process(&drag)) finish_slider(false,true);
    if (menu && !tracking && native_elapsed(menu_checked)>=1500) {
        quick_status_t old=quick;
        sample_menu();
        if (quick.notice || home_status_changed(old.status,quick.status) || old.wifi!=quick.wifi ||
            old.light!=quick.light || old.frontlight!=quick.frontlight || old.mode_available!=quick.mode_available ||
            old.brightness!=quick.brightness || old.temperature!=quick.temperature) redraw_menu(NULL);
    }
    if (menu || toast) return;
    if (!dirty && !tracking && !*notice && !drag.active && !oobe_blocks_apps() &&
        native_elapsed(activity)>=10000 && native_elapsed(prompt_polled)>=1000 &&
        (page==N_HOME_VIEW || page==N_SETTINGS || page==N_UPGRADE)) {
        prompt_polled=native_ms();
        if (epd_ota_prompt_pending() && !storage_changing() && !usb_card_reader_active() &&
            (page!=N_HOME_VIEW || native_touch_scope().tab>=0)) {
            bool from_home=page==N_HOME_VIEW;
            native_open(N_UPGRADE);
            upgrade_from_home=from_home;
            return;
        }
    }
    if (page==N_HOME_VIEW) {
        home_process();
        if (page==N_HOME_VIEW && !*notice) return;
    }
    if (!tracking && native_elapsed(checked)>=750) {
        uint32_t pg_t0=tab_stall_start();
        checked=native_ms();
        if (page==N_UPGRADE && !dirty && !*notice) {
            epd_ota_snapshot_t current;
            epd_ota_get_snapshot(&current);
            if (upgrade_take_install(&upgrade_consent,&current,storage_card_session())) {
                if (!epd_ota_install_now()) native_notice(TR("请检查电量和 TF 卡","Check battery and TF card"));
                mark_background_dirty();
            } else if (current.state!=upgrade.state || current.error!=upgrade.error ||
                current.offer.release_id!=upgrade.offer.release_id ||
                (current.state!=EPD_OTA_DOWNLOADING && current.revision!=upgrade.revision) ||
                upgrade_session!=storage_card_session()) {
                mark_background_dirty();
            } else if (current.state==EPD_OTA_DOWNLOADING && upgrade_mode==UPGRADE_VIEW_MAIN &&
                       upgrade_progress_due(upgrade.progress_pct,current.progress_pct,native_elapsed(progress_at))) {
                upgrade_progress_delta(canvas,upgrade.progress_pct,current.progress_pct,
                                       current.downloaded_bytes,current.total_bytes);
                upgrade=current;
                progress_at=native_ms();
                dirty=!native_present_partial(canvas);
            }
        }
        if (page==N_LOG_VIEW && upload.phase==SEND_ACTIVE) {
            uint32_t previous=upload.sent;
            log_send_poll(&upload);
            if (upload.phase!=SEND_ACTIVE || upload.sent!=previous) mark_background_dirty();
        }
        if (page==N_LOG_VIEW && upload.phase==SEND_CONFIRM &&
            (!storage_card_io_available() || storage_card_session()!=upload.session)) {
            upload.phase=SEND_CARD;
            mark_background_dirty();
        }
        if (page==N_LOG_VIEW && upload.phase==SEND_IDLE && !dirty && !*notice && native_elapsed(log_checked)>=2000) {
            device_log_status_t s=device_log_status();
            if (!s.ready || s.session!=log_view.session) confirm_clear=false;
            if (s.ready!=log_view.ready || s.session!=log_view.session || s.lines!=log_view.lines ||
                s.bytes!=log_view.bytes || s.dropped!=log_view.dropped || s.errors!=log_view.errors)
                mark_background_dirty();
            log_view=s;
            log_checked=native_ms();
        }
        if (page==N_USAGE && !dirty && !*notice && native_elapsed(usage_updated)>=60000) {
            energy_draw(false);
            dirty=!native_present_partial(canvas);
        }
        if (page==N_LOCK && !dirty && !native_lock_tick(canvas,english)) dirty=true;
        if (page==N_WALLPAPER && choosing && !gallery_current(&album)) {
            gallery_close(&album); choosing=false; dirty=true;
        }
        if (page==N_PREF_DETAIL && settings_detail_changed()) {
            if (!dirty && !*notice && settings_guide_meter(canvas)) dirty=!native_present_partial(canvas);
            else mark_background_dirty();
        }
        if (page==N_SETTINGS && (home_status_changed(settings_status,native_status_sample()) ||
            settings_body_changed(settings_tab))) background_pending=true;
        if (page==N_SETTINGS || page==N_WALLPAPER || page==N_LIGHT) {
            home_wallpaper_idle();
            if (home_wallpaper_retry_cover() && page==N_WALLPAPER) {
                wall_ticket_cache_clear();
                background_pending=true;
            }
        }
        static uint32_t revision;
        if (file_transfer_page(page) && transfer_screen_changed()) mark_background_dirty();
        if (page==N_TRANSFER) {
            portal_snapshot_t s={0};
            portal_snapshot(&s);
            if (revision!=s.revision) mark_background_dirty();
            revision=s.revision;
        } else if (page==N_WIFI) {
            wlan_snapshot_t s={0};
            if (wlan_service_snapshot(&s)==RT_EOK) {
                if (wifi_from_guide && s.ready && settings_guide_connected()) {
                    wlan_service_snapshot_free(&s);
                    tab_stall_stop(PAGES_BG,pg_t0);
                    return;
                }
                if (wifi_from_tts && !s.ready) tts_joining=true;
                if (wifi_from_tts && tts_joining && s.ready) {
                    wlan_service_snapshot_free(&s);
                    tab_stall_stop(PAGES_BG,pg_t0);
                    native_open(N_TTS_SETUP);
                    return;
                }
                if (wifi_from_files && s.ready) {
                    wlan_service_snapshot_free(&s);
                    tab_stall_stop(PAGES_BG,pg_t0);
                    native_open(N_WIFI_TRANSFER);
                    return;
                }
                if (revision!=s.revision) mark_background_dirty();
                revision=s.revision;
                wlan_service_snapshot_free(&s);
            }
        }
        tab_stall_stop(PAGES_BG,pg_t0);
    }
    if (dirty) draw(false);
    else if (background_pending) {
        if (!tracking && !native_background_busy() && !storage_release_requested()) draw(true);
    } else if (page==N_PREF_DETAIL) {
        /* Preview images should not wait for the 750 ms status poll. */
        if (!tracking && !*notice && !native_background_busy() && !storage_release_requested() &&
            settings_paper_step(canvas)) dirty=!native_present_partial(canvas);
    } else wall_preview_step();
}
