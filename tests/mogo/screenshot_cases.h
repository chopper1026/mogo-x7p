// SPDX-License-Identifier: GPL-3.0-only
#include "quick.h"
#include "services/screenshot.h"
#include <fcntl.h>
static const char *race_path;
static bool close_failure,replace_card;
int storage_file_owned_open(const char *path,int flags,bool temporary) {
    assert(temporary && !(flags&O_TRUNC));
    if (strstr(path,"/.mogo-x7p/themes/")) assert(flags==O_WRONLY && strstr(path,".bin.part"));
    else assert(flags&O_EXCL);
    return open(path,flags,0600);
}
bool storage_file_owned_close(int fd) {
    assert(!close(fd));
    if (replace_card) session++;
    if (race_path) {
        FILE *file=fopen(race_path,"wb");
        assert(file && fputc(17,file)==17 && !fclose(file));
    }
    return !close_failure;
}
static uint32_t read_be(const uint8_t *p) {
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|(p[2]<<8)|p[3];
}
static void verify_png(const mogo_canvas_t *c,const char *path) {
    uint8_t chunk[4096],*packed=malloc(MOGO_PIXELS),*raw=malloc(MOGO_PIXELS);
    FILE *f=fopen(path,"rb");
    assert(f && packed && raw && fread(chunk,1,8,f)==8 && !memcmp(chunk,"\x89PNG\r\n\x1a\n",8));
    unsigned w=(c->rotation&1)?HEIGHT:WIDTH,h=(c->rotation&1)?WIDTH:HEIGHT,n=0;
    bool header=false;
    for (;;) {
        assert(fread(chunk,1,8,f)==8);
        unsigned len=read_be(chunk);
        assert(len<=4084 && fread(chunk+8,1,len+4,f)==len+4);
        assert(read_be(chunk+8+len)==mz_crc32(0,chunk+4,len+4));
        if (!header) {
            assert(!memcmp(chunk+4,"IHDR",4) && len==13 && read_be(chunk+8)==w && read_be(chunk+12)==h);
            assert(chunk[16]==4 && !read_be(chunk+17));
            header=true;
        } else if (!memcmp(chunk+4,"IDAT",4)) {
            assert(n+len<=MOGO_PIXELS);
            memcpy(packed+n,chunk+8,len);
            n+=len;
        } else {
            assert(!memcmp(chunk+4,"IEND",4) && !len && fgetc(f)==EOF);
            break;
        }
    }
    assert(!fclose(f));
    mz_ulong size=MOGO_PIXELS;
    assert(mz_uncompress(raw,&size,packed,n)==MZ_OK && size==(w/2+1)*h);
    for (unsigned y=0;y<h;y++) {
        uint8_t *row=raw+(w/2+1)*y;
        assert(row[0]==0);
        for (unsigned x=0;x<w;x++) assert((row[1+x/2]>>(x%2?0:4)&15)==mogo_gray(c,x,y));
    }
    free(packed); free(raw);
}
static void screenshot_regression(void) {
    assert(!mkdir("capture",0700) && !chdir("capture"));
    assert(!parked && !writing && !exporting);
    assert(quick_allowed(N_HOME_VIEW) && quick_allowed(N_SETTINGS) && !quick_allowed(N_PASSWORD) &&
           !quick_allowed(N_HOTSPOT) && !quick_allowed(N_WIFI_TRANSFER) && !quick_allowed(N_USB) &&
           !quick_allowed(N_TRANSFER) && !quick_allowed(N_LOCK) && !quick_allowed(N_RESET));
    assert(quick_pull((point_t){345,31},(point_t){345,103}));
    assert(!quick_pull((point_t){345,32},(point_t){345,130}));
    assert(!quick_pull((point_t){345,3},(point_t){447,99}));
    quick_status_t m={.layout=QUICK_DEFAULT,.frontlight=true,.mode_available=true,.wifi=true};
    assert(quick_layout_valid(&m.layout) && quick_height(&m)==404);
    assert(quick_hit(&m,(point_t){85,156})==Q_WIFI && quick_hit(&m,(point_t){256,156})==Q_BLUETOOTH);
    assert(quick_hit(&m,(point_t){428,156})==Q_REFRESH && quick_hit(&m,(point_t){598,156})==Q_LIGHT);
    assert(quick_hit(&m,(point_t){114,296})==Q_ROTATION && quick_hit(&m,(point_t){342,296})==Q_MEMORY);
    assert(quick_hit(&m,(point_t){570,296})==Q_LOCK && quick_hit(&m,(point_t){342,363})==Q_NONE);
    assert(quick_edit(&m.layout,7,50) && quick_hit(&m,(point_t){598,296})==Q_CAPTURE);
    assert(quick_edit(&m.layout,7,516) && quick_hit(&m,(point_t){428,296})==Q_CAPTURE);
    assert(quick_edit(&m.layout,6,50) && quick_layout_valid(&m.layout) && m.layout.count==7);
    m.layout.count=4; assert(quick_height(&m)==264);
    m.frontlight=false; assert(quick_hit(&m,(point_t){570,156})==Q_REFRESH);
    m.layout.order[0]=Q_LOCK; assert(!quick_layout_valid(&m.layout));
    m.layout=(quick_layout_t)QUICK_DEFAULT;
    m.frontlight=true;
    assert(quick_level(Q_BRIGHTNESS,0)==1 && quick_level(Q_BRIGHTNESS,650)==100);
    assert(quick_level(Q_TEMPERATURE,80)==0 && quick_level(Q_TEMPERATURE,243)==0 &&
           quick_level(Q_TEMPERATURE,244)==50 && quick_level(Q_TEMPERATURE,342)==50 &&
           quick_level(Q_TEMPERATURE,439)==50 && quick_level(Q_TEMPERATURE,440)==100 &&
           quick_level(Q_TEMPERATURE,610)==100);
    mogo_canvas_t c;
    uint8_t *bits=malloc(MOGO_PIXELS/2);
    assert(mogo_canvas_init(&c,bits,MOGO_PIXELS/2));
    c.dirty=(mogo_rect_t){0};
    uint32_t seed=178;
    for (int i=0;i<MOGO_PIXELS/2;i++) bits[i]=(seed=1664525u*seed+1013904223u)>>24;
    uint32_t hash=storage_crc32(bits,MOGO_PIXELS/2);
    assert(quick_show(&c,&m,NULL) && damage.h==404);
    m.expanded=true;
    assert(quick_show(&c,&m,NULL) && damage.h==620 && m.shown_height==620);
    assert(quick_hit(&m,(point_t){200,424})==Q_BRIGHTNESS && quick_hit(&m,(point_t){200,524})==Q_TEMPERATURE);
    assert(!quick_preview_slider(&m,Q_TEMPERATURE,342));
    assert(quick_update_slider(&c,&m,Q_BRIGHTNESS) && damage.h==80 && damage.y==384);
    assert(quick_update_slider(&c,&m,Q_TEMPERATURE) && damage.h==80 && damage.y==484);
    /* Verify C+ segmented temperature track pixels across all 3 stops & both locales. */
    mogo_canvas_t qtest;
    uint8_t *qbits=malloc(MOGO_PIXELS/2);
    assert(mogo_canvas_init(&qtest,qbits,MOGO_PIXELS/2));
    for (int lang=0;lang<2;lang++) {
        m.english=lang!=0;
        const uint8_t stops[3]={0,50,100};
        const int probe_x[3]={80,275,470};
        for (int s=0;s<3;s++) {
            m.temperature=stops[s];
            quick_draw(&qtest,&m);
            for (int seg=0;seg<3;seg++)
                assert(mogo_gray(&qtest,probe_x[seg],505)==(seg==s?15:12));
        }
    }
    m.english=false;
    m.temperature=0;
    free(qbits);
    m.expanded=false;
    assert(quick_show(&c,&m,NULL) && damage.h==620 && m.shown_height==404);
    assert(hash==storage_crc32(bits,MOGO_PIXELS/2) && quick_hide(&c,m.shown_height) && damage.h==404);
    assert(quick_show(&c,NULL,"Screenshot saved") && damage.y==24 && damage.w==424);
    assert(hash==storage_crc32(bits,MOGO_PIXELS/2) && quick_hide(&c,0));
    fail_display=true;
    assert(!quick_show(&c,NULL,"Failed") && hash==storage_crc32(bits,MOGO_PIXELS/2));
    fail_display=false;
    c.dirty=(mogo_rect_t){0};
    struct tm t;
    assert(system_time_get_local(&t));
#define SNAP "card/pictures/screenshot/screenshot_"
#define STAMP SNAP "20261221_121500"
    for (int i=0;i<4;i++) {
        c.rotation=i;
        assert(screenshot_save(&c,"card",&t));
        char path[128];
        snprintf(path,sizeof path,STAMP "%s.png",((const char *[]){"","_1","_2","_3"})[i]);
        verify_png(&c,path);
    }
    c.rotation=0;
    verify_png(&c,STAMP ".png");
    assert(!rename(STAMP "_3.png",SNAP "12345.png"));
    assert(!rename(STAMP "_2.png",SNAP "98765432.png"));
    assert(screenshot_save(&c,"card",NULL));
    verify_png(&c,SNAP "12346.png");
    writing=true; assert(!screenshot_save(&c,"card",&t)); writing=false;
    parked=true; assert(!screenshot_save(&c,"card",&t)); parked=false;
    export_in=6;
    assert(!screenshot_save(&c,"card",&t) && exporting && access(STAMP "_2.png",F_OK));
    exporting=false;
    assert(!access(STAMP "_2.png.tmp",F_OK));
    close_failure=true;
    assert(!screenshot_save(&c,"card",&t) && access(STAMP "_3.png",F_OK));
    close_failure=false;
    replace_card=true;
    assert(!screenshot_save(&c,"card",&t) && access(STAMP "_4.png",F_OK));
    replace_card=false;
    race_path=STAMP "_5.png";
    assert(!screenshot_save(&c,"card",&t));
    FILE *file=fopen(race_path,"rb");
    assert(file && fgetc(file)==17 && fgetc(file)==EOF && !fclose(file));
    race_path=NULL;
    assert(!access(STAMP "_4.png.tmp",F_OK) && access(STAMP "_5.png.tmp",F_OK));
    assert(hash==storage_crc32(bits,MOGO_PIXELS/2));
    free(bits);
    assert(!chdir(".."));
    puts("PASS screenshots: four rotations, PNG/CRC, clean overlays, name races and TF handoff");
#undef SNAP
#undef STAMP
}
