// SPDX-License-Identifier: GPL-3.0-only
#include "mogo_native.h"
#include "lock_view.h"
#include "app/lock_calendar.h"
#include "platform/epd_locale.h"
#include "mogo_memory.h"
#include "app/wallpaper_picker.h"
#include "miniz.h"
#include "../../../assets/mogo/lock.inc"

bool native_wallpaper_preview_ex(mogo_canvas_t *c,mogo_rect_t r,uint8_t mode,
                                 bool off,uint8_t ticket_style) {
    if (!c || r.x<0 || r.y<0 || r.w<=0 || r.h<=0 ||
        r.x>WIDTH-r.w || r.y>HEIGHT-r.h) return false;
    bool en=!strcmp(epd_locale_get(),"en_us");
    if (calendar_wall(mode) || clock_wall(mode))
        return lock_face_preview(c,r,native_lock_sample(true),mode==WALL_CLOCK_WIDE || mode==WALL_MONTH,
            en,calendar_wall(mode)?lock_calendar_draw:lock_clock_draw);
    if (mode)
        return home_wallpaper_draw_face(c,r,mode,off,true,ticket_style,en);
    mz_ulong n=MOGO_PIXELS/2;
    if (!c->rotation && r.w==WIDTH && r.h==HEIGHT && c->bits) {
        c->dirty=r;
        return mz_uncompress(c->bits,&n,mogo_lock_z,sizeof mogo_lock_z)==MZ_OK && n==MOGO_PIXELS/2;
    }
    uint8_t *data=mogo_alloc(n);
    if (!data) return false;
    bool valid=mz_uncompress(data,&n,mogo_lock_z,sizeof mogo_lock_z)==MZ_OK && n==MOGO_PIXELS/2;
    if (valid) for (int y=0;y<r.h;y++) {
        int row=y*HEIGHT/r.h;
        for (int x=0;x<r.w;x++) {
            int pos=(x*WIDTH/r.w)*HEIGHT+row;
            mogo_pixel(c,r.x+x,r.y+y,data[pos/2]>>((pos&1)*4));
        }
    }
    mogo_free(data);
    return valid;
}

bool native_wallpaper_preview(mogo_canvas_t *c,mogo_rect_t r,uint8_t mode) {
    bool off=mode==WALL_OFF_FIT || mode==WALL_OFF_CROP;
    return native_wallpaper_preview_ex(c,r,mode,off,home_wallpaper_ticket_style(off));
}

bool native_wallpaper_render(mogo_canvas_t *canvas,native_face_t face,bool english)
{
    const mogo_rect_t full={0,0,WIDTH,HEIGHT};
    painter_t p={canvas,glyph};
    wallpaper_settings_t prefs=home_wallpaper_settings();
    unsigned saved_rot=canvas->rotation;
    canvas->rotation=0;
    bool rotated_custom=false;
    if (face==FACE_LOW_BATTERY) {
        mogo_fill(canvas,full,15);
        const char *line=english?"Low battery. Please charge.":"电量过低，请充电";
        int width=0;
        for (int pass=0;pass<2;pass++) {
            const char *at=line;
            int x=342-width/2;
            while (*at) {
                uint32_t cp;
                size_t n=book_txt_utf8_one((const unsigned char *)at,strlen(at),&cp);
                if (!n) break;
                int advance=glyph(pass?canvas:NULL,x,540,cp,2,0,15);
                if (!pass) width+=advance;
                x+=advance;
                at+=n;
            }
        }
    } else if (face==FACE_SHUTDOWN) {
        if (calendar_wall(prefs.shutdown)) {
            lock_calendar_draw(canvas,native_lock_sample(true),prefs.shutdown==WALL_MONTH,english);
            if (prefs.hint) {
                if (prefs.shutdown==WALL_ALMANAC) lock_calendar_off_hint(canvas,english);
                else wallpaper_shutdown(p,true,english);
            }
        } else if (!home_wallpaper_draw_face(canvas,full,prefs.shutdown,true,false,
                                             home_wallpaper_ticket_style(true),english))
            wallpaper_shutdown(p,false,english);
        else if (prefs.hint) wallpaper_shutdown(p,true,english);
    } else {
        bool dynamic=clock_wall(prefs.standby) || calendar_wall(prefs.standby);
        bool ready=!dynamic && home_wallpaper_draw_face(canvas,full,prefs.standby,false,false,
                                                        home_wallpaper_ticket_style(false),english);
        if (!dynamic && !ready && !native_wallpaper_preview(canvas,full,0)) {
            mogo_fill(canvas,full,15);
            label(p,342,580,600,"mogo",0);
        }
        native_lock_paint(canvas,prefs.standby,english);
        rotated_custom=ready && custom_wall(prefs.standby);
    }
    canvas->rotation=saved_rot;
    return rotated_custom;
}
