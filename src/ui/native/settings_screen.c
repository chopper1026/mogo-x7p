#include "tts_setup.h"
#include "services/tts_provider.h"
// SPDX-License-Identifier: GPL-3.0-only
#include "settings_screen.h"
#include "time_screen.h"
#include "bluetooth_screen.h"
#include "tab_trace.h"
#include "app/nav_theme.h"
#include "app/home_components.h"
#include "lock_view.h"
#include "app/ui_keyboard.h"
#include "app/reader_pattern.h"
#include "services/gallery.h"
#include "services/device_log.h"
#include "storage_file.h"
#include "system_info.h"
#include "system_time_internal.h"
#include "ui_settings_internal.h"
#include "ui_scale.h"
#include "font_library.h"
#include "font_download.h"
#include "net/wlan_service.h"
#include "cloud/epd_ota.h"
#include "platform/epd_locale_internal.h"
#include "mogo_memory.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TR(zh,en) (english?(en):(zh))
#define RIPPLE_FILE STORAGE_FLASH_ROOT "/mogo/ripple.bin"
#define RIPPLE_MAGIC 0x31505758u
static uint8_t ripple_enabled;
bool settings_home_ripple(void) { return ripple_enabled!=0; }
#define GESTURE_FILE STORAGE_FLASH_ROOT "/mogo/gestures.bin"
#define GESTURE_MAGIC 0x31534758u
#define GESTURE_DEFAULT 3u
static uint8_t gesture_pref=GESTURE_DEFAULT;
bool settings_gestures(void) { return (gesture_pref&1u)!=0; }
unsigned settings_gesture_width(void) { return gesture_pref>>1; }
int settings_gesture_edge_px(void) {
    static const uint8_t widths[]={24,36,52};
    unsigned w=settings_gesture_width();
    return widths[w<=2?w:1];
}
bool settings_set_gestures(bool enabled,unsigned width) {
    if (width>2) return false;
    uint8_t next=(uint8_t)(width*2u+(enabled?1u:0u));
    if (next!=gesture_pref && !storage_record_save(GESTURE_FILE,GESTURE_MAGIC,1,&next,1)) return false;
    gesture_pref=next;
    return true;
}
#define SHOT_PREF STORAGE_FLASH_ROOT "/mogo/screenshot.bin"
#define SHOT_MAGIC 0x31544f53u
#define PROFILE_FILE STORAGE_FLASH_ROOT "/mogo/profile.bin"
#define PROFILE_MAGIC 0x31504658u
#define AVATAR_FILE STORAGE_FLASH_ROOT "/mogo/avatar.bin"
#define AVATAR_MAGIC 0x31415658u
typedef struct { char name[64],signature[64]; uint8_t full; } profile_t;
static profile_t profile;
/* v2 identifies the row without storing a card path. v1 only had pixels. */
typedef struct { uint32_t source; uint8_t pixels[PREF_AVATAR_BYTES],reserved[2]; } avatar_t;
static avatar_t *avatar;
static unsigned avatar_page;
static uint8_t shot_key;
static pref_action_t detail;
static pref_setup_t setup;
static bool setup_connected;
static uint32_t installed_session;
static char transfer_text[96];
static unsigned last_mirror;
static font_download_stage_t last_stage;
static pref_fonts_t picker;
static void locate_font(void) {
    picker.count=fonts_count();
    picker.selected=fonts_selected(FONT_SYSTEM);
    picker.page=picker.selected<picker.count?
        picker.selected/pref_font_rows(ui_scale_percent_at(ui_settings_index(UI_SETTING_UI_SCALE))):0;
}
static void open_fonts(void) {
    detail=PREF_FONT;
    picker=(pref_fonts_t){.item=fonts_item};
    fonts_scan();
    locate_font();
}
static enum { LIST, NAME, SIGNATURE, IMAGE, PAPER_PREVIEW } mode;
static ui_text_edit_t edit;
static char draft[64];
static gallery_t gallery;
static bool english;
static home_status_t status;

static const char *device_name(void) { return *profile.name?profile.name:"mogo"; }
static void publish(void) { home_identity(profile.signature,avatar?avatar->pixels:NULL,profile.full); }
static bool save_profile(profile_t next) {
    if (!storage_record_save(PROFILE_FILE,PROFILE_MAGIC,1,&next,sizeof next)) return false;
    profile=next;
    publish();
    return true;
}
bool settings_signature(char text[64],bool save) {
    if (!save) { strcpy(text,profile.signature); return true; }
    profile_t next=profile;
    memset(next.signature,0,sizeof next.signature);
    if (strlen(text)>=sizeof next.signature) return false;
    strcpy(next.signature,text);
    return save_profile(next);
}
void settings_init(void) {
    if (!storage_record_load(RIPPLE_FILE,RIPPLE_MAGIC,1,&ripple_enabled,1) || ripple_enabled>1)
        ripple_enabled=1;
    if (!storage_record_load(GESTURE_FILE,GESTURE_MAGIC,1,&gesture_pref,1) || gesture_pref>5)
        gesture_pref=GESTURE_DEFAULT;
    if (!storage_record_load(SHOT_PREF,SHOT_MAGIC,1,&shot_key,sizeof shot_key) ||
        (shot_key!=2 && shot_key!=3)) shot_key=0;
    if (!storage_record_load(PROFILE_FILE,PROFILE_MAGIC,1,&profile,sizeof profile) ||
        profile.name[63] || profile.signature[63] || profile.full>1) profile=(profile_t){0};
    mogo_free(avatar);
    avatar=mogo_calloc(1,sizeof *avatar);
    if (avatar && !storage_record_load(AVATAR_FILE,AVATAR_MAGIC,2,avatar,sizeof *avatar) &&
        !storage_record_load(AVATAR_FILE,AVATAR_MAGIC,1,avatar->pixels,PREF_AVATAR_BYTES)) {
        mogo_free(avatar);
        avatar=NULL;
    }
    publish();
    system_time_settings_t time;
    system_time_get_settings(&time);
    home_hour_format(time.hour24);
}
unsigned settings_shot_key(void) { return shot_key; }

static ui_setting_id_t system_option(pref_action_t a) {
    switch (a) {
    case PREF_FONT: return UI_SETTING_UI_SCALE;
    case PREF_LOCK_WAIT: return UI_SETTING_TIMEOUT;
    case PREF_SLEEP: return UI_SETTING_SYSTEM_SLEEP;
    default: return UI_SETTING_COUNT;
    }
}
/* E4P offers 1, 5, 10 minutes and Off. Preserve the X7P store's six IDs. */
static const uint8_t lock_indices[]={0,2,3,5};
static unsigned option_count(pref_action_t a) {
    switch (a) {
    case PREF_LOCK_WAIT: return sizeof lock_indices/sizeof *lock_indices;
    default: {
        const ui_setting_t *item=ui_settings_item(system_option(a));
        return item?item->option_count:0;
    }
    }
}
static unsigned current(pref_action_t a) {
    switch (a) {
    case PREF_PAPER: return home_paper();
    default: return ui_settings_index(system_option(a));
    }
}
static const char *choice(pref_action_t a,unsigned i,char buf[64]) {
    switch (a) {
    case PREF_PAPER: return pref_paper_name(i,english);
    case PREF_LOCK_WAIT: if (i==5) return TR("关闭","Off"); break;
    case PREF_LANGUAGE: return i?"English":"简体中文";
    case PREF_FONT: {
        const char *name=fonts_name(FONT_SYSTEM);
        size_t n=strlen(name);
        if (n>50) { n=50; while (n && (name[n]&0xc0)==0x80) --n; }
        snprintf(buf,64,"%.*s · %u%%",(int)n,name,ui_scale_percent_at(i));
        return buf;
    }
    default: break;
    }
    snprintf(buf,64,"%s",ui_settings_option(system_option(a),i));
    return buf;
}
static bool apply(unsigned i) {
    switch (detail) {
    case PREF_LOCK_WAIT: return ui_settings_set(UI_SETTING_TIMEOUT,lock_indices[i]);
    default: return ui_settings_set(system_option(detail),i);
    }
}

static bool shown_wifi,shown_bt;
bool settings_body_changed(unsigned tab) {
    return tab==0 && (shown_wifi!=ui_settings_enabled(UI_SETTING_WIFI) || shown_bt!=native_bluetooth_enabled());
}
void settings_body(mogo_canvas_t *c,unsigned tab,bool en,const char *shelf) {
    uint32_t pr_t0=tab_sub_start();
    english=en;
    pref_view_t v={.tab=tab,.english=en,
                   .full=profile.full,.bluetooth=native_bluetooth_enabled()};
    char buffers[PREF_SLEEP-PREF_FONT+1][64],version[128],wifi[WLAN_SERVICE_SSID_BYTES+1];
    if (tab==0) {
        shown_wifi=ui_settings_enabled(UI_SETTING_WIFI);
        shown_bt=v.bluetooth;
        v.value[PREF_BT]=shown_bt?TR("已开启","On"):TR("已关闭","Off");
        v.value[PREF_PROFILE]=device_name();
        wlan_snapshot_t net={0};
        if (wlan_service_snapshot(&net)==RT_EOK) {
            snprintf(wifi,sizeof wifi,"%s",net.connected?net.current.id.ssid:
                     net.enabled?TR("未连接","Disconnected"):TR("已关闭","Off"));
            v.value[PREF_WIFI]=wifi;
            wlan_service_snapshot_free(&net);
        } else v.value[PREF_WIFI]=TR("不可用","Unavailable");
        v.value[PREF_TTS]=tts_key_configured(NULL)?"已配置":"未配置";
        v.value[PREF_TIME]=TR("设置","Set");
    } else if (tab==1) {
        v.value[PREF_RIPPLE]=ripple_enabled?TR("水波纹","Ripple"):TR("普通","Normal");
        for (pref_action_t a=PREF_FONT;a<=PREF_SLEEP;a++)
            if (option_count(a)) v.value[a]=choice(a,current(a),buffers[a-PREF_FONT]);
    } else if (tab==2) {
        unsigned wall=home_wallpaper_settings().standby;
        v.value[PREF_SHELF]=shelf;
        v.value[PREF_WALL]=ticket_wall(wall)?TR("阅读票根","Reading ticket"):
            collage_wall(wall)?TR("书架拼贴","Shelf collage"):
            bookmark_wall(wall)?TR("透明书封","Clear cover"):
            calendar_wall(wall)?TR("日历","Calendar"):clock_wall(wall)?TR("简约时钟","Clock"):
            book_wall(wall)?TR("书籍封面","Book cover"):custom_wall(wall)?TR("自定义图片","Custom"):TR("默认","Default");
        v.value[PREF_SIGNATURE]=profile.signature[0]?profile.signature:TR("未设置","Not set");
        v.value[PREF_GESTURES]=settings_gestures()?TR("已开启","On"):TR("已关闭","Off");
        const char *custom_bg=home_paper_bg_name();
        v.value[PREF_PAPER]=custom_bg && *custom_bg?custom_bg:choice(PREF_PAPER,current(PREF_PAPER),buffers[0]);
        v.value[PREF_QUICK]=TR("显示与排序","Show & reorder");
    } else {
        system_info_t info;
        system_info_identity(&info);
        snprintf(version,sizeof version,TR("版本 %s · 构建 %s","Version %s · Built %s"),info.ui_version,info.build_date);
        v.version=version;
        v.value[PREF_LANGUAGE]=choice(PREF_LANGUAGE,en,buffers[0]);
        v.value[PREF_UPGRADE]=epd_ota_has_badge(NULL)?TR("有新版本","Available"):info.ui_version;
        v.value[PREF_LOG]=device_log_status().enabled?TR("系统","System"):TR("关闭","Off");
        tab_sub_stop(PRIME,pr_t0);
        tab_mark(TT_CONTENT);
        pref_draw(c,&v);
        return;
    }
    tab_sub_stop(PRIME,pr_t0);
    tab_mark(TT_CONTENT);
    pref_draw(c,&v);
}

static void failure(void) { native_notice(TR("操作失败，请检查设备状态","Operation failed")); }
static void begin_edit(bool sign) {
    mode=sign?SIGNATURE:NAME;
    snprintf(draft,sizeof draft,"%s",sign?profile.signature:device_name());
    ui_text_edit_init(&edit,draft,sizeof draft);
    ui_keyboard_begin(&edit,false);
}
void settings_select(pref_action_t action) {
    switch (action) {
    case PREF_TTS: tts_setup_start(false); return;
    case PREF_WIFI: native_open(N_WIFI); return;
    case PREF_BT: bluetooth_open(); break;
    case PREF_RIPPLE: {
        uint8_t next=!ripple_enabled;
        if (storage_record_save(RIPPLE_FILE,RIPPLE_MAGIC,1,&next,1)) ripple_enabled=next;
        else failure();
        return;
    }
    case PREF_FULL: {
        profile_t next=profile;
        next.full^=1;
        if (!save_profile(next)) failure();
        return;
    }
    case PREF_SHELF: native_open(N_SHELF_STYLE); return;
    case PREF_WALL: native_open(N_WALLPAPER); return;
    case PREF_QUICK: native_open(N_QUICK); return;
    case PREF_GRID:
        if (home_open_components()) return;
        /* fall through when home is unavailable */
    case PREF_UPGRADE: if (action==PREF_UPGRADE) { native_open(N_UPGRADE); return; } break;
    case PREF_USAGE: native_open(N_USAGE); return;
    case PREF_LOG: native_open(N_LOG_VIEW); return;
    default: break;
    }
    detail=action;
    mode=LIST;
    if (action==PREF_LANGUAGE || action==PREF_GUIDE) {
        english=!strcmp(epd_locale_get(),"en_us");
        setup=(pref_setup_t){.english=english,.preset=-1};
    }
    if (action==PREF_TIME) time_screen_open();
    if (action==PREF_SIGNATURE) begin_edit(true);
    if (action==PREF_PAPER) home_paper_bg_open();
    native_open(N_PREF_DETAIL);
    if (action==PREF_FONT) open_fonts();
}
void settings_start_oobe(void) {
    english=!strcmp(epd_locale_get(),"en_us");
    detail=PREF_GUIDE;
    mode=LIST;
    setup=(pref_setup_t){.english=english,.first_boot=true,.preset=-1};
    native_open(N_PREF_DETAIL);
}
static void cancel_setup_download(void) {
    if (!setup.downloading) return;
    font_download_cancel();
    setup.downloading=false;
    setup.notice=TR("下载已取消","Download cancelled");
}
void settings_detail_close(void) {
    if (detail==PREF_GUIDE) cancel_setup_download();
    if (detail==PREF_BT) bluetooth_close();
    if (detail==PREF_FONT) {
        if (picker.modal==PREF_DOWNLOADING) font_download_cancel();
        fonts_close_list();
        picker.modal=PREF_FACES;
    }
    if (detail==PREF_PAPER) home_paper_bg_close();
    if (mode==NAME || mode==SIGNATURE) ui_keyboard_end();
    if (mode==IMAGE) gallery_close(&gallery);
    mode=LIST;
}
static bool in_setup(void) { return detail==PREF_LANGUAGE || detail==PREF_GUIDE; }
void settings_detail_scope(touch_scope_t *s) {
    s->detail=detail*8+mode;
    if (detail==PREF_BT) s->layout=bluetooth_layout();
    if (detail==PREF_TIME) s->layout=time_screen_layout();
    if (detail==PREF_FONT) {
        s->session=storage_card_session();
        s->layout=picker.page*4+picker.modal;
    }
    if (in_setup()) {
        s->layout=setup.step*4+setup_connected+2*setup.downloading+setup.installed;
        if (setup.step==SETUP_FONT) s->session=storage_card_session();
    }
    if (mode==NAME || mode==SIGNATURE) { s->keys_top=PREF_KEYS_Y; s->layout=ui_keyboard_layout_id(); }
    if (mode==IMAGE) { s->session=gallery.session; s->layout=avatar_page; }
}
static void font_result(font_result_t result) {
    if (result!=FONT_OK) native_notice(fonts_error(result,english));
    else {
        locate_font();
        if (!fonts_same()) picker.modal=PREF_SYNC;
    }
}
static const char *download_error(void) {
    switch (font_download_stage()) {
    case FONT_NET_CARD: return TR("请检查 TF 卡和剩余空间","Check TF card and free space");
    case FONT_NET_CLOCK: return TR("校时失败，请检查日期和网络","Check date and network");
    case FONT_NET_TLS: return TR("证书校验失败，请检查日期和网络","Check date and secure connection");
    case FONT_NET_OFFLINE: return TR("网络未就绪，请重新连接 Wi-Fi","Reconnect to Wi-Fi");
    case FONT_NET_INVALID: return TR("字体校验失败，请重试","Invalid font. Try again");
    case FONT_NET_CANCELLED: return TR("下载已取消","Download cancelled");
    default: return TR("下载失败，请检查网络后重试","Check network and retry");
    }
}
static bool download_progress(bool guide,bool force) {
    unsigned mirror=font_download_mirror();
    font_download_stage_t stage=font_download_stage();
    unsigned percent=font_download_percent();
    unsigned *shown=guide?&setup.progress:&picker.progress;
    if (!force && last_stage==stage && last_mirror==mirror &&
        (*shown!=0)==(percent!=0) && *shown/5==percent/5) return false;
    last_stage=stage;
    last_mirror=mirror;
    *shown=percent;
    const char *message=stage==FONT_NET_WAIT?TR("正在连接 Wi-Fi","Connecting to Wi-Fi"):
        stage==FONT_NET_TIME?TR("正在校准时间","Syncing time"):
        stage==FONT_NET_VERIFY?TR("正在校验字体","Checking font"):NULL;
    if (message) snprintf(transfer_text,sizeof transfer_text,"%s",message);
    else if (!percent) snprintf(transfer_text,sizeof transfer_text,
        TR("正在连接下载源 %u","Connecting to mirror %u"),mirror);
    else snprintf(transfer_text,sizeof transfer_text,TR("下载源 %u   /   %u KiB","Mirror %u   /   %u KiB"),
                  mirror,font_download_kib());
    if (guide) setup.notice=transfer_text;
    else picker.download_status=transfer_text;
    return true;
}
static void setup_font_result(font_result_t result) {
    setup.installed=result==FONT_OK;
    installed_session=storage_card_session();
    setup.notice=setup.installed?TR("字体已安装","Font installed"):fonts_error(result,english);
}
static void setup_get_font(void) {
    if (!storage_card_io_available()) { setup.notice=TR("请插入 TF 卡","Insert a TF card"); return; }
    if (font_download_busy()) { setup.notice=TR("请稍后重试","Try again shortly"); return; }
    fonts_poll();
    font_result_t result=fonts_recommended();
    if (result!=FONT_GONE) { setup_font_result(result); return; }
    if (!native_wifi_connected()) { native_open(N_WIFI); return; }
    setup.downloading=font_download_start();
    if (setup.downloading) download_progress(true,true);
    else setup.notice=TR("无法开始下载，请重试","Cannot start download. Retry");
}
bool settings_guide_connected(void) {
    if (detail!=PREF_GUIDE || (setup.step!=SETUP_WIFI && setup.step!=SETUP_FONT) ||
        !native_wifi_connected()) return false;
    native_open(N_PREF_DETAIL);
    if (setup.step==SETUP_WIFI) setup.step=SETUP_FONT;
    else setup_get_font();
    return true;
}
bool settings_guide_meter(mogo_canvas_t *c) {
    if (detail!=PREF_GUIDE || !setup.downloading) return false;
    pref_setup_meter(c,&setup);
    return true;
}
bool settings_paper_step(mogo_canvas_t *c) {
    if (detail!=PREF_PAPER || mode!=LIST) return false;
    int slot=home_paper_bg_warm();
    if (slot<0) return false;
    pref_paper_bg_t bg;
    home_paper_bg_view(&bg);
    pref_paper_thumb(c,&bg,slot);
    return true;
}
bool settings_detail_changed(void) {
    if (detail==PREF_BT && bluetooth_changed()) return true;
    if (detail==PREF_TIME && time_screen_changed()) return true;
    bool guide=detail==PREF_GUIDE && setup.step==SETUP_FONT;
    if (guide && setup.installed && (!storage_session_valid(STORAGE_SD,installed_session) ||
        fonts_missing(FONT_SYSTEM) || fonts_missing(FONT_READER))) {
        setup_font_result(FONT_GONE);
        return true;
    }
    if ((guide && setup.downloading) || (detail==PREF_FONT && picker.modal==PREF_DOWNLOADING)) {
        if (font_download_busy()) return download_progress(guide,false);
        bool ok=font_download_success();
        if (guide) {
            setup.downloading=false;
            if (ok) setup_font_result(fonts_recommended());
            else setup.notice=download_error();
        } else {
            picker.modal=PREF_FACES;
            if (ok) {
                fonts_scan();
                font_result(fonts_recommended());
            } else native_notice(download_error());
        }
        return true;
    }
    if (mode==IMAGE) {
        if (gallery_current(&gallery)) return home_status_changed(status,native_status_sample());
        settings_detail_close();
        return true;
    }
    if (in_setup()) return setup.step==SETUP_WIFI && setup_connected!=native_wifi_connected();
    return home_status_changed(status,native_status_sample());
}

/* Retain only the centered, square thumbnail. No photo path or open card handle. */
static void thumbnail(uint8_t *out) {
    const cover_image_t *image=&gallery.photo.image;
    unsigned w=image->width,h=image->height,side=w<h?w:h;
    for (unsigned i=0;i<82*82;i+=2) {
        unsigned y=(h-side)/2+(2*(i/82)+1)*side/164;
        unsigned x=(w-side)/2;
        const uint8_t *row=image->gray+y*w+x;
        unsigned u=2*(i%82)+1;
        out[i/2]=(row[u*side/164]>>4)|(row[(u+2)*side/164]&0xf0);
    }
}
static bool set_avatar(bool custom) {
    avatar_t *next=NULL;
    if (custom) {
        next=mogo_calloc(1,sizeof *next);
        if (!next) return false;
        thumbnail(next->pixels);
        const char *path=gallery.paths[gallery.index];
        next->source=storage_crc32(path,strlen(path));
    }
    uint8_t reset=0;
    if (!(custom?storage_record_save(AVATAR_FILE,AVATAR_MAGIC,2,next,sizeof *next):
                 storage_record_save(AVATAR_FILE,AVATAR_MAGIC,1,&reset,1))) {
        mogo_free(next);
        return false;
    }
    mogo_free(avatar);
    avatar=next;
    publish();
    return true;
}
void settings_detail_draw(mogo_canvas_t *c,bool en) {
    english=en;
    painter_t p={c,glyph};
    if (in_setup()) {
        setup_connected=setup.step==SETUP_WIFI && native_wifi_connected();
        pref_setup(c,&setup,detail==PREF_GUIDE,setup_connected);
        return;
    }
    status=native_status_sample();
    home_status_draw(c,status);
    if (detail==PREF_BT) { bluetooth_draw(c,en); home_nav_draw(c,3); return; }
    if (detail==PREF_TIME) { time_screen_draw(c,en); home_nav_draw(c,3); return; }
    const char *title=mode==IMAGE?TR("选择头像","Choose avatar"):mode==NAME?TR("设备名称","Device name"):mode==SIGNATURE?pref_label(PREF_SIGNATURE,en):
        mode==PAPER_PREVIEW?TR("预览阅读背景","Preview"):
        detail==PREF_PROFILE?TR("个人资料","Profile"):detail==PREF_GRID?TR("首页组件","Home widgets"):pref_label(detail,en);
    if (detail==PREF_PROFILE || mode==SIGNATURE) pref_profile_header(c,title);
    else pref_header(c,en,title);
    if (mode==NAME || mode==SIGNATURE) {
        pref_edit(c,en,mode==SIGNATURE,&edit);
        ui_keyboard_draw(&p,PREF_KEYS_Y);
    } else if (mode==IMAGE) {
        const char *names[PREF_AVATAR_ROWS];
        int active=-1;
        unsigned first=avatar_page*PREF_AVATAR_ROWS,n=0;
        while (n<PREF_AVATAR_ROWS && first+n<gallery.count) {
            const char *path=gallery.paths[first+n],*slash=strrchr(path,'/');
            names[n]=slash?slash+1:path;
            if (avatar && avatar->source && avatar->source==storage_crc32(path,strlen(path))) active=(int)n;
            n++;
        }
        pref_avatars(c,en,avatar!=NULL,names,n,active);
    } else if (detail==PREF_PROFILE) {
        pref_profile(c,device_name());
        pref_card(c,392,172);
        pref_row(c,392,0,TR("设备名称","Device name"),device_name(),false);
        pref_row(c,392,1,TR("更换头像","Change avatar"),avatar?TR("自定义图片","Custom"):TR("默认图标","Default"),false);
    } else if (detail==PREF_PAPER) {
        pref_paper_bg_t bg={0};
        home_paper_bg_view(&bg);
        pref_paper_ex(c,en,home_paper(),mode==PAPER_PREVIEW,&bg);
    }
    else if (detail==PREF_GESTURES) pref_gestures_draw(c,en,settings_gestures(),settings_gesture_width());
    else if (detail==PREF_GRID) pref_widgets(c,en,home_widgets());
    else if (detail==PREF_FONT) {
        unsigned percent=ui_scale_percent_at(current(PREF_FONT));
        picker.count=fonts_count();
        picker.selected=fonts_selected(FONT_SYSTEM);
        if (picker.page*pref_font_rows(percent)>=picker.count) locate_font();
        picker.current=fonts_name(FONT_SYSTEM);
        picker.partial=fonts_partial();
        picker.missing=fonts_missing(FONT_SYSTEM);
        pref_font(c,en,percent,&picker);
    }
    else if (detail==PREF_SLEEP) pref_standby(c,en,current(detail));
    else {
        unsigned count=option_count(detail),selected=current(detail);
        pref_timeout(c,en,count);
        for (unsigned i=0;i<count;i++) {
            char buf[64];
            unsigned index=detail==PREF_LOCK_WAIT?lock_indices[i]:i;
            pref_row(c,PREF_WAIT_TOP,i,choice(detail,index,buf),NULL,index==selected);
        }
        if (detail==PREF_LOCK_WAIT && (selected==1 || selected==4)) {
            char buf[64],summary[96];
            snprintf(summary,sizeof summary,TR("当前设置为 %s","Currently set to %s"),choice(detail,selected,buf));
            label(p,342,650,584,summary,0);
        }
    }
    home_nav_draw(c,3);
}

static void detail_back(void) {
    if (detail==PREF_BT && bluetooth_back()) return;
    if (detail==PREF_TIME && time_screen_back()) return;
    if (mode==LIST || detail==PREF_SIGNATURE) native_open(N_SETTINGS);
    else if (mode==PAPER_PREVIEW) mode=LIST;
    else settings_detail_close();
}
bool settings_detail_back(void) {
    if (detail==PREF_FONT) {
        if (picker.modal!=PREF_FACES) {
            if (picker.modal==PREF_DOWNLOADING) font_download_cancel();
            picker.modal=PREF_FACES;
            return true;
        }
    }
    if (detail==PREF_GUIDE && setup.step>SETUP_LANG) {
        cancel_setup_download();
        setup.notice=NULL;
        setup.step--;
        return true;
    }
    if (detail==PREF_GUIDE && setup.first_boot) return false;
    detail_back();
    return true;
}
static void adjust_font(int hit) {
    unsigned index=current(PREF_FONT),next=index;
    if (hit==PF_SMALLER && index>0) --next;
    if (hit==PF_LARGER && index+1<option_count(PREF_FONT)) ++next;
    if (hit==PF_RESET) next=UI_SCALE_STANDARD;
    if (next==index) return;
    if (!ui_settings_set(UI_SETTING_UI_SCALE,next)) failure();
    else if (detail==PREF_FONT) locate_font();
}
static void setup_tap(point_t first,point_t p) {
    if (p.y<132 && p.x<200) {
        settings_detail_back();
        return;
    }
    if (p.x<40 || p.x>=644) return;
    if (setup.step==SETUP_FONT && !setup.installed && !setup.downloading &&
        p.y>=1136 && p.y<1196 && first.y>=1136 && first.y<1196) {
        setup.notice=NULL;
        setup.step=SETUP_HOME;
        return;
    }
    int y=p.y-PREF_SETUP_TOP;
    if (p.y>=PREF_SETUP_FOOT && p.y<PREF_SETUP_FOOT+92) {
        if (setup.step==SETUP_FONT && !setup.installed) {
            if (first.y<PREF_SETUP_FOOT || first.y>=PREF_SETUP_FOOT+92) return;
            if (setup.downloading) cancel_setup_download();
            else setup_get_font();
            return;
        }
        if (setup.step==SETUP_LANG && setup.english!=english &&
            !epd_locale_request(setup.english?"en_us":"zh_cn")) { failure(); return; }
        if (setup.step==SETUP_WIFI && !setup_connected) {
            if (p.x>=312) { native_open(N_WIFI); return; }
            if (p.x>=292) return;
        }
        if (setup.step==SETUP_HOME) {
            if (setup.preset>=0 && !home_apply_preset(setup.preset)) {
                failure();
                return;
            }
            if (setup.first_boot) {
                if (!native_oobe_complete()) { failure(); return; }
                setup.first_boot=false;
                native_open(N_HOME_VIEW);
                return;
            }
        }
        if (detail==PREF_LANGUAGE || setup.step==SETUP_HOME) detail_back();
        else setup.step++;
    } else if (y>=0) {
        if (setup.step==SETUP_LANG && y<286) setup.english=y>=143;
        if (setup.step==SETUP_HOME && y<138*APP_HOME_PRESET_COUNT && y%138<122)
            setup.preset=setup.preset==y/138?-1:y/138;
    }
}
static void font_touch(point_t first,point_t p,bool tap,int swipe) {
    unsigned percent=ui_scale_percent_at(current(PREF_FONT));
    unsigned rows=pref_font_rows(percent);
    int hit=pref_font_hit(p.x,p.y,percent,picker.modal);
    if (!tap) {
        if (picker.modal!=PREF_FACES || !swipe) return;
        hit=swipe>0?PF_NEXT:PF_PREV;
    } else if (hit!=pref_font_hit(first.x,first.y,percent,picker.modal)) return;
    if (hit==PF_BACK) {
        if (picker.modal!=PREF_FACES) {
            if (picker.modal==PREF_DOWNLOADING) font_download_cancel();
            picker.modal=PREF_FACES;
        } else detail_back();
    } else if (hit==PF_GET) {
        if (picker.modal==PREF_SYNC) {
            picker.modal=PREF_FACES;
            if (fonts_missing(FONT_SYSTEM)) font_result(FONT_GONE);
            else font_result(fonts_choose(FONT_READER,fonts_selected(FONT_SYSTEM),false));
        } else if (picker.modal==PREF_DOWNLOAD) {
            picker.modal=PREF_FACES;
            font_result_t result=fonts_recommended();
            if (result!=FONT_GONE) font_result(result);
            else if (!native_wifi_connected()) native_notice(TR("请先连接 Wi-Fi","Connect to Wi-Fi first"));
            else if (font_download_start()) { picker.modal=PREF_DOWNLOADING; download_progress(false,true); }
            else failure();
        } else picker.modal=PREF_DOWNLOAD;
    } else if (hit==PF_SMALLER || hit==PF_RESET || hit==PF_LARGER) adjust_font(hit);
    else if (hit==PF_PREV && picker.page) --picker.page;
    else if (hit==PF_NEXT && (picker.page+1)*rows<picker.count) ++picker.page;
    else if (hit>=0 && picker.page*rows+hit<picker.count)
        font_result(fonts_choose(FONT_SYSTEM,picker.page*rows+hit,false));
}
void settings_detail_touch(point_t first,point_t p) {
    int dx=p.x-first.x,dy=p.y-first.y;
    bool tap=abs(dx)<28 && abs(dy)<28;
    int swipe=abs(dx)>65 && abs(dx)>abs(dy)?(dx<0?1:-1):0;
    if (detail==PREF_FONT) {
        if (!swipe && abs(dy)>65) swipe=dy<0?1:-1;
        font_touch(first,p,tap,swipe);
        return;
    }
    if (mode==IMAGE && !tap) {
        if (abs(dy)>65 && abs(dy)>abs(dx)) {
            if (dy<0 && (avatar_page+1)*PREF_AVATAR_ROWS<gallery.count) ++avatar_page;
            if (dy>0 && avatar_page) --avatar_page;
        }
        return;
    }
    if (!tap && !swipe) return;
    if (in_setup()) {
        if (tap) setup_tap(first,p);
        return;
    }
    if (tap && p.y<165 && p.x<164) { detail_back(); return; }
    if (tap && (p.y>=UI_NAV_TOUCH_TOP || first.y>=UI_NAV_TOUCH_TOP)) {
        int tab=nav_tab(first.x,first.y,p.x,p.y);
        if (tab==3) native_open(N_SETTINGS);
        else if (tab>=0) { native_open(N_HOME_VIEW); home_select_tab(tab); }
        return;
    }
    if (mode==IMAGE) {
        int hit=pref_avatar_hit(p.x,p.y);
        if (hit<0 || hit!=pref_avatar_hit(first.x,first.y)) return;
        if (hit) {
            unsigned index=avatar_page*PREF_AVATAR_ROWS+hit-1;
            if (index>=gallery.count) return;
            if (!gallery_select(&gallery,index)) { native_notice(TR("无法读取图片","Cannot read image")); return; }
        }
        if (!set_avatar(hit!=0)) { book_wallpaper_clear(&gallery.photo); failure(); return; }
        settings_detail_close();
        return;
    }
    if (mode==NAME || mode==SIGNATURE) {
        if (swipe) {
            if (first.y>=PREF_KEYS_Y) ui_keyboard_page(swipe);
            return;
        }
        if (pref_edit_tap(&edit,p.x,p.y)) return;
        bool save=p.y<160 && p.x>510;
        if (ui_keyboard_contains(p.x,p.y,PREF_KEYS_Y))
            save=ui_keyboard_tap(p.x,p.y,PREF_KEYS_Y,native_ms())==UI_KEYBOARD_DONE;
        if (!save) return;
        if (ui_keyboard_pending()) { native_notice(TR("请先确认拼音","Finish composing first")); return; }
        if (mode==NAME && !draft[0]) { native_notice(TR("设备名称不能为空","Enter a device name")); return; }
        profile_t next=profile;
        strcpy(mode==NAME?next.name:next.signature,draft);
        if (save_profile(next)) detail_back();
        else failure();
        return;
    }
    if (!tap) return;
    if (detail==PREF_PROFILE) {
        int i=pref_row_hit(392,2,p.x,p.y);
        if (i!=pref_row_hit(392,2,first.x,first.y)) return;
        if (i==0) begin_edit(false);
        if (i==1) {
            gallery_open(&gallery,STORAGE_SD_ROOT,NULL,GALLERY_WALL);
            if (gallery.paths) { avatar_page=0; mode=IMAGE; }
            else { gallery_close(&gallery); failure(); }
        }
    } else if (detail==PREF_TIME) {
        time_screen_tap(first,p);
    } else if (detail==PREF_BT) {
        bluetooth_tap(first,p);
    } else if (detail==PREF_PAPER) {
        if (mode==PAPER_PREVIEW) { mode=LIST; return; }
        int hit=pref_paper_hit(p.x,p.y);
        if (hit<0 || hit!=pref_paper_hit(first.x,first.y)) return;
        if (hit==PREF_PAPER_PREVIEW) mode=PAPER_PREVIEW;
        else if (hit==PREF_PAPER_SCOPE) (void)home_paper_bg_toggle_scope();
        else if (hit==PREF_PAPER_PREV) (void)home_paper_bg_page(-1);
        else if (hit==PREF_PAPER_NEXT) (void)home_paper_bg_page(1);
        else if (hit>=PREF_PAPER_ITEM && hit<PREF_PAPER_ITEM+3)
            (void)home_paper_bg_select((unsigned)(hit-PREF_PAPER_ITEM),english);
        else if (!home_set_paper(hit)) failure();
    } else if (detail==PREF_GESTURES) {
        int hit=pref_gestures_hit(p.x,p.y);
        if (hit==PREF_GEST_NONE || hit!=pref_gestures_hit(first.x,first.y)) return;
        bool on=settings_gestures();
        unsigned w=settings_gesture_width();
        if (hit==PREF_GEST_TOGGLE) on=!on;
        else {
            if (!on || (unsigned)(hit-PREF_GEST_WIDTH)==w) return;
            w=(unsigned)(hit-PREF_GEST_WIDTH);
        }
        if (!settings_set_gestures(on,w)) native_notice(TR("保存失败，请重试","Could not save. Try again."));
    } else if (detail==PREF_GRID) {
        int hit=pref_widget_hit(p.x,p.y);
        if (hit<0 || hit!=pref_widget_hit(first.x,first.y)) return;
        if (hit==PREF_WIDGET_EDIT) {
            if (!home_customize()) native_notice(TR("请从首页打开布局编辑","Open layout editor from Home"));
        } else if (!home_set_widget(hit/3,hit%3)) failure();
    } else if (detail==PREF_SLEEP) {
        unsigned selected=current(detail);
        int hit=pref_standby_hit(p.x,p.y,selected);
        if (hit<0 || hit!=pref_standby_hit(first.x,first.y,selected) || (unsigned)hit==selected) return;
        if (!apply(hit)) failure();
    } else {
        int i=pref_row_hit(PREF_WAIT_TOP,option_count(detail),p.x,p.y);
        if (i<0 || i!=pref_row_hit(PREF_WAIT_TOP,option_count(detail),first.x,first.y)) return;
        if (!apply(i)) failure();
    }
}
