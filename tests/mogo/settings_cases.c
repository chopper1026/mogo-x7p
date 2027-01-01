// SPDX-License-Identifier: GPL-3.0-only
/* Exercise the native settings controller and GRAY4 renderer without an RTOS. */
#include "settings_screen.h"
#include "wifi_screen.h"
#include "time_screen.h"
#include "bluetooth_screen.h"
#include "net/turner.h"
#include "net/network_time.h"
#include "device_zone.h"
#include "lock_view.h"
#include "app/gallery_view.h"
#include "app/reader_controls.h"
#include "app/reader_chrome.h"
#include "app/nav_theme.h"
#include "app/power_usage.h"
#include "app/upgrade_view.h"
#include "app/log_view.h"
#include "app/wallpaper_picker.h"
#include "app/reader_pattern.h"
#include "app/ui_keyboard.h"
#include "storage_file.h"
#include "miniz.h"
#include "system_info.h"
#include "system_time_internal.h"
#include "ui_settings_internal.h"
#include "ui_scale.h"
#include "font_source.h"
#include "font_metadata.h"
#include "mogo_memory.h"
#include "font_download.h"
#include "net/wlan_service.h"
#include "services/device_log.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static native_page_t page;
static unsigned errors,paper,scale=2,timeout,sleep_index=STANDBY_SLEEP,oobe_done;
static bool fail,bluetooth=true,en,connected=true,components_supported;
bool native_oobe_complete(void) { if (fail) return false; oobe_done++; return true; }
static int preset=-1;
static system_time_settings_t clock_settings={480,true,true};
static struct tm now={.tm_year=126,.tm_mon=11,.tm_mday=22,.tm_hour=8,.tm_min=27};
static uint8_t profile[129],image[PREF_AVATAR_BYTES+8],key=3,ripple=255,gestures=255;
static size_t stored;
static unsigned avatar_version,photo_count=8,chosen_photo;
uint32_t storage_crc32(const void *data,size_t n) { return (uint32_t)mz_crc32(0,data,n); }
void native_open(native_page_t next) {
    if (page==N_PREF_DETAIL) settings_detail_close();
    page=next;
}
void native_notice(const char *s) { assert(s && *s); errors++; }
void home_nav_draw(mogo_canvas_t *c,unsigned tab) { nav_paint(c,0,tab); }
uint32_t test_ui_ms=1;
uint32_t native_ms(void) { return test_ui_ms; }
lock_face_t native_lock_sample(bool t) { return (lock_face_t){.valid=t,.hour=8,.minute=27,.year=2026,.month=12,.day=22,.weekday=2,.charge.percent=86}; }
bool native_wifi_connected(void) { return connected; }
bool native_bluetooth_enabled(void) { return bluetooth; }
bool epd_ota_has_badge(bool *unused) { (void)unused; return false; }
const char *epd_locale_get(void) { return en?"en_us":"zh_cn"; }
bool epd_locale_request(const char *s) { en=!strcmp(s,"en_us"); return true; }
void home_select_tab(int tab) { assert(tab>=0 && tab<3); }
static pref_widgets_t widgets={.count=4};
pref_widgets_t home_widgets(void) { return widgets; }
bool home_set_widget(unsigned row,unsigned option) { assert(row<PREF_WIDGET_COUNT); widgets.choice[row]=option; return true; }
bool home_customize(void) { native_open(N_HOME_VIEW); return true; }
bool home_open_components(void) { if (!components_supported) return false; native_open(N_HOME_VIEW); return true; }
bool home_apply_preset(unsigned i) { if (fail) return false; preset=i; return true; }
static char paper_bg_active[64];
static bool paper_bg_open,paper_bg_show_all;
static unsigned paper_bg_page;
unsigned home_paper(void) { return paper; }
bool home_set_paper(unsigned i) { paper=i; paper_bg_active[0]=0; return true; }
const char *home_paper_bg_name(void) { return paper_bg_active; }
void home_paper_bg_open(void) { paper_bg_open=true; paper_bg_show_all=false; paper_bg_page=0; }
void home_paper_bg_close(void) { paper_bg_open=false; }
bool home_paper_bg_toggle_scope(void) { paper_bg_show_all=!paper_bg_show_all; paper_bg_page=0; return true; }
bool home_paper_bg_page(int delta) {
    int next=(int)paper_bg_page+delta;
    if (next<0 || next>1) return false;
    paper_bg_page=(unsigned)next;
    return true;
}
static int paper_ready=-1;
int home_paper_bg_warm(void) { int slot=paper_ready; paper_ready=-1; return slot; }
bool home_paper_bg_select(unsigned slot,bool english) {
    (void)english;
    if (!paper_bg_open || slot>=3) return false;
    snprintf(paper_bg_active,sizeof paper_bg_active,"paper%u.png",paper_bg_page*3+slot+1);
    return true;
}
void home_paper_bg_view(pref_paper_bg_t *out) {
    memset(out,0,sizeof *out);
    out->show_all=paper_bg_show_all;
    out->count=4;
    out->page=paper_bg_page;
    out->pages=2;
    out->active_name=paper_bg_active;
    static const char *names[4]={"paper1.png","paper2.png","paper3.png","paper4.png"};
    for (unsigned s=0;s<3;s++) {
        unsigned i=paper_bg_page*3+s;
        if (i>=4) break;
        out->items[s].name=names[i];
        out->items[s].active=!strcmp(paper_bg_active,names[i]);
    }
}
wallpaper_settings_t home_wallpaper_settings(void) { return (wallpaper_settings_t){.standby=WALL_CLOCK}; }
device_log_status_t device_log_status(void) { return (device_log_status_t){0}; }
void system_info_identity(system_info_t *s) { *s=(system_info_t){.ui_version="0.1.1-alpha.9",.build_date="2026-12-22"}; }
static unsigned city_id;
static network_sync_t sync_result;
static unsigned requests,scans,forgot,joins;
static turner_state_t remote={.ready=true};
static uint32_t next_key;
static uint8_t bindings[256];
static size_t bindings_size;
void native_redraw(void) {}
void turner_snapshot(turner_state_t *v) { *v=remote; }
bool turner_scan(void) {
    remote.scanning=true;
    remote.count=1;
    remote.peers[0]=(turner_peer_t){.name="Page Turner",.addr={6,5,4,3,2,1},.rssi=-52};
    ++remote.revision;
    return true;
}
bool turner_connect(const turner_peer_t *peer) {
    remote.current=*peer;
    remote.scanning=false; remote.connected=true;
    ++remote.revision;
    return true;
}
void turner_stop(void) { remote.scanning=remote.connected=false; ++remote.revision; }
bool turner_forget(const turner_peer_t *p) { assert(turner_same(p,&remote.current)); ++forgot; return true; }
uint32_t turner_poll(void) { uint32_t keycode=next_key; next_key=0; return keycode; }
network_sync_t network_time_sync_now(void) { requests++; return sync_result=connected?SYNC_BUSY:SYNC_OFFLINE; }
network_sync_t network_time_sync_status(void) { return sync_result; }
uint32_t system_time_last_sync(void) { return sync_result==SYNC_DONE?1797899220:0; }
unsigned system_time_zone(void) { return city_id; }
bool system_time_request_city(unsigned id) {
    assert(id<32);
    city_id=id;
    clock_settings.timezone_minutes=device_zone_minutes(id,system_time_get_utc());
    return true;
}
static wlan_network_t networks[]={
    {.id={.ssid="mogo",.ssid_length=4},.connected=true,.ready=true,.saved=true,.secure=true,.available=true,.rssi=-42},
    {.id={.ssid="Reading room",.ssid_length=12},.available=true,.secure=true,.rssi=-68},
    {.id={.ssid="Guest",.ssid_length=5},.available=true,.rssi=-80}};
bool wlan_network_id_equal(const wlan_network_id_t *a,const wlan_network_id_t *b) { return !strcmp(a->ssid,b->ssid); }
rt_err_t wlan_service_scan(void) { scans++; return RT_EOK; }
rt_err_t wlan_service_forget(const wlan_network_id_t *n) { assert(!strcmp(n->ssid,"mogo")); forgot++; return RT_EOK; }
rt_err_t wlan_service_connect(const wlan_network_id_t *n,const char *pw) {
    assert(!strcmp(n->ssid,"Guest") && pw && !*pw);
    joins++;
    return RT_EOK;
}
rt_err_t wlan_service_disconnect(void) { return RT_EOK; }
void system_time_get_settings(system_time_settings_t *s) { *s=clock_settings; }
int64_t system_time_get_utc(void) { return 1797899220; }
bool system_time_format(int64_t t,const char *lang,bool date,char *out,size_t n) {
    (void)t; (void)lang; (void)date;
    return snprintf(out,n,"2026-12-22 08:27")>0;
}
bool system_time_get_local(struct tm *t) { *t=now; return true; }
bool system_time_edit_local(const struct tm *t) { now=*t; return true; }
bool system_time_request_automatic(bool a) { clock_settings.automatic=a; return true; }
bool system_time_request_hour24(bool a) { clock_settings.hour24=a; return true; }
bool system_time_request_timezone(int i) { city_id=ZONE_CUSTOM; clock_settings.timezone_minutes=i; return true; }
static wlan_snapshot_t wifi_state={.connected=true,.ready=true,.enabled=true};
rt_err_t wlan_service_snapshot(wlan_snapshot_t *s) {
    *s=wifi_state;
    s->networks=networks;
    s->count=3;
    s->current=networks[0];
    return RT_EOK;
}
void wlan_service_snapshot_free(wlan_snapshot_t *s) { (void)s; }
const ui_setting_t *ui_settings_item(ui_setting_id_t id) {
    static const ui_setting_t sizes[]={{.option_count=UI_SCALE_COUNT},{.option_count=6},{.option_count=STANDBY_COUNT}};
    return id==UI_SETTING_COUNT?NULL:sizes+(id==UI_SETTING_UI_SCALE?0:id==UI_SETTING_SYSTEM_SLEEP?2:1);
}
unsigned ui_settings_index(ui_setting_id_t id) { return id==UI_SETTING_UI_SCALE?scale:id==UI_SETTING_TIMEOUT?timeout:sleep_index; }
bool ui_settings_set(ui_setting_id_t id,unsigned i) {
    if (id==UI_SETTING_UI_SCALE) { scale=i; ui_scale_apply(i); }
    else if (id==UI_SETTING_TIMEOUT) timeout=i;
    else if (id==UI_SETTING_SYSTEM_SLEEP) sleep_index=i;
    else assert(0);
    return true;
}
bool ui_settings_enabled(ui_setting_id_t id) { assert(id==UI_SETTING_WIFI); return true; }
bool ui_settings_cycle(ui_setting_id_t id) { assert(id==UI_SETTING_BLUETOOTH); bluetooth=!bluetooth; return true; }
const char *ui_settings_option(ui_setting_id_t id,unsigned i) {
    static char value[32];
    assert(i<ui_settings_item(id)->option_count);
    if (id==UI_SETTING_SYSTEM_SLEEP) return standby_label(i,en);
    const unsigned waits[]={1,3,5,10,15,0};
    assert(id==UI_SETTING_TIMEOUT);
    unsigned minutes=waits[i];
    if (minutes) snprintf(value,sizeof value,en?"%u min":"%u 分钟",minutes);
    else strcpy(value,en?"Never":"从不");
    return value;
}
extern bool card_present;
static uint8_t font_record[1024];
static size_t font_bytes;
static unsigned pins,revision=1;

/* Use new contexts for each run so the ordinary CRF metric cache cannot
 * satisfy the comparison. Exercise glyphs scattered throughout glyf. */
static uint64_t measure_index(crf_glyph *out,unsigned count,uint8_t *pixels) {
    const font_source_t *src=fonts_source(FONT_READER);
    crf_stats before,after;
    crf_get_stats(src->context,&before);
    for (unsigned i=0;i<count;i++) {
        crf_result r;
        crf_codepoint cp={0x4e00u+(i*7919u)%20902u,0};
        if (i<4) cp.codepoint=(uint32_t[]){32,65,0x3002,0x1f642}[i];
        assert(crf_batch(src->context,&src->id,(crf_style){.size_px=24+i%23},&cp,1,
                         0,out+i,1,NULL,0,&r)==CRF_OK && r.completed==1);
    }
    crf_get_stats(src->context,&after);
    for (unsigned i=0;i<32;i++) {
        crf_codepoint cp={out[i*11].codepoint,0};
        crf_result r;
        crf_glyph g;
        assert(crf_batch(src->context,&src->id,(crf_style){.size_px=36},&cp,1,
                         1,&g,1,pixels+4096*i,4096,&r)==CRF_OK && r.completed==1);
    }
    return after.read_calls-before.read_calls;
}
static void check_table_blocks(bool ready) {
    const font_source_t *src=fonts_source(FONT_READER);
    crf_font_tables t;
    assert(crf_get_tables(src->context,&t));
    reader_face_t face;
    fonts_snapshot(&face);
    FILE *f=fopen(face.path,"rb");
    assert(f);
    unsigned char data[CRF_CACHE_BLOCK_BYTES],expected[CRF_CACHE_BLOCK_BYTES];
    crf_font_identity stale=src->id;
    ++stale.generation;
    unsigned hits=0;
    for (uint32_t pos=0;pos+sizeof data<=src->id.file_size;pos+=sizeof data) {
        if (!fonts_table_copy(&src->id,pos,data,sizeof data)) continue;
        assert(ready && !fonts_table_copy(&stale,pos,data,sizeof data));
        assert(!fseek(f,pos,SEEK_SET) && fread(expected,1,sizeof data,f)==sizeof data);
        assert(!memcmp(data,expected,sizeof data));
        ++hits;
    }
    assert(!fonts_table_copy(&src->id,t.loca.offset+t.loca.length-1,data,2));
    assert(!fonts_table_copy(&src->id,t.glyf.offset,data,sizeof data));
    assert(ready ? hits>0 : !hits);
    fclose(f);
}

static void test_index(void) {
    enum { COUNT=1024 };
    static crf_glyph cold[COUNT],hot[COUNT];
    static uint8_t a[32*4096],b[32*4096];
    uint64_t baseline=measure_index(cold,COUNT,a);
    for (unsigned pass=0;pass<2;pass++) {
        fonts_init();
        assert(!fonts_index_percent());
        /* Reproduce the dashboard free-space band where the old 5 MiB
         * reserve prevented the reader from getting a measurement index. */
        mogo_host_available=4u*1024*1024;
        assert(!fonts_warm_index() && !fonts_resume_index());
        mogo_host_available=5143u*1024;
        assert(fonts_warm_index());
        const font_source_t *src=fonts_source(FONT_READER);
        crf_font_tables t;
        uint8_t chunk[4];
        assert(crf_get_tables(src->context,&t));
        assert(!fonts_table_copy(&src->id,t.cmap.offset,chunk,sizeof chunk));
        fonts_end_frame();
        if (pass) mogo_host_available=3u*1024*1024;
        unsigned limit=1500;
        while (pass?fonts_resume_index():fonts_warm_index()) {
            assert(--limit);
            fonts_end_frame();
            if (pass==0 && fonts_index_percent()>=35) break;
        }
        unsigned percent=fonts_index_percent();
        mogo_host_available=SIZE_MAX;
        assert(pass?percent==100:(percent>=35 && percent<100));
        check_table_blocks(true);
        memset(b,0,sizeof b);
        uint64_t reads=measure_index(hot,COUNT,b);
        assert(!memcmp(cold,hot,sizeof cold) && !memcmp(a,b,sizeof a));
        if (pass) assert(reads*10<baseline);
        printf("PASS font index %u%%: %llu -> %llu block reads, identical metrics and bitmaps\n",
               percent,(unsigned long long)baseline,(unsigned long long)reads);
    }
    fonts_trim_index();
    check_table_blocks(false);
    assert(!fonts_index_percent() && fonts_warm_index());
    fonts_end_frame();
    fonts_init();
    fonts_scan();
}
const char *storage_root(storage_volume_t v) { assert(v==STORAGE_SD); return "card"; }
uint32_t storage_card_session(void) { return 2; }
bool storage_session_valid(storage_volume_t v,uint32_t n) { return card_present && v==STORAGE_SD && n==2; }
void storage_lock(void) {}
void storage_unlock(void) {}
uint32_t storage_directory_revision(const char *path) { assert(path); return revision; }
uint32_t storage_path_revision(const char *path) { assert(path); return revision; }
uint32_t storage_file_writers(const char *path) { assert(path); return 0; }
bool storage_path_pin(const char *path) { assert(path); ++pins; return true; }
void storage_path_unpin(const char *path) { assert(path && pins); --pins; }
void test_font_download(void (*get_from_setup)(void));
uint32_t storage_volume_revision(storage_volume_t v) { assert(v==STORAGE_SD); return revision; }
bool storage_record_load(const char *p,uint32_t m,uint32_t v,void *data,size_t n) {
    (void)m; assert(v==1 || (v==2 && strstr(p,"avatar")));
    if (strstr(p,"turners.bin")) { if (bindings_size!=n) return false; memcpy(data,bindings,n); return true; }
    if (strstr(p,"typefaces.bin")) {
        if (font_bytes!=n) return false;
        memcpy(data,font_record,n);
        return true;
    }
    if (strstr(p,"profile")) { assert(n==sizeof profile); memcpy(data,profile,n); return true; }
    if (strstr(p,"avatar")) { if (n!=stored || v!=avatar_version) return false; memcpy(data,image,n); return true; }
    if (strstr(p,"gestures")) { assert(n==1); *(uint8_t *)data=gestures; return true; }
    assert(n==1); *(uint8_t *)data=strstr(p,"ripple")?ripple:key; return true;
}
bool storage_record_save(const char *p,uint32_t m,uint32_t v,const void *data,size_t n) {
    (void)m; assert(v==1 || (v==2 && strstr(p,"avatar")));
    if (fail) return false;
    if (strstr(p,"turners.bin")) { assert(n<=sizeof bindings); memcpy(bindings,data,n); bindings_size=n; return true; }
    if (strstr(p,"typefaces.bin")) {
        assert(n<=sizeof font_record);
        font_bytes=n;
        memcpy(font_record,data,n);
        return true;
    }
    if (strstr(p,"profile")) { assert(n==sizeof profile); memcpy(profile,data,n); }
    else if (strstr(p,"avatar")) { assert(n<=sizeof image); stored=n; avatar_version=v; memcpy(image,data,n); }
    else if (strstr(p,"ripple")) { assert(n==1); ripple=*(const uint8_t *)data; }
    else if (strstr(p,"gestures")) { assert(n==1); gestures=*(const uint8_t *)data; }
    else { assert(n==1); key=*(const uint8_t *)data; }
    return true;
}
void gallery_open(gallery_t *g,const char *root,const char *path,gallery_kind_t kind) {
    static gallery_path_t path_list[]={"card/pictures/晴天.png","card/pictures/雨后.jpg","card/pictures/小猫.png",
        "card/pictures/小狗.jpg","card/pictures/晚霞.png","card/pictures/大海.jpg","card/pictures/山谷.png","card/pictures/远山.png"};
    (void)root; (void)path; (void)kind;
    *g=(gallery_t){.paths=path_list,.count=photo_count};
}
void gallery_close(gallery_t *g) { *g=(gallery_t){0}; }
bool gallery_current(const gallery_t *g) { return g->paths!=NULL; }
bool gallery_select(gallery_t *g,unsigned i) {
    static uint8_t photo[]={255,17,51,255,255,68,85,255};
    assert(i<g->count); chosen_photo=g->index=i; g->page=i/GALLERY_ROWS; g->photo.image=(cover_image_t){photo,4,2};
    return true;
}
void book_wallpaper_clear(book_wallpaper_t *p) { *p=(book_wallpaper_t){0}; }

static void touch(int x,int y) { settings_detail_touch((point_t){x,y},(point_t){x,y}); }
static void preview(const mogo_canvas_t *c,int tab) {
    const char *dir=getenv("MOGO_SETTINGS_PREVIEW");
    if (!dir) return;
    char path[1024];
    snprintf(path,sizeof path,"%s/%s%d.pgm",dir,en?"en":"zh",tab);
    FILE *file=fopen(path,"wb");
    assert(file);
    fprintf(file,"P5\n684 1216\n255\n");
    for (int y=0;y<1216;y++) for (int x=0;x<684;x++) fputc(mogo_gray(c,x,y)*17,file);
    assert(!fclose(file));
}
static bool clock_preview(mogo_canvas_t *c,mogo_rect_t r,uint8_t mode) {
    return lock_face_preview(c,r,native_lock_sample(true),mode==WALL_CLOCK_WIDE,en,lock_clock_draw);
}
static void system_preview(mogo_canvas_t *c,pref_action_t action) {
    mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
    home_status_draw(c,native_status_sample());
    pref_header(c,en,pref_label(action,en));
    home_nav_draw(c,3);
}
static void detail_preview(mogo_canvas_t *c,int index) {
    mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
    settings_detail_draw(c,en);
    if (index>=13 && index<=17) {
        unsigned white=0;
        for (int y=1050;y<1114;y++) for (int x=320;x<590;x++) white+=mogo_gray(c,x,y)==15;
        assert(white>60 && white<4000);
    }
    preview(c,index);
}
static unsigned ink_sample(mogo_canvas_t *c,bool reader,uint32_t cp) {
    mogo_fill(c,(mogo_rect_t){0,0,100,100},15);
    int advance=(reader?reader_glyph:glyph)(c,20,20,cp,1,0,15);
    unsigned sum=advance;
    for (int y=0;y<100;y++) for (int x=0;x<100;x++) sum=sum*31+mogo_gray(c,x,y);
    return sum;
}
mogo_position_t mogo_chapter_start(const mogo_page_source_t *s,unsigned chapter) {
    (void)s; (void)chapter;
    assert(false); /* All text here belongs to one chapter. */
    return (mogo_position_t){0};
}
static unsigned font_page_end(mogo_canvas_t *c) {
    char text[2048];
    memset(text,'W',sizeof text);
    mogo_page_source_t source={.bytes=text,.len=sizeof text,.end=sizeof text,
        .chapters=1,.resident=true,.encoding=BOOK_TXT_UTF8};
    mogo_position_t anchor={.offset=27};
    mogo_type_t style={.size=1,.margin=1};
    static mogo_page_map_t map;
    mogo_page_result_t layout=mogo_draw_text_page(NULL,&source,anchor,style,reader_glyph,NULL);
    mogo_page_result_t paint=mogo_draw_text_page(c,&source,anchor,style,reader_glyph,&map);
    assert(layout.more && paint.more && layout.next.offset==paint.next.offset);
    assert(map.count && map.source[0].start==anchor.offset && map.source[map.count-1].end==paint.next.offset);
    return paint.next.offset;
}
static unsigned region_hash(const mogo_canvas_t *c,int x,int y,int w,int h) {
    unsigned sum=1;
    for (int row=y;row<y+h;row++) for (int col=x;col<x+w;col++)
        sum=sum*31+mogo_gray(c,col,row);
    return sum;
}
typedef struct { unsigned head,foot,chapter,tools; } scope_t;
static scope_t reader_scope(mogo_canvas_t *c) {
    const char *title="Winter ABC";
    chrome_config_t cfg=chrome_defaults(true);
    cfg.status=0;
    chrome_data_t d={.title=title,.chapter=title,.page=1,.total=42};
    mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
    chrome_draw((painter_t){c,glyph},&cfg,&d);
    scope_t result={.head=region_hash(c,32,0,240,80),.foot=region_hash(c,32,1140,240,76)};
    rc_paint(c,&(rc_state_t){.panel=RC_TOOLS},
             &(rc_view_t){.english=true,.title=title,.chapters=10},glyph);
    result.chapter=region_hash(c,217,RC_BAR_Y+4,250,30);
    result.tools=region_hash(c,16,RC_TOOLS_Y+63,652,48);
    return result;
}
static void test_scaling(mogo_canvas_t *c) {
    const char *long_name="超长章节名和书名混排：任意长度的名称 ABCDEFG 书架、目录、设置、传输";
    pref_wifi_t wifi={.enabled=true,.current="mogo",.total=2,.count=2,
        .rows={{long_name,true,true,true},{"Room",false,false,false}}};
    rc_view_t v={.visible=3,.toc_total=3,.entries={{.title="第一章"},{.title=long_name,.chapter=1},
        {.title="Chapter 3 · The bridge",.chapter=2,.level=2}}};
    unsigned small[4]={0};
    const unsigned indices[]={UI_SCALE_STANDARD,7,UI_SCALE_COUNT-1};
    for (int i=0;i<3;i++) {
        scale=indices[i];
        ui_scale_apply(scale);
        assert(ui_px(22)==(i==0?24:i==1?36:48) && ui_px(44)==46);
        mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
        c->dirty=(mogo_rect_t){0};
        int used=ui_line_px(c,58,220,248,34,ui_px(24),long_name,ALIGN_LEFT,0,15,UI_VALUE);
        assert(used>100 && used<=248 && c->dirty.w && c->dirty.x>=58 && c->dirty.x+c->dirty.w<=306);
        assert(c->dirty.y>=203 && c->dirty.y+c->dirty.h<=237);
        mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
        pref_title(c,false);
        settings_body(c,1,false,"书架");
        unsigned tabs=region_hash(c,42,170,144,52);
        unsigned title=region_hash(c,36,80,548,76);
        if (i==2) preview(c,34);
        mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
        pref_wifi(c,false,&wifi);
        unsigned names=region_hash(c,60,442,510,85);
        if (i==2) preview(c,35);
        rc_paint(c,&(rc_state_t){.panel=RC_TOC},&v,glyph);
        unsigned toc=region_hash(c,62,286,520,76);
        if (i==2) preview(c,36);
        if (!i) { small[0]=tabs; small[1]=title; small[2]=names; small[3]=toc; }
        else assert(tabs!=small[0] && title==small[1] && names!=small[2] && toc!=small[3]);
    }
    v.mark_count=2;
    v.marks[0].title=long_name;
    v.marks[1].title="书签 2";
    rc_paint(c,&(rc_state_t){.panel=RC_MARKS},&v,glyph);
    preview(c,37);
    settings_select(PREF_TIME);
    detail_preview(c,38);
    touch(58,114);
    system_preview(c,PREF_LOG);
    log_view_draw(c,&(device_log_status_t){.ready=true},false,false,true,NULL);
    preview(c,39);
    epd_ota_history_t history={.valid=true,.version_code=10134,.version_name="0.1.1-beta.4",
        .date="2026-12-27",.changelog="前光渐变更平滑，锁屏响应更快。修复引导字体下载、封面壁纸和书架偶尔为空的问题。优化翻页、跨章加载、进度跳转和 TXT 章节识别，减少 Wi-Fi 传输时的内存占用。"};
    system_preview(c,PREF_UPGRADE);
    upgrade_draw(c,&(epd_ota_snapshot_t){.state=EPD_OTA_UP_TO_DATE},&history,"0.1.1-beta.4",
                 "2026-12-27",true,true,UPGRADE_VIEW_MAIN,en);
    preview(c,40);
    epd_ota_snapshot_t update={.state=EPD_OTA_AVAILABLE,.has_offer=true,
        .offer={.version_name="0.1.1-beta.5",.package_size=3984589,
                .changelog="全新系统升级与 DFU 升级界面，支持查看最近一次更新日志。优化长按电源菜单与自动锁屏响应体验。修复部分 EPUB 插图页翻页残影问题。"}};
    system_preview(c,PREF_UPGRADE);
    upgrade_draw(c,&update,&history,"0.1.1-beta.4","2026-12-27",true,true,UPGRADE_VIEW_CONFIRM,en);
    preview(c,94);
    system_preview(c,PREF_UPGRADE);
    update.state=EPD_OTA_DOWNLOADING;
    update.progress_pct=57;
    update.downloaded_bytes=2271216;
    update.total_bytes=3984589;
    upgrade_draw(c,&update,&history,"0.1.1-beta.4","2026-12-27",true,true,UPGRADE_VIEW_MAIN,en);
    preview(c,95);
    system_preview(c,PREF_UPGRADE);
    mogo_fill(c,(mogo_rect_t){0,72,684,96},15);
    pref_header(c,en,en?"Release notes":"更新日志");
    upgrade_draw(c,&(epd_ota_snapshot_t){.state=EPD_OTA_UP_TO_DATE},&history,"0.1.1-beta.4",
                 "2026-12-27",true,true,UPGRADE_VIEW_HISTORY,en);
    preview(c,96);
    system_preview(c,PREF_USAGE);
    unsigned blank=region_hash(c,42,200,580,142);
    ui_power_usage_draw(c,&(power_view_t){.level=86,.count=24},0,false,false);
    assert(blank!=region_hash(c,42,200,580,142));
    preview(c,41);
    system_preview(c,PREF_GRID);
    pref_widgets(c,false,(pref_widgets_t){.count=4});
    preview(c,42);
    system_preview(c,PREF_SHELF);
    pref_shelf_draw(c,false,(shelf_settings_t){.style=SH_RAIL});
    preview(c,43);
    system_preview(c,PREF_PAPER);
    pref_paper(c,false,0,false);
    preview(c,44);
    mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
    rc_paint(c,&(rc_state_t){.panel=RC_LAYOUT,.prefs=rc_defaults()},&v,glyph);
    preview(c,45);
    chrome_editor((painter_t){c,glyph},&(chrome_config_t){.height={80,57},.visible={1,1}},&(chrome_data_t){0},0);
    preview(c,46);
    scale=UI_SCALE_STANDARD;
    ui_scale_apply(scale);
    puts("PASS 100/150/200% system text, bounded UTF-8 names, tabs, Wi-Fi and contents");
}
static void get_from_setup(void) {
    connected=false;
    settings_select(PREF_GUIDE);
    touch(480,1070);
    touch(140,1070);
    touch(480,1070);
    assert(page==N_WIFI && !settings_guide_connected());
    connected=true;
    assert(settings_guide_connected() && page==N_PREF_DETAIL);
    assert(settings_detail_changed() && fonts_same() && fonts_source(FONT_SYSTEM) && fonts_source(FONT_READER));
}
static void test_fonts(mogo_canvas_t *c) {
    en=false; scale=2; ui_scale_apply(scale);
    fonts_init();
    test_scaling(c);
    scope_t original=reader_scope(c);
    unsigned initial_end=font_page_end(c);
    unsigned builtin=ink_sample(c,false,'A'),han=ink_sample(c,false,0x9605);
    settings_select(PREF_FONT);
    detail_preview(c,27);
    assert(fonts_count()==11 && !strcmp(fonts_item(2),"B-中文"));
    touch(210,771);
    assert(!fonts_same() && fonts_selected(FONT_SYSTEM)==1 && fonts_selected(FONT_READER)==0);
    detail_preview(c,28);
    unsigned latin=ink_sample(c,false,'A');
    assert(latin!=builtin && ink_sample(c,true,'A')==builtin && ink_sample(c,false,0x9605)==han);
    scope_t system=reader_scope(c);
    assert(system.head==original.head && system.foot==original.foot && system.chapter==original.chapter);
    assert(system.tools!=original.tools);
    assert(font_page_end(c)==initial_end);
    touch(170,716);
    touch(210,771);
    touch(483,716);
    assert(fonts_same() && pins==1 && ink_sample(c,true,'A')==latin);
    scope_t both=reader_scope(c);
    assert(both.head!=original.head && both.foot!=original.foot && both.chapter!=original.chapter);
    assert(both.tools==system.tools);
    ui_scale_apply(UI_SCALE_COUNT-1);
    scope_t large=reader_scope(c);
    assert(large.head==both.head && large.foot==both.foot && large.tools!=both.tools);
    ui_scale_apply(UI_SCALE_STANDARD);
    assert(font_page_end(c)!=initial_end);
    assert(fonts_choose(FONT_READER,3,false)==FONT_BAD && fonts_same());
    fail=true;
    assert(fonts_choose(FONT_READER,2,false)==FONT_SAVE_ERROR && fonts_same());
    fail=false;
    assert(fonts_choose(FONT_READER,2,false)==FONT_OK && !fonts_same());
    test_index();
    assert(ink_sample(c,true,'A')==builtin && ink_sample(c,false,'A')==latin);
    assert(fonts_set_weight(11) && !fonts_set_weight(33));
    unsigned thick=ink_sample(c,true,'A');
    assert(thick!=builtin && ink_sample(c,false,'A')==latin);
    reader_face_t snapshot;
    fonts_snapshot(&snapshot);
    fonts_end_frame();
    fonts_init();
    fonts_scan();
    assert(fonts_selected(FONT_SYSTEM)==1 && fonts_selected(FONT_READER)==2 && fonts_weight()==11);
    assert(ink_sample(c,true,'A')==thick);
    assert(fonts_set_weight(-9) && ink_sample(c,true,'A')!=thick);
    assert(fonts_restore(&snapshot)==FONT_OK && fonts_weight()==11);
    strcpy(snapshot.path,"card/fonts/../bad.ttf");
    assert(fonts_restore(&snapshot)==FONT_BAD);
    card_present=false;
    assert(fonts_poll() && !pins && fonts_missing(FONT_READER) && ink_sample(c,false,'A')==builtin);
    card_present=true;
    assert(fonts_poll() && pins==2 && ink_sample(c,false,'A')==latin);
    ++revision;
    assert(fonts_poll() && !fonts_poll() && fonts_count()==11);
    fonts_end_frame();
    assert(!rename("card/fonts/A-Lato.TTF","card/fonts/.old"));
    ++revision;
    assert(fonts_poll() && fonts_missing(FONT_SYSTEM) && !fonts_missing(FONT_READER));
    assert(!rename("card/fonts/.old","card/fonts/A-Lato.TTF"));
    ++revision;
    assert(fonts_poll() && !fonts_missing(FONT_SYSTEM) && fonts_count()==11);
    assert(ink_sample(c,false,'A')==latin);
    touch(542,1044);
    detail_preview(c,29);
    touch(530,602);
    detail_preview(c,30);
    touch(490,725);
    assert(fonts_same() && fonts_selected(FONT_READER)==10);
    for (unsigned i=3;i<UI_SCALE_COUNT;i++) { touch(578,245); assert(scale==i); }
    ui_scale_apply(scale);
    detail_preview(c,31);
    assert(ui_scale_prepare(12) && ui_scale_percent_at(12)==200 && !ui_scale_prepare(13));
    assert(ink_sample(c,true,'A')==thick && font_page_end(c)==initial_end);
    touch(578,245); assert(scale==UI_SCALE_COUNT-1);
    for (int i=UI_SCALE_COUNT-2;i>=0;i--) { touch(330,245); assert(scale==(unsigned)i); }
    touch(330,245); assert(scale==0 && ui_zoom()==90);
    touch(578,245); assert(ui_zoom()==95);
    settings_detail_touch((point_t){379,245},(point_t){390,245});
    assert(ui_zoom()==95);
    touch(454,245);
    assert(scale==UI_SCALE_STANDARD && ui_zoom()==100);
    ui_scale_apply(scale);
    touch(56,112);
    fonts_scan();
    mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
    reader_fonts_draw(c,0,false,false); preview(c,32);
    reader_fonts_draw(c,0,false,true); preview(c,33);
    assert(fonts_choose(FONT_SYSTEM,0,true)==FONT_OK && fonts_set_weight(0));
    fonts_release();
    assert(!pins);
    puts("PASS system and reading fonts: TTF scan, pixels, fallback, sync, reboot, hot swap and rollback");
}
static void wifi_touch(int x,int y) {
    assert(wifi_screen_tap((point_t){x,y},(point_t){x,y}));
}
static void wifi_preview(mogo_canvas_t *c,int index) {
    mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
    home_status_draw(c,native_status_sample());
    home_nav_draw(c,3);
    wifi_screen_draw(c,false);
    preview(c,index);
}
static unsigned network_message(mogo_canvas_t *c,bool english,int error,int join,bool linked,bool ready) {
    wifi_state=(wlan_snapshot_t){.enabled=true,.connected=linked,.ready=ready,.error=error,.join_error=join};
    networks[0].connected=linked;
    networks[0].ready=ready;
    mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
    wifi_screen_draw(c,english);
    return region_hash(c,64,304,419,39);
}
static void test_connections(mogo_canvas_t *c) {
    ui_scale_apply(UI_SCALE_STANDARD);
    native_open(N_WIFI);
    wifi_screen_open();
    assert(scans==1);
    for (int en=0;en<2;++en) {
        unsigned messages[]={
            network_message(c,en,-1,-1,false,false),
            network_message(c,en,-1,0,true,true),
            network_message(c,en,-RT_EBUSY,0,false,false),
            network_message(c,en,-RT_ETIMEOUT,0,false,false),
            network_message(c,en,0,0,true,false),
            network_message(c,en,0,0,true,true)};
        for (int i=0;i<6;i++)
            for (int j=0;j<i;j++) assert(messages[i]!=messages[j]);
    }
    wifi_preview(c,53);
    wifi_touch(338,1023); assert(scans==2);
    wifi_touch(110,650); assert(joins==1);
    wifi_touch(110,560); assert(page==N_PASSWORD);
    wifi_password_open();
    mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
    wifi_password_draw(c,false);
    preview(c,54);
    assert(ui_keyboard_layout_id());
    touch_scope_t secure={0};
    wifi_password_scope(&secure);
    assert(!secure.password_visible && secure.layout && secure.keys_top==PREF_KEYS_Y);
    assert(!ui_keyboard_hint_press(54,secure.keys_top+211,secure.keys_top));
    wifi_password_tap((point_t){540,241},(point_t){540,241});
    wifi_password_scope(&secure);
    assert(secure.password_visible && !ui_keyboard_hint_press(54,secure.keys_top+211,secure.keys_top));
    wifi_password_tap((point_t){540,241},(point_t){540,241});
    wifi_password_scope(&secure);
    assert(!secure.password_visible);
    wifi_password_tap((point_t){90,460},(point_t){90,460});
    assert(page==N_WIFI);
    wifi_password_close();
    assert(!ui_keyboard_layout_id());
    wifi_touch(490,398); wifi_preview(c,55);
    wifi_touch(120,490); wifi_preview(c,56);
    wifi_touch(150,570); wifi_preview(c,57);
    wifi_touch(500,630); assert(!forgot);
    wifi_touch(150,570);
    assert(wifi_screen_tap((point_t){327,630},(point_t){355,630}) && !forgot);
    wifi_touch(120,630); assert(forgot==1);
    native_open(N_SETTINGS);
    settings_select(PREF_BT); assert(bluetooth && page==N_PREF_DETAIL);
    detail_preview(c,58);
    touch(580,182); assert(!bluetooth);
    touch(580,182); assert(bluetooth);
    touch(580,407); assert(remote.scanning);
    detail_preview(c,59);
    touch(220,470); assert(remote.connected);
    detail_preview(c,60);
    touch(200,490); detail_preview(c,61);
    touch(180,540); touch(490,576); assert(remote.connected && forgot==1);
    touch(58,110); touch(180,650); detail_preview(c,62);
    touch(553,318); detail_preview(c,63);
    next_key=0x44; assert(bluetooth_poll()==BT_NONE);
    touch(160,391); detail_preview(c,64);
    touch(120,350); touch(58,110); touch(58,110);
    assert(page==N_SETTINGS && bindings_size);
    next_key=0x44; assert(bluetooth_poll()==BT_NEXT);
    next_key=0x50; assert(bluetooth_poll()==BT_NEXT);
    settings_select(PREF_BT);
    detail_preview(c,65);
    touch(130,480); touch(200,550); touch(180,570);
    assert(!remote.connected && forgot==2);
    touch(58,110); assert(page==N_SETTINGS);
    settings_select(PREF_TIME);
    detail_preview(c,66);
    touch(200,525); assert(!clock_settings.automatic);
    touch(200,440); detail_preview(c,67);
    for (int i=0;i<4;i++) {
        touch(100+i*153,240);
        touch(122,340+7*80); assert(city_id==8*i+7);
        touch(200,440);
    }
    touch(100,240); touch(90,340); assert(!city_id);
    touch(200,440); touch(360,1000); detail_preview(c,68);
    touch(370,665); touch(480,885); assert(city_id==ZONE_CUSTOM && clock_settings.timezone_minutes==495);
    touch(200,440); touch(360,1000); touch(480,452);
    for (int i=0;i<20;i++) touch(571,555);
    touch(480,885); assert(clock_settings.timezone_minutes==-720);
    touch(200,440); touch(100,340);
    touch(200,610); touch(200,610); assert(requests==1 && sync_result==SYNC_BUSY && !clock_settings.automatic);
    detail_preview(c,69);
    sync_result=SYNC_DONE;
    assert(settings_detail_changed());
    detail_preview(c,70);
    connected=false;
    touch(200,610); assert(requests==2 && sync_result==SYNC_OFFLINE);
    connected=true;
    touch(200,916); assert(!clock_settings.hour24);
    touch(200,916); assert(clock_settings.hour24);
    touch(200,700); detail_preview(c,71);
    touch(574,355); touch(340,716); assert(now.tm_min==28);
    touch(40,120); assert(page==N_SETTINGS);
    int64_t utc=0;
    assert(device_zone_minutes(16,1704067200)==-300 && device_zone_minutes(16,1719792000)==-240);
    assert(!device_zone_to_utc(16,1710037800,&utc));
    assert(device_zone_to_utc(16,1730597400,&utc) && utc==1730611800);
    assert(device_zone_minutes(7,1719792000)==330);
    ui_scale_apply(scale);
    puts("PASS Wi-Fi saved networks and password, BLE pairing, learn and forget, 32 cities, DST and single time sync");
}

void test_settings(mogo_canvas_t *c) {
    settings_init();
    /* Connect starts with four rows. Connect uses the next two slots
     * for a single profile card, Personal extends down by two more rows. */
    static const int centers[]={325,403,481,627,705,783,861};
    static const int counts[PREF_TABS]={4,5,7,5};
    const pref_action_t actions[]={PREF_WIFI,PREF_BT,PREF_TIME,PREF_TTS,PREF_FONT,PREF_FULL,PREF_RIPPLE,PREF_LOCK_WAIT,
        PREF_SLEEP,PREF_SHELF,PREF_WALL,PREF_SIGNATURE,PREF_GESTURES,PREF_PAPER,PREF_GRID,PREF_QUICK,
        PREF_LANGUAGE,PREF_GUIDE,PREF_UPGRADE,PREF_USAGE,PREF_LOG};
    assert(sizeof actions/sizeof *actions==PREF_COUNT-PREF_WIFI);
    int next=PREF_WIFI;
    for (int tab=0;tab<PREF_TABS;tab++) {
        for (int i=0;i<counts[tab];i++,next++) {
            int cy=!tab && i==3?559:centers[i];
            assert((int)actions[next-PREF_WIFI]==next);
            assert((int)pref_hit(tab,36,cy-39)==next && (int)pref_hit(tab,647,cy+38)==next);
            assert(!pref_hit(tab,35,cy) && !pref_hit(tab,648,cy));
        }
        assert(!pref_hit(tab,120,285) && !pref_hit(tab,120,tab?520:598) && !pref_hit(tab,120,tab?587:665));
        assert(!pref_hit(tab,120,tab==2?900:tab?744:822));
    }
    assert(next==PREF_COUNT && pref_hit(0,36,666)==PREF_PROFILE && pref_hit(0,647,821)==PREF_PROFILE);
    assert(pref_swipe(0,42,300,320,320)==3 && pref_swipe(3,320,600,100,600)==0);
    assert(pref_swipe(1,0,1096,300,1100)<0 && pref_swipe(2,0,300,125,500)<0);
    for (int lang=0;lang<2;lang++) {
        en=lang;
        scale=en?4:2; ui_scale_apply(scale);
        mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
        home_status_draw(c,native_status_sample());
        pref_title(c,en);
        home_nav_draw(c,3);
        for (int i=0;i<4;i++) {
            assert((int)pref_hit(0,36+i*153,164)==PREF_TAB+i);
            int dot=292;
            for (int j=0;j<4;j++) {
                int width=j==i?34:10;
                assert((int)pref_hit(i,dot+width/2,1080)==PREF_TAB+j);
                dot+=width+12;
            }
            assert(!pref_hit(i,300,1096));
            /* Compare the clean-canvas switch with the general painter on
             * exactly the same previous tab, including header and nav. */
            mogo_canvas_t ref=*c;
            ref.bits=malloc(MOGO_PIXELS/2);
            assert(ref.bits);
            memcpy(ref.bits,c->bits,MOGO_PIXELS/2);
            ref.dirty=(mogo_rect_t){300,180,1,1};
            settings_body(&ref,i,en,en?"Acrylic":"亚克力书架");
            c->dirty=(mogo_rect_t){0};
            settings_body(c,i,en,en?"Acrylic":"亚克力书架");
            assert(!memcmp(ref.bits,c->bits,MOGO_PIXELS/2));
            assert(ref.dirty.x==c->dirty.x && ref.dirty.y==c->dirty.y &&
                   ref.dirty.w==c->dirty.w && ref.dirty.h==c->dirty.h);
            free(ref.bits);
            assert(!settings_body_changed(i));
            assert(c->dirty.w && c->dirty.y>=160 && c->dirty.y+c->dirty.h<=1112);
            assert(mogo_gray(c,304+22*i,1080)==0);
            /* Check the actual GRAY4 badge edges independently of hit testing. */
            for (int row=0;row<counts[i];row++) {
                int cy=!i && row==3?559:centers[row];
                assert(mogo_gray(c,81,cy-24)==15 && mogo_gray(c,81,cy-23)==12);
                assert(mogo_gray(c,81,cy+22)==12 && mogo_gray(c,81,cy+23)==15);
                assert(mogo_gray(c,57,cy)==15 && mogo_gray(c,58,cy)==12);
                assert(mogo_gray(c,103,cy)==12 && mogo_gray(c,104,cy)==15);
            }
            preview(c,i);
        }
        const pref_action_t details[]={PREF_PROFILE,PREF_TIME,PREF_FONT,PREF_LOCK_WAIT,PREF_SLEEP,
            PREF_SIGNATURE,PREF_PAPER,PREF_LANGUAGE,PREF_GUIDE};
        for (unsigned i=0;i<sizeof details/sizeof *details;i++) {
            settings_select(details[i]);
            assert(page==N_PREF_DETAIL);
            detail_preview(c,6+i);
            if (details[i]==PREF_SLEEP) {
                touch(100,520); touch(350,610);
                assert(sleep_index==STANDBY_30);
                detail_preview(c,83);
                mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
                home_status_draw(c,native_status_sample());
                pref_title(c,en);
                settings_body(c,1,en,NULL);
                home_nav_draw(c,3);
                preview(c,84);
                touch(100,400);
            }
            if (details[i]==PREF_PROFILE) {
                touch(200,435); detail_preview(c,47); touch(58,114);
                touch(200,521); detail_preview(c,48); touch(58,114);
            }
            touch(48,80);
            assert(page==N_SETTINGS && !ui_keyboard_layout_id());
        }
        connected=false;
        settings_select(PREF_GUIDE);
        touch(480,1070); detail_preview(c,15);
        touch(480,1070); assert(page==N_WIFI);
        native_open(N_PREF_DETAIL);
        touch(140,1070); detail_preview(c,16);
        touch(342,1166); detail_preview(c,17);
        touch(480,1070); assert(page==N_SETTINGS && preset==-1);
        connected=true;
    }
    en=false;
    const pref_action_t links[]={PREF_WIFI,PREF_SHELF,PREF_WALL,PREF_QUICK,PREF_UPGRADE,PREF_USAGE,PREF_LOG};
    const native_page_t targets[]={N_WIFI,N_SHELF_STYLE,N_WALLPAPER,N_QUICK,N_UPGRADE,N_USAGE,N_LOG_VIEW};
    for (unsigned i=0;i<sizeof links/sizeof *links;i++) {
        settings_select(links[i]);
        assert(page==targets[i]);
        native_open(N_SETTINGS);
    }
    shelf_settings_t shelf={.style=SH_ACRYLIC,.progress=3};
    assert(pref_shelf_hit(340,900)<0 && pref_shelf_hit(36,540)<0);
    assert(pref_shelf_change(&shelf,pref_shelf_hit(80,520)) && shelf.titles==1 && shelf.style==SH_ACRYLIC);
    assert(pref_shelf_change(&shelf,pref_shelf_hit(600,811)) && shelf.progress==1);
    assert(pref_shelf_change(&shelf,pref_shelf_hit(610,899)) && shelf.style==SH_NOTEPAD);
    assert(pref_shelf_change(&shelf,pref_shelf_hit(80,344)) && shelf.style==SH_RAIL);
    mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
    home_status_draw(c,native_status_sample());
    home_nav_draw(c,3);
    pref_shelf_draw(c,false,shelf);
    preview(c,4);
    const char *names[]={"Wi-Fi","蓝牙","全刷","前光","自动旋转","清理内存","锁屏","截屏"};
    mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
    home_status_draw(c,native_status_sample());
    home_nav_draw(c,3);
    pref_quick_draw(c,false,names,7,8);
    assert(pref_quick_hit(475,244,8)==0 && pref_quick_hit(476,244,8)==1 && pref_quick_hit(556,244,8)==2);
    assert(pref_quick_hit(95,804,8)<0 && pref_quick_hit(240,976,8)==24);
    preview(c,5);
    mogo_fill(c,(mogo_rect_t){0,70,684,1042},15);
    pref_wifi_t wifi={.enabled=true,.current="mogo",.total=3,.known=1,.count=3,
        .rows={{"mogo",true,true,true},{"Reading room",false,false,true},{"Guest",false,false,false}}};
    pref_wifi(c,false,&wifi);
    assert(pref_wifi_hit(575,175)==WIFI_POWER && pref_wifi_hit(120,1023)==WIFI_SCAN);
    assert(pref_wifi_hit(128,404)==WIFI_NEAR && pref_wifi_hit(489,404)==WIFI_SAVED);
    assert(pref_wifi_hit(40,442)==0 && pref_wifi_hit(640,957)==5 && pref_wifi_hit(600,970)<0);
    assert(pref_wifi_hit(56,1010)==WIFI_PREV && pref_wifi_hit(612,1010)==WIFI_NEXT);
    preview(c,19);
    system_preview(c,PREF_UPGRADE);
    upgrade_draw(c,&(epd_ota_snapshot_t){0},NULL,"0.1.1-alpha.9","2026-12-27",false,true,UPGRADE_VIEW_MAIN,false);
    preview(c,20);
    system_preview(c,PREF_LOG);
    log_view_draw(c,&(device_log_status_t){.ready=true},false,false,false,NULL);
    preview(c,21);
    system_preview(c,PREF_USAGE);
    power_view_t energy={.level=86,.count=24,.zone_minutes=480};
    for (unsigned i=0;i<24;i++) {
        energy.period[i].start=1797868800u-(24-i)*3600;
        energy.period[i].end=energy.period[i].start+3600;
        energy.period[i].first=energy.period[i].last=-1;
    }
    ui_power_usage_draw(c,&energy,23,false,false);
    preview(c,22);
    system_preview(c,PREF_WALL);
    wallpaper_picker((painter_t){c,glyph},home_wallpaper_settings(),false,false,clock_preview);
    preview(c,23);
    settings_select(PREF_GRID); detail_preview(c,24);
    assert(page==N_PREF_DETAIL);
    touch(452,412); touch(608,516); touch(318,620); touch(588,724); touch(618,902);
    assert(widgets.choice[PREF_WIDGET_BORDER]==1 && widgets.choice[PREF_WIDGET_READING]==2);
    assert(widgets.choice[PREF_WIDGET_CHART]==0 && widgets.choice[PREF_WIDGET_RECENT]==1 && widgets.choice[PREF_WIDGET_STREAK]==1);
    touch(208,230); assert(page==N_HOME_VIEW);
    native_open(N_SETTINGS);
    components_supported=true;
    settings_select(PREF_GRID);
    assert(page==N_HOME_VIEW);
    components_supported=false;
    native_open(N_SETTINGS);
    settings_select(PREF_FONT); detail_preview(c,18);
    touch(578,240); assert(scale==5 && page==N_PREF_DETAIL);
    touch(40,110);
    settings_select(PREF_LOCK_WAIT); touch(100,379); assert(timeout==2 && page==N_PREF_DETAIL);
    touch(100,466); assert(timeout==3);
    touch(100,548); assert(timeout==5);
    touch(100,641); assert(timeout==5);
    touch(40,110); assert(page==N_SETTINGS);
    assert(!strcmp(pref_label(PREF_LOCK_WAIT,false),"自动锁屏"));
    assert(!strcmp(pref_label(PREF_SLEEP,false),"待机方式"));
    settings_select(PREF_SLEEP);
    touch(100,722); touch(350,610); assert(sleep_index==STANDBY_SLEEP);
    touch(100,300); assert(sleep_index==STANDBY_OFF && page==N_PREF_DETAIL);
    touch(100,520); assert(sleep_index==STANDBY_10);
    settings_detail_touch((point_t){245,612},(point_t){255,612});
    assert(sleep_index==STANDBY_10);
    touch(350,610); assert(sleep_index==STANDBY_30);
    touch(540,610); assert(sleep_index==STANDBY_60);
    touch(100,520); assert(sleep_index==STANDBY_60);
    touch(40,110); assert(page==N_SETTINGS);
    settings_select(PREF_SLEEP); assert(sleep_index==STANDBY_60);
    touch(100,610); assert(sleep_index==STANDBY_10);
    touch(100,400); assert(sleep_index==STANDBY_SLEEP);
    touch(540,610); assert(sleep_index==STANDBY_SLEEP && timeout==5);
    touch(40,110); assert(page==N_SETTINGS);
    test_connections(c);
    fail=true; settings_select(PREF_FULL); assert(errors==1 && !home_full_refresh());
    fail=false; settings_select(PREF_FULL); assert(home_full_refresh());
    assert(settings_home_ripple());
    settings_select(PREF_RIPPLE); settings_init();
    assert(!settings_home_ripple() && home_full_refresh());
    fail=true; settings_select(PREF_RIPPLE); assert(!settings_home_ripple());
    fail=false; settings_select(PREF_RIPPLE); assert(settings_home_ripple());
    /* Gesture controls: default enabled + standard 36 px, toggle, width presets, failure rollback, back. */
    assert(settings_gestures() && settings_gesture_width()==1 && settings_gesture_edge_px()==36);
    settings_select(PREF_GESTURES);
    assert(page==N_PREF_DETAIL);
    detail_preview(c,72);
    touch(200,270); assert(!settings_gestures() && settings_gesture_width()==1);
    touch(120,450); assert(!settings_gestures() && settings_gesture_width()==1); /* disabled ignores width tap */
    settings_init(); assert(!settings_gestures() && settings_gesture_width()==1);
    touch(200,270); assert(settings_gestures());
    touch(120,450); assert(settings_gesture_width()==0 && settings_gesture_edge_px()==24);
    touch(480,450); assert(settings_gesture_width()==2 && settings_gesture_edge_px()==52);
    detail_preview(c,73);
    fail=true; touch(300,450); assert(settings_gesture_width()==2 && errors==3);
    fail=false; touch(300,450); assert(settings_gesture_width()==1 && settings_gesture_edge_px()==36);
    assert(settings_detail_back() && page==N_SETTINGS);
    settings_select(PREF_PAPER); touch(236,520); assert(paper==PAPER_WHITE);
    touch(305,520); assert(paper==PAPER_GRID);
    touch(550,520); assert(paper==PAPER_DOTS);
    /* Custom image gallery controls in Settings -> Reading background. */
    assert(paper_bg_open && !paper_bg_show_all && paper_bg_page==0);
    c->dirty=(mogo_rect_t){0};
    paper_ready=1;
    assert(settings_paper_step(c) && !settings_paper_step(c));
    assert(c->dirty.x==274 && c->dirty.y==714 && c->dirty.w==136 && c->dirty.h==242);
    touch(350,630); assert(paper_bg_show_all); /* scope toggle */
    touch(620,630); assert(paper_bg_page==1);  /* next page */
    touch(120,820); assert(!strcmp(paper_bg_active,"paper4.png")); /* select slot 0 on page 2 */
    touch(480,630); assert(paper_bg_page==0);  /* prev page */
    touch(530,362); detail_preview(c,25);      /* full-screen preview */
    paper_ready=0;
    assert(!settings_paper_step(c) && paper_ready==0);
    paper_ready=-1;
    touch(40,120); assert(page==N_PREF_DETAIL && paper_bg_open);
    touch(305,520); assert(paper==PAPER_GRID && !paper_bg_active[0]); /* built-in clears custom */
    detail_preview(c,26);
    settings_detail_draw(c,false); touch(40,120); assert(page==N_SETTINGS && !paper_bg_open);
    settings_select(PREF_PROFILE); touch(200,435); assert(ui_keyboard_layout_id());
    touch(590,115); assert(!ui_keyboard_layout_id() && !strcmp((char *)profile,"mogo"));
    touch(200,435);
    touch(560,284); touch(50,PREF_KEYS_Y+460); touch(50,PREF_KEYS_Y+190);
    touch(590,115); assert(!strcmp((char *)profile,"mog1o"));
    touch(200,435); touch(610,PREF_KEYS_Y+360); touch(590,115);
    assert(ui_keyboard_layout_id() && !strcmp((char *)profile,"mog1o") && errors==4);
    touch(58,114);
    char mixed[64]="汉字🙂";
    ui_text_edit_t field;
    ui_text_edit_init(&field,mixed,sizeof mixed);
    assert(pref_edit_tap(&field,560,284) && field.cursor==6);
    assert(pref_edit_tap(&field,53,284) && !field.cursor);
    assert(pref_edit_tap(&field,616,284) && field.cursor==3);
    touch(200,521); touch(200,399);
    assert(avatar_version==2 && stored>PREF_AVATAR_BYTES && image[4]==0x11 && image[4+PREF_AVATAR_BYTES-1]==0x55);
    settings_init();
    touch(200,521); detail_preview(c,49);
    unsigned checked=region_hash(c,592,385,28,28);
    settings_detail_touch((point_t){225,730},(point_t){225,350});
    detail_preview(c,50);
    assert(checked!=region_hash(c,592,385,28,28));
    touch(200,489); assert(chosen_photo==0);
    touch(200,399); assert(chosen_photo==7);
    avatar_version=1; stored=PREF_AVATAR_BYTES;
    memset(image,0x77,stored); settings_init();
    detail_preview(c,51); assert(mogo_gray(c,342,263)==7);
    photo_count=0; touch(200,521); detail_preview(c,52);
    touch(200,247); assert(stored==1);
    touch(40,120);
    settings_select(PREF_LANGUAGE);
    touch(200,540); assert(!en); touch(40,75); assert(!en && page==N_SETTINGS);
    settings_select(PREF_LANGUAGE); touch(200,540); touch(320,1070); assert(en && page==N_SETTINGS);
    settings_body(c,3,en,"Acrylic");
    settings_select(PREF_GUIDE); settings_detail_draw(c,true);
    touch(480,1070); settings_detail_draw(c,en);
    touch(480,1070);
    unsigned old_scale=scale;
    touch(578,390); assert(scale==old_scale);
    touch(342,1166); touch(100,813);
    fail=true; touch(400,1070);
    assert(page==N_PREF_DETAIL && preset<0 && errors==5);
    fail=false; touch(400,1070); assert(page==N_SETTINGS && preset==3);
    /* First-boot OOBE uses the same 4-step guide, blocks backing out on step 1, and enters Home on finish. */
    oobe_done=0; preset=-1; en=false; connected=false;
    settings_start_oobe(); assert(page==N_PREF_DETAIL);
    settings_detail_draw(c,false);
    assert(!settings_detail_back() && page==N_PREF_DETAIL);
    touch(48,80); assert(page==N_PREF_DETAIL);
    touch(480,1070); /* -> SETUP_WIFI */
    touch(480,1070); assert(page==N_WIFI);
    native_open(N_PREF_DETAIL);
    touch(140,1070); /* skip Wi-Fi -> SETUP_FONT */
    card_present=false;
    touch(480,1070);
    assert(page==N_PREF_DETAIL && !oobe_done);
    card_present=true;
    touch(480,1070); /* existing file works offline */
    assert(fonts_same() && fonts_source(FONT_SYSTEM) && fonts_source(FONT_READER));
    detail_preview(c,80);
    pref_setup_t half={.step=SETUP_FONT,.downloading=true,.progress=48,.notice="下载源 1   /   3594 KiB"};
    mogo_fill(c,(mogo_rect_t){0,0,684,1216},15);
    pref_setup(c,&half,true,true);
    preview(c,82);
    assert(!mogo_gray(c,210,817) && mogo_gray(c,420,817)==15);
    c->dirty=(mogo_rect_t){0};
    half.progress=88;
    pref_setup_meter(c,&half);
    assert(c->dirty.y>=790 && c->dirty.y+c->dirty.h<=1012 && !mogo_gray(c,420,817));
    touch(480,1070); /* -> SETUP_HOME */
    fail=true; touch(400,1070); assert(page==N_PREF_DETAIL && oobe_done==0);
    fail=false; touch(400,1070); assert(page==N_HOME_VIEW && oobe_done==1);
    connected=true;
    settings_init(); assert(settings_shot_key()==3 && home_full_refresh());
    home_identity(NULL,NULL,false);
    assert(fonts_choose(FONT_SYSTEM,0,true)==FONT_OK);
    fonts_release();
    clock_settings.automatic=true;
    test_font_download(get_from_setup);
    detail_preview(c,81);
    fonts_init();
    assert(fonts_recommended()==FONT_OK && fonts_same() && fonts_source(FONT_SYSTEM));
    ui_scale_apply(UI_SCALE_STANDARD);
    assert(ink_sample(c,true,0x9605)==ink_sample(c,false,0x9605));
    assert(fonts_choose(FONT_SYSTEM,0,true)==FONT_OK);
    fonts_release();
    /* Glyph/weight tests compare against the built-in font byte for byte. */
    if (getenv("MOGO_FONT_FIXTURE")) assert(!rename("card/fonts/source","card/fonts/" RECOMMENDED_FONT));
    test_fonts(c);
    puts("PASS settings: four tabs, gestures, hit bounds, partial GRAY4 frames, profile, time and preference actions");
}
