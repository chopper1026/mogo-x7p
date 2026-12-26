// SPDX-License-Identifier: GPL-3.0-only
#include "app/theme_screen.h"
#include "display/theme_draw.h"
/* Optional host fixture: one 684 x 200 GRAY8 header followed by four
 * 684 x 104 GRAY8 banners. Use the production tone curve and 4-bit dither. */
static uint8_t sample_header[68400],sample_nav[4*THEME_BANNER_BYTES];
static bool samples_loaded;
static void load_samples(void) {
    const char *path=getenv("MOGO_THEME_SAMPLES");
    if (!path) return;
    FILE *f=fopen(path,"rb");
    static uint8_t gray[684*200];
    assert(f && fread(gray,1,sizeof gray,f)==sizeof gray);
    theme_pack_gray8(gray,684,200,sample_header);
    for (int i=0;i<4;i++) {
        assert(fread(gray,1,684*104,f)==684*104);
        theme_pack_gray8(gray,684,104,sample_nav+i*THEME_BANNER_BYTES);
    }
    assert(fgetc(f)==EOF && !fclose(f));
    samples_loaded=true;
}
static void themed_tab(unsigned tab,int spine) {
    static const char *names[]={"theme_home","theme_books","theme_files","theme_settings"};
    static const int bottom[]={168,176,200,160};
    static uint8_t header[684*200/2],banner[684*104/2];
    for (int y=0;y<200;y++) for (int x=0;x<684;x+=2) {
        int level=y<24+abs(x-435)/5?14:y<56+abs(x-190)/5?12:9;
        header[(y*684+x)/2]=level*17;
        if (y<104) banner[(y*684+x)/2]=(y<32+abs(x-160)/7?15:12)*17;
    }
    home_status_draw(&c,(home_status_t){.face={.valid=true,.hour=13,.minute=35,.charge={.percent=85}},.wifi=true});
    int mid=mogo_gray(&c,216,480);
    if (samples_loaded) {
        memcpy(header,sample_header,sizeof header);
        memcpy(banner,sample_nav,sizeof banner);
    }
    /* Compare all packed bytes and damage against the uncached compositor,
     * including both nibble parities and white-to-ink changes. */
    header_cache_t cache={0};
    mogo_canvas_t ref=c,probe=c;
    ref.bits=mogo_alloc(MOGO_PIXELS/2);
    probe.bits=mogo_alloc(MOGO_PIXELS/2);
    assert(ref.bits && probe.bits);
    for (unsigned pass=0;pass<8;pass++) {
        memcpy(ref.bits,c.bits,MOGO_PIXELS/2);
        ref.dirty=(mogo_rect_t){4,8,6,12};
        for (int y=0;y<8;y++) mogo_pixel(&ref,679,y,pass==1?14:1);
        if (pass==2) mogo_pixel(&ref,679,7,15);
        if (pass==4) header[0]^=255; /* new content at the same address */
        if (pass==7) mogo_host_available=2u*1024*1024;
        int pos=pass>=5 && !tab?spine+15:spine;
        memcpy(probe.bits,ref.bits,MOGO_PIXELS/2);
        probe.dirty=ref.dirty;
        theme_header(&ref,header,bottom[tab],tab==0,pos);
        header_result_t result=theme_header_cached(&cache,tab,1+(pass>=4),&probe,header,bottom[tab],pos);
        bool hit=pass==1 || (pass==5 && tab) || pass==6;
        assert(result==(pass==7?HEADER_BYPASS:hit?HEADER_HIT:(pass==2 || pass==3)?HEADER_PATCH:HEADER_MISS));
        assert(!memcmp(probe.bits,ref.bits,MOGO_PIXELS/2));
        assert(!memcmp(&probe.dirty,&ref.dirty,sizeof ref.dirty));
    }
    assert(!cache.slot[tab]);
    header[0]^=255;
    mogo_host_available=SIZE_MAX;
    /* Move a high-contrast mark across top, fade, avatar, spine and edges.
     * Repeat each new outline with different ink to check the patched mask. */
    int xy[][2]={{0,0},{1,77},{312,65},{615,114},{677,bottom[tab]-8},{343,130},{0,132}};
    for (unsigned i=0;i<sizeof xy/sizeof *xy;i++) for (int repeat=0;repeat<2;repeat++) {
        memcpy(ref.bits,c.bits,MOGO_PIXELS/2);
        ref.dirty=(mogo_rect_t){0};
        for (int y=0;y<8;y++) for (int x=0;x<7;x++)
            mogo_pixel(&ref,xy[i][0]+x,xy[i][1]+y,repeat?13:0);
        memcpy(probe.bits,ref.bits,MOGO_PIXELS/2);
        probe.dirty=ref.dirty;
        theme_header(&ref,header,bottom[tab],tab==0,spine);
        header_result_t result=theme_header_cached(&cache,tab,3,&probe,header,bottom[tab],spine);
        if (repeat) assert(result==HEADER_HIT);
        assert(!memcmp(probe.bits,ref.bits,MOGO_PIXELS/2));
        assert(!memcmp(&probe.dirty,&ref.dirty,sizeof ref.dirty));
    }
    theme_header_clear(&cache);
    mogo_free(ref.bits);
    mogo_free(probe.bits);
    theme_header(&c,header,bottom[tab],tab==0,spine);
    nav_art(&c,0,tab,banner);
    int top=mogo_gray(&c,6,10),base=mogo_gray(&c,160,1210);
    assert(samples_loaded || (top==14 && base==12));
    assert(mogo_gray(&c,216,480)==mid && !mogo_gray(&c,85+171*tab,UI_NAV_MARKER_TOP));
    shelf_preview(names[tab]);
    if (tab==3) {
        c.dirty=(mogo_rect_t){0};
        pref_draw(&c,&(pref_view_t){.tab=2});
        assert(c.dirty.y>=PREF_TOP && c.dirty.y+c.dirty.h<=UI_NAV_TOP &&
               mogo_gray(&c,6,10)==top && mogo_gray(&c,160,1210)==base);
    }
}
/* Frozen against the scalar compositor. Exercise the last four columns,
 * both nibble positions, the fade zone and a partial final band. */
static void cold_header_reference(void) {
    static uint8_t pixels[MOGO_PIXELS/2],art[684*200/2];
    memset(pixels,255,sizeof pixels);
    for (unsigned i=0;i<sizeof art;i++) art[i]=(uint8_t)(i*37u+13u);
    for (unsigned x=0;x<MOGO_WIDTH;x+=7)
        pixels[x*(MOGO_HEIGHT/2)+(x*13)%83]=(uint8_t)x;
    mogo_canvas_t probe={.bits=pixels};
    theme_header(&probe,art,165,false,0);
    assert(storage_crc32(pixels,sizeof pixels)==0x722b4641u);
}
static void test_theme_render(void) {
    cold_header_reference();
    static theme_screen_t s;
    static uint8_t art[684*200/2],thumbs[4*THEME_BANNER_BYTES];
    for (int y=0;y<200;y++) for (int x=0;x<684;x+=2) {
        unsigned gray=y<42+abs(x-175)/4?15:y<95+abs(x-495)/6?12:8;
        art[(y*684+x)/2]=gray*17;
    }
    for (int i=0;i<4;i++) for (int y=0;y<104;y++) for (int x=0;x<684;x+=2)
        thumbs[i*THEME_BANNER_BYTES+(y*684+x)/2]=(y<9+abs(x-120*i)/8?15:13-i)*17;
    load_samples();
    if (samples_loaded) {
        memcpy(art,sample_header,sizeof art);
        memcpy(thumbs,sample_nav,sizeof thumbs);
    }
    theme_layer_t *h=&s.service.header,*n=&s.service.menu;
    h->catalog.pack_count=2;
    h->catalog.packs[0]=(theme_bg_catalog_pack_t){.name="二十四节气",.code="solar_terms",.enabled=true,
        .description="传统水墨风，随节气日历自动切换",.total_count=24,.uploaded_count=24};
    h->catalog.packs[1]=(theme_bg_catalog_pack_t){.name="城市建筑",.code="city_view",.enabled=true,
        .rotation=THEME_BG_ROTATION_DAILY,.total_count=7,.uploaded_count=7};
    n->catalog.pack_count=1;
    n->catalog.packs[0]=(theme_bg_catalog_pack_t){.name="黑白淡墨",.code="mogo_nav_bar",.enabled=true,
        .rotation=THEME_BG_ROTATION_DAILY,.total_count=8,.uploaded_count=8};
    h->installed[0]=24; h->installed[1]=3; n->installed[0]=3;
    strcpy(h->choice.code,"solar_terms"); strcpy(n->choice.code,"mogo_nav_bar");
    strcpy(h->name,"立春"); strcpy(n->name,"雾渡");
    strcpy(h->active_key,"lichun"); strcpy(n->active_key,"item0");
    n->choice.mode=THEME_BG_MODE_FIXED;
    const char *names[]={"header","solar","city","nav","builtin","online","disabled","empty","busy","failure"};
    const char *cities[]={"时代广场","自由女神像","泰晤士河","金字塔","张家界","埃菲尔铁塔","陆家嘴"};
    const char *captions[]={"纽约-时代广场","纽约-自由女神像","伦敦-泰晤士河","埃及-金字塔","中国-张家界","巴黎-埃菲尔铁塔","上海-陆家嘴"};
    const char *ink[]={"雾渡","深海之歌","书与茶","屋脊上的猫","纸船","月面来信","浅水双影","林间"};
    for (int large=0;large<2;large++) for (int en=0;en<2;en++) for (int page=0;page<10;page++) {
        ui_scale_apply(large?UI_SCALE_COUNT-1:UI_SCALE_STANDARD);
        s.nav=page>=3 && page<=5;
        s.builtin=page==4;
        s.detail=page==1 || page==2 || page==4 || page==5 || page>=7;
        s.pack=page==2 || page>=7;
        s.pending=false;
        s.service.job=page==8?(theme_job_t *)(void *)&s:NULL;
        s.service.position=4;
        s.service.total=7;
        s.request=THEME_INSTALL;
        s.service.status=page==9?WX_FAILED:WX_IDLE;
        s.service.failure=THEME_HASH;
        h->choice.mode=page==6?THEME_BG_MODE_OFF:THEME_BG_MODE_AUTO;
        h->pixels=page==6?NULL:art;
        n->pixels=thumbs;
        h->installed[1]=page==7?0:3;
        s.gallery.count=page==1?24:page==5?8:page==7?0:7;
        s.gallery.thumbs=thumbs;
        for (int i=0;i<s.gallery.count;i++) {
            theme_bg_item_view_t *t=&s.gallery.items[i];
            *t=(theme_bg_item_view_t){0};
            if (page==1) {
                strcpy(t->key,theme_bg_term_at(i)->key);
                strcpy(t->name,theme_bg_term_at(i)->name);
            } else {
                snprintf(t->key,sizeof t->key,"item%d",i);
                strcpy(t->name,page==5?ink[i]:cities[i]);
                if (page!=5) strcpy(t->subtitle,captions[i]);
            }
            t->installed=page==1 || i<3;
        }
        theme_draw((painter_t){&c,glyph},&s,en);
        home_status_draw(&c,(home_status_t){.face={.valid=true,.hour=9,.minute=41,.charge={.percent=86}},.wifi=true});
        assert(mogo_gray(&c,36,1112)==13 && mogo_gray(&c,37,1160)<15);
        char name[96];
        snprintf(name,sizeof name,"theme_%s_%s_%d",names[page],en?"en":"zh",large);
        shelf_preview(name);
    }
    ui_scale_apply(UI_SCALE_STANDARD);
    box(((painter_t){&c,glyph}),0,0,684,1216,15);
    pref_title(&c,false);
    pref_draw(&c,&(pref_view_t){.tab=1});
    themed_tab(3,0);
    puts("PASS theme manager: ten states, two languages and standard/large font");
}
