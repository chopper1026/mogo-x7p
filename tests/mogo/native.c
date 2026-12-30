// SPDX-License-Identifier: GPL-3.0-only
#include "mogo_native.h"
#include "font_library.h"
#include "font_source.h"
#include "app/reader_controls.h"
#include "app/ui_text.h"
#include "app/reader_input.h"
#include "app/reader_chrome.h"
#include "app/reader_annotations.h"
#include "app/reader_pattern.h"
#include "app/shelf.h"
#include "app/file_hub.h"
#include "app/file_manager.h"
#include "app/book_cover_auto.h"
#include "app/wallpaper_picker.h"
#include "app/book_ticket.h"
#include "app/book_lock_collage.h"
#include "app/settings_view.h"
#include "app/gallery_view.h"
static void shelf_preview(const char *name);
#include "app/lock_clock.h"
#include "app/lock_calendar.h"
#include "app/dashboard.h"
#include "app/typography.h"
#include "app/power_usage.h"
#include "app/power_dialog.h"
#include "mogo_memory.h"
#include "ui/mogo_nav.h"
#include "ui/ui_home_grid.h"
#include "ui_font_resource.h"
#include <assert.h>
#include "ui_scale.h"
#include "storage_file.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static system_font_header_t header;
static uint8_t font[SYSTEM_FONT_SLOT_BYTES];
const system_font_header_t *ui_font_resource(void) { return &header; }
const uint8_t *ui_font_resource_data(void) { return font; }

static uint8_t pixels[MOGO_PIXELS/2], window[MOGO_PIXELS/2];
static mogo_canvas_t c;
static void test_pack(void)
{
    assert(mogo_canvas_init(&c,pixels,sizeof pixels));
    mogo_rect_t r;
    for (int rot=0;rot<4;rot++) {
        c.rotation=rot;
        for (int y=0;y<HEIGHT;y++) for (int x=0;x<WIDTH;x++) {
            int a=x,b=y;
            assert(mogo_touch_map(rot,&a,&b));
            mogo_pixel(&c,a,b,(x+7*y+rot)&15);
            assert(mogo_gray(&c,a,b)==((x+7*y+rot)&15));
        }
        assert(!mogo_pack_gray4(&c,window,sizeof window-1,&r));
        assert(mogo_pack_gray4(&c,window,sizeof window,&r));
        assert(r.x==0 && r.y==0 && r.w==WIDTH && r.h==HEIGHT);
        for (int y=0;y<HEIGHT;y++) for (int x=0;x<WIDTH;x++) {
            int value=(window[(y*WIDTH+x)/2]>>((x&1)*4))&15;
            assert(value==((x+7*y+rot)&15));
        }
        assert(c.dirty.w==WIDTH);
        c.dirty=(mogo_rect_t){0};
        assert(!mogo_pack_gray4(&c,window,sizeof window,&r));
    }
    c.rotation=0;
    c.dirty=(mogo_rect_t){WIDTH-1,HEIGHT-1,1,1};
    uint8_t one=0;
    assert(mogo_pack_gray4(&c,&one,1,&r));
    assert(r.w==2 && r.h==1 && r.x==WIDTH-2 && one==window[sizeof window-1]);
    c.dirty=(mogo_rect_t){1,3,2,7};
    uint8_t pairs[14];
    assert(mogo_pack_gray4(&c,pairs,sizeof pairs,&r));
    assert(r.x==0 && r.w==4 && r.y==3 && r.h==7);
    for (int j=0;j<7;j++) assert(!memcmp(pairs+j*2,window+(3+j)*WIDTH/2,2));
    /* Cross the packer's column bands at both odd and even row boundaries. */
    uint8_t strip[100*10];
    for (int y=0;y<2;y++) for (int h=1;h<=10;h++) for (int w=61;w<=131;w++) {
        c.dirty=(mogo_rect_t){WIDTH-w-1,HEIGHT-10-y,w,h};
        assert(mogo_pack_gray4(&c,strip,sizeof strip,&r));
        assert(r.w==((w+2)&~1) && r.h==h && r.x+r.w==WIDTH);
        for (int j=0;j<h;j++)
            assert(!memcmp(strip+j*r.w/2,window+((r.y+j)*WIDTH+r.x)/2,r.w/2));
    }
    puts("PASS GRAY4 all pixels, 4 rotations, 16 levels, odd windows, retry and bounds");
}

/* Compare the sparse renderer against the original per-pixel formula. */
static void test_patterns(void) {
    for (int rot=0;rot<4;rot++) for (int pattern=PAPER_GRID;pattern<=PAPER_DOTS;pattern++) {
        c.rotation=rot;
        int w=(rot&1)?HEIGHT:WIDTH,h=(rot&1)?WIDTH:HEIGHT;
        memset(pixels,0x99,sizeof pixels);
        reader_pattern(&c,pattern,(mogo_rect_t){0,0,w,h});
        bool dots=pattern==PAPER_DOTS;
        int pitch=dots?32:24,size=dots?4:1;
        int sx=w-size,sy=dots?h-size:h-2,shorter=sx<sy?sx:sy;
        int cells=(shorter+pitch/2)/pitch;
        int cols=sx<=sy?cells:(sx*cells+shorter/2)/shorter;
        int rows=sy<=sx?cells:(sy*cells+shorter/2)/shorter;
        for (int u=0;u<WIDTH;u++) for (int v=0;v<HEIGHT;v++) {
            int x=u,y=v;
            assert(mogo_touch_map(rot,&x,&y));
            bool vert=(x*cols)%sx<cols*size,horiz=(y*rows)%sy<rows*size;
            bool corner=(x==0 || x==w-1) && (y==0 || y==h-2);
            bool ink=dots?(vert && horiz && ((x+y)&1)==0):
                y<=h-2 && ((vert && y%3==0) || (horiz && x%3==0) || corner);
            assert(((pixels[(u*HEIGHT+v)/2]>>((v&1)*4))&15)==(ink?0:9));
        }
    }
    c.rotation=0;
}

static void test_nav(const char *path) {
    FILE *f=fopen(path,"rb");
    assert(f);
    for (unsigned style=0;style<NAV_STYLES;style++) {
        for (unsigned tab=0;tab<4;tab++) {
            memset(pixels,0x55,sizeof pixels);
            c.dirty=(mogo_rect_t){0};
            nav_paint(&c,style,tab);
            assert(c.dirty.y==UI_NAV_TOP && c.dirty.h==104 && c.dirty.w==WIDTH && !c.dirty.x);
            for (int y=UI_NAV_TOP;y<HEIGHT;y++) for (int x=0;x<WIDTH;x++)
                assert(fgetc(f)==mogo_gray(&c,x,y));
        }
    }
    assert(fgetc(f)==EOF && !ferror(f) && !fclose(f));
    for (int style=0;style<15;style++) {
        memset(pixels,0x55,sizeof pixels);
        nav_live_preview(&c,style,NULL,58,211,568,0);
        assert(mogo_gray(&c,57,211)==5 && mogo_gray(&c,626,211)==5 && mogo_gray(&c,58,298)==5);
    }
    puts("PASS 60 GRAY4 navigation bars, 32 tiles, classic masks, marker strip and scaled previews");
}

static void test_shared_status(void) {
    painter_t p={&c,glyph};
    mogo_canvas_t home;
    const int levels[]={-1,0,76,100};
    for (int i=0;i<4;i++) {
        home_status_t status={.face={.valid=i!=0,.hour=20,.minute=36,
            .charge={.percent=levels[i],.charging=i>=2}},.wifi=i&1,.bluetooth=i>=2};
        home_hour_format(i<2);
        home_identity(i>=2?"慢慢读，慢慢想，今天又读完了一章":NULL,NULL,false);
        assert(mogo_canvas_init(&home,window,sizeof window));
        home_status_draw(&home,status);
        chrome_config_t bars=chrome_defaults(true);
        bars.items[5]=SLOT_COMBINED;
        for (int night=0;night<2;night++) {
            chrome_data_t data={.status=status,.dark=night};
            memset(pixels,night?0:255,sizeof pixels);
            chrome_draw(p,&bars,&data);
            for (int x=0;x<WIDTH;x++) for (int y=0;y<80;y++) {
                int gray=mogo_gray(&home,x,y);
                assert(mogo_gray(&c,x,y)==(night?15-gray:gray));
            }
            mogo_body_t body=chrome_body(&bars);
            for (int x=606;x<650;x++) for (int dy=-15;dy<15;dy++) {
                int gray=mogo_gray(&c,x,40+dy);
                assert(mogo_gray(&c,x,body.top-8-14+dy)==gray);
                assert(mogo_gray(&c,x,body.bottom+8+14+dy)==gray);
            }
        }
    }
    chrome_config_t hidden=chrome_defaults(false);
    hidden.status=hidden.progress=0;
    memset(pixels,255,sizeof pixels);
    c.dirty=(mogo_rect_t){0};
    chrome_draw(p,&hidden,&(chrome_data_t){.status={.wifi=true,.bluetooth=true}});
    assert(!c.dirty.w && chrome_body(&hidden).top==9);
    home_identity(NULL,NULL,false);
    home_hour_format(true);
    puts("PASS home and reader status pixels, night inversion, both battery slots and hidden bars");
}

static void test_chrome_gap(void) {
    mogo_canvas_t ref;
    assert(mogo_canvas_init(&ref,window,sizeof window));
    chrome_config_t bars=chrome_defaults(true);
    memset(bars.items,SLOT_BLANK,sizeof bars.items);
    bars.items[0]=bars.items[3]=SLOT_TITLE;
    for (int night=0;night<2;night++) {
        chrome_data_t data={.title="远山",.dark=night,.percent=50};
        int paper=night?0:15,ink=15-paper;
        memset(window,17*paper,sizeof window);
        assert(ui_fixed_run(&ref,36,14,28,data.title,ink,paper,true)>0);
        for (int status=0;status<2;status++) for (int track=0;track<2;track++) {
            bars.status=status;
            bars.progress=track;
            for (int step=0;step<=13;step++) {
                bars.height[0]=40+8*step;
                bars.height[1]=41+8*(step%11);
                assert(chrome_valid(&bars));
                mogo_body_t body=chrome_body(&bars);
                memset(pixels,17*paper,sizeof pixels);
                chrome_draw((painter_t){&c,glyph},&bars,&data);
                for (int x=0;x<WIDTH;x++) {
                    for (int y=0;y<8;y++) {
                        assert(mogo_gray(&c,x,body.top-1-y)==paper);
                        assert(mogo_gray(&c,x,body.bottom+y)==paper);
                    }
                    for (int y=0;y<28;y++) {
                        int gray=mogo_gray(&ref,x,y);
                        assert(mogo_gray(&c,x,body.top-8-28+y)==gray);
                        assert(mogo_gray(&c,x,body.bottom+8+y)==gray);
                    }
                }
                assert(mogo_gray(&c,100,body.bottom+8+28+8)==(track?ink:paper));
            }
        }
    }
    puts("PASS fixed 8 px reader gaps at all bar heights, status and progress toggles, day and night");
}

static void test_reader_chrome(void) {
    painter_t p={&c,glyph};
    for (int en=0;en<2;en++) {
        chrome_config_t bars=chrome_defaults(true);
        chrome_data_t data={.status={.face={.valid=true,.hour=20,.minute=36,.day=22,.month=12,.weekday=2,
            .charge={.percent=76,.charging=true}},.wifi=true},.english=en,
            .title=en?"On the Road to the Mountains.txt":"远山来信与冬日的海岸线.txt",
            .chapter=en?"Chapter 3  Morning in the valley":"第三章 雨后的山谷",.page=37,.total=82,.percent=43};
        for (int i=0;i<2;i++) {
            bars.visible[0]=bars.visible[1]=!i;
            chrome_editor(p,&bars,&data,i?5:0);
            assert(c.dirty.w==WIDTH && c.dirty.h==HEIGHT);
        }
        bars=chrome_defaults(true);
        for (int night=0;night<2;night++) {
            data.dark=night;
            memset(pixels,night?0:255,sizeof pixels);
            c.dirty=(mogo_rect_t){0};
            chrome_draw(p,&bars,&data);
            assert(c.dirty.y<40 && c.dirty.y+c.dirty.h>1160);
            mogo_body_t body=chrome_body(&bars);
            for (int x=0;x<WIDTH;x++) for (int y=body.top;y<body.bottom;y++)
                assert(((pixels[(x*HEIGHT+y)/2]>>((y&1)*4))&15)==(night?0:15));
        }
        char long_title[241];
        for (int i=0;i<60;i++) memcpy(long_title+i*4,"📚",4);
        long_title[240]=0;
        data.title=long_title;
        data.status.face=(lock_face_t){.charge={.percent=-1}};
        for (int i=0;i<SLOT_COUNT;i++) {
            bars.height[0]=40; bars.height[1]=41;
            bars.progress=i%2;
            bars.items[0]=bars.items[2]=SLOT_TITLE;
            bars.items[1]=bars.items[3]=bars.items[4]=bars.items[5]=i;
            memset(pixels,0,sizeof pixels);
            c.dirty=(mogo_rect_t){0};
            chrome_draw(p,&bars,&data);
            assert(c.dirty.x>=30 && c.dirty.x+c.dirty.w<656);
            mogo_body_t body=chrome_body(&bars);
            for (int x=0;x<WIDTH;x++) for (int y=body.top;y<body.bottom;y++)
                assert(((pixels[(x*HEIGHT+y)/2]>>((y&1)*4))&15)==0);
        }
    }
    puts("PASS chrome editor, GRAY4 contrast, body bounds, empty clock and overlong UTF-8 titles");
}

static void dump_reader_pgm(const char *dir,const char *name) {
    if (!dir || !*dir) return;
    char path[256];
    snprintf(path,sizeof path,"%s/%s.pgm",dir,name);
    FILE *f=fopen(path,"wb");
    if (!f) return;
    fprintf(f,"P5\n%d %d\n255\n",WIDTH,HEIGHT);
    for (int y=0;y<HEIGHT;y++) for (int x=0;x<WIDTH;x++)
        fputc(mogo_gray(&c,x,y)*17,f);
    fclose(f);
}

static void test_power_dialog(void) {
    power_dialog_t d={0};
    const char *dir=getenv("MOGO_POWER_PREVIEW");
    for (int en=0;en<=1;en++) for (int large=0;large<=1;large++) {
        ui_scale_apply(large?UI_SCALE_COUNT-1:UI_SCALE_STANDARD);
        power_dialog_draw(&c,en);
        dump_reader_pgm(dir,en?(large?"power-en-large":"power-en"):(large?"power-large":"power"));
        memcpy(window,pixels,sizeof pixels);
        for (power_action_t a=POWER_CANCEL;a<=POWER_RESTART;a++) {
            mogo_rect_t r=power_button_rect(a);
            int x=r.x+r.w/2,y=r.y+r.h/2;
            power_dialog_press(&d,x,y);
            assert(d.target==a && power_dialog_move(&d,x+24,y,false)==POWER_NONE);
            assert(power_dialog_move(&d,x+24,y,true)==a && !d.target);
            assert(!power_dialog_move(&d,x,y,true));
            power_dialog_press(&d,x,y);
            assert(!power_dialog_move(&d,x,y+25,false) && !d.target);
            assert(!power_dialog_move(&d,x,y,true));
            power_dialog_press(&d,r.x,y);
            assert(!power_dialog_move(&d,r.x-1,y,false) && !power_dialog_move(&d,r.x,y,true));
            power_dialog_press(&d,r.x+r.w,y);
            assert(!d.target && !power_dialog_move(&d,r.x+r.w-1,y,true));
            power_dialog_press(&d,x,y);
            assert(!power_dialog_move(&d,x,a==POWER_RESTART?502:666,true));
            c.dirty=(mogo_rect_t){0};
            power_button_draw(&c,a,POWER_PRESSED_VIEW,en);
            assert(mogo_gray(&c,x,r.y+10)==0);
            if (!en && !large && a==POWER_SHUTDOWN) dump_reader_pgm(dir,"power-pressed");
            if (a!=POWER_CANCEL) {
                power_button_draw(&c,a,POWER_BUSY_VIEW,en);
                assert(mogo_gray(&c,x,r.y+6)==15);
                if (!en && !large) dump_reader_pgm(dir,a==POWER_SHUTDOWN?"power-off":"power-restart");
            }
            power_button_draw(&c,a,POWER_IDLE_VIEW,en);
            assert(c.dirty.w && c.dirty.x>=r.x && c.dirty.y>=r.y &&
                   c.dirty.x+c.dirty.w<=r.x+r.w && c.dirty.y+c.dirty.h<=r.y+r.h);
            assert(!memcmp(pixels,window,sizeof pixels));
        }
    }
    ui_scale_apply(UI_SCALE_STANDARD);
    puts("PASS E4P power dialog: hit bounds, slip, release, feedback, English and large text");
}

static void test_controls(void)
{
    const char *preview_dir=getenv("MOGO_READER_PREVIEW");
    reader_format_t fmt={.size=1,.spacing=1,.margin=1,.paper=PAPER_GRID,.line=1,.follow=1,.guide=BOOK_GUIDE_DEFAULT,.bars=chrome_defaults(true)};
    reader_format_fill_extended(&fmt);
    fmt.font_px=42; fmt.indent=2; fmt.turn_effect=1;
    rc_state_t state={.input=rc_input_default(false),.prefs=rc_defaults(),.draft=rc_defaults(),.settled=64,.origin_percent=30};
    rc_view_t view={.size=1,.progress=64,.chapter=3,.chapters=18,.seekable=true,.can_undo=true,.visible=18,.toc_total=21,.book_progress=21,.book_title="远山来信",.title="第三章 秋天的信",
        .page_cur=12,.page_total=24,.font_name="Mogo SC",.weight=4,.refresh_count=15,.format=&fmt,.status=true,
        .mark_count=8,.selected_count=2,.paper=PAPER_GRID,
        .bg={.count=0,.pages=1,.active_name="",.notice=""},
        .marks={{.title="第三章 秋天的信",.chapter=3,.current=true,.selected=true,.quote="清晨的山路还落着昨夜的雨。",.note="想起那次去山里的旅行。"},
                {.title="第二章 远方来客",.chapter=2,.quote="街上已经没有人了，只有灯还亮着。"},{.title="第一章 月光",.chapter=1,.selected=true,.quote="潮水没有声音，月光照亮了港口。"},
                {.title="第一卷 星光"},{.title="序章 相遇"},{.title="引子"},{.title="前言"}},
        .entries={{.title="第一卷 星光",.parent=true},{.chapter=1,.level=1,.title="第一章 月光"},
                  {.chapter=2,.level=1,.title="第二章 远方来客"},{.chapter=3,.level=1,.title="第三章 秋天的信"},
                  {.chapter=4,.title="第二卷 海边",.parent=true,.closed=true},
                  {.chapter=8,.title="第三卷 归途",.parent=true},{.chapter=9,.level=1,.title="第七章 重逢"},
                  {.chapter=10,.level=1,.title="第八章 记忆中那一条从村庄通向海边的路，和那些在夏天一起出发的朋友"},
                  {.chapter=11,.level=1,.title="第九章 远航"}}};
    for (int en=0;en<=1;en++) for (int panel=RC_TOOLS;panel<=RC_GRID;panel++) {
        view.english=en;
        state.panel=panel;
        view.marked=en;
        state.grid_pick=0;
        memset(pixels,255,sizeof pixels);
        c.dirty=(mogo_rect_t){0};
        rc_paint(&c,&state,&view,glyph);
        mogo_rect_t area;
        assert(mogo_pack_gray4(&c,window,sizeof window,&area));
        if (!en && preview_dir) {
            char nm[32];
            snprintf(nm,sizeof nm,"p%02d",panel);
            dump_reader_pgm(preview_dir,nm);
            if (panel==RC_GRID) {
                state.grid_pick=5;
                memset(pixels,255,sizeof pixels);
                rc_paint(&c,&state,&view,glyph);
                dump_reader_pgm(preview_dir,"grid_pick");
                state.grid_pick=0;
            }
        }
        if (panel==RC_TOC) {
            uint8_t icon[48*48];
            for (int i=0;i<48*48;i++) icon[i]=mogo_gray(&c,34+i%48,90+i/48);
            assert(storage_crc32(icon,sizeof icon)==0x76fda4feu);
        }
        if (panel==RC_TOOLS || panel==RC_SEEK) {
            for (int x=0;x<WIDTH;x++) for (int y=0;y<2;y++) assert(mogo_gray(&c,x,RC_TOOLS_Y+y)==0);
            assert(area.y>=(panel==RC_TOOLS?RC_BAR_Y:RC_SEEK_Y));
            for (int i=0;i<5;i++) {
                unsigned ink=0,words=0;
                int cx=16+(2*i+1)*652/10;
                for (int y=22;y<106;y++) for (int x=cx-52;x<cx+52;x++) {
                    int py=RC_TOOLS_Y+y;
                    if (((pixels[(x*HEIGHT+py)/2]>>((py&1)*4))&15)!=15) {
                        if (y<62) { assert(mogo_gray(&c,x,py)==0); ink++; } else words++;
                    }
                }
                assert(ink>70 && words>50);
            }
        }
    }
    if (preview_dir) {
        memset(pixels,255,sizeof pixels);
        reader_fonts_draw(&c,0,false,false);
        dump_reader_pgm(preview_dir,"fonts");
        memset(pixels,255,sizeof pixels);
        reader_fonts_draw(&c,0,false,true);
        dump_reader_pgm(preview_dir,"weight");
        typography_t tp={.current=fmt,.panel=TYPE_GUIDE};
        memset(pixels,255,sizeof pixels);
        typography_draw((painter_t){&c,glyph},&tp,false,false);
        dump_reader_pgm(preview_dir,"guide");
        tp.panel=TYPE_SLOTS; tp.store.loaded=true;
        tp.store.slots[0]=(preset_slot_t){.format=fmt,.used=1,.name="夜读方案"};
        memset(pixels,255,sizeof pixels);
        typography_draw((painter_t){&c,glyph},&tp,false,false);
        dump_reader_pgm(preview_dir,"presets");
    }
}


static void test_annotation_spans(void) {
    static mogo_page_map_t m;
    annotation_ui_t a={0};
    highlights_t h={0};
    h.index=calloc(1,sizeof(hl_index_t)+sizeof(hl_entry_t));
    assert(h.index);
    h.index->count=1;
    h.index->entries[0].end=4;
    reader_selection_t s={.active=true,.dragging=true,.anchor=3,.focus=0};
    mogo_rect_t page={0,0,WIDTH,HEIGHT};
    painter_t p={&c,glyph};
    for (int vertical=0;vertical<2;vertical++) for (int dark=0;dark<2;dark++) {
        int axis[]={100,130,145,80},ink=dark?15:0,paper=15-ink;
        m.count=4;
        for (int i=0;i<4;i++) {
            int line=i==3?280:220;
            m.cells[i]=(book_layout_glyph_t){i,1,vertical?line:axis[i],vertical?axis[i]:line,20,20};
            m.source[i].start=i;
            m.source[i].end=i+1;
        }
        mogo_fill(&c,page,paper);
        an_draw_selection(p,&a,&s,&m,&h,dark,false,vertical,page);
        /* Positive tracking and the overlap of the last pair must both be solid. */
        for (int i=100;i<165;i++)
            assert(mogo_gray(&c,vertical?230:i,vertical?i:230)==ink);
        assert(mogo_gray(&c,vertical?260:120,vertical?120:260)==paper);
        assert(mogo_gray(&c,vertical?290:90,vertical?90:290)==ink);
        mogo_fill(&c,page,paper);
        an_draw_marks(p,&a,&m,&h,0,dark,false,vertical);
        for (int i=100;i<165;i++) {
            assert(mogo_gray(&c,vertical?216:i,vertical?i:242)==ink);
            assert(mogo_gray(&c,vertical?213:i,vertical?i:246)==ink);
        }
        assert(mogo_gray(&c,vertical?216:170,vertical?170:242)==paper);
        assert(mogo_gray(&c,vertical?276:104,vertical?104:302)==ink);
    }
    free(h.index);
}
static void test_annotations(void) {
    test_annotation_spans();
    static mogo_page_map_t m;
    annotation_ui_t a={0};
    reader_selection_t s={0};
    highlights_t h={0};
    const char *sample="清晨的山路还落着昨夜的雨。";
    const char *book="那时的山谷还没有醒来，溪水无声地穿过石桥，一直流到村外的稻田。";
    mogo_fill(&c,(mogo_rect_t){0,0,WIDTH,HEIGHT},15);
    strcpy(m.utf8,sample);
    m.len=strlen(sample);
    int x=50;
    for (size_t i=0;i<m.len;i+=3) {
        uint32_t cp;
        assert(book_txt_utf8_one((const unsigned char *)sample+i,m.len-i,&cp)==3);
        int w=glyph(&c,x,305,cp,2,0,15);
        m.cells[m.count]=(book_layout_glyph_t){i,3,x,305,w,58};
        m.source[m.count].start=i; m.source[m.count].end=i+3;
        ++m.count; x+=w+6;
    }
    const char *dir=getenv("MOGO_READER_PREVIEW");
    h.index=calloc(1,sizeof(hl_index_t)+sizeof(hl_entry_t)+1);
    assert(h.index);
    h.index->count=1;
    h.index->entries[0]=(hl_entry_t){.start=9,.end=30,.note=sizeof(hl_index_t)+sizeof(hl_entry_t)};
    memcpy(window,pixels,sizeof pixels);
    assert(reader_selection_select_range(&s,m.utf8,m.len,m.cells,m.count,0,1,9,30));
    s.dragging=true;
    an_draw_selection((painter_t){&c,glyph},&a,&s,&m,&h,false,false,false,(mogo_rect_t){0,0,WIDTH,HEIGHT});
    dump_reader_pgm(dir,"selection");
    for (int i=4;i<=9;i++) assert(mogo_gray(&c,m.cells[i].x-2,326)==0);
    memcpy(pixels,window,sizeof pixels);
    reader_selection_cancel(&s);
    an_draw((painter_t){&c,glyph},&a,&s,&m,&h,0,false,false,false);
    dump_reader_pgm(dir,"underlined");
    for (int i=4;i<=9;i++) assert(mogo_gray(&c,m.cells[i].x-2,365)==0 && mogo_gray(&c,m.cells[i].x-2,369)==0);
    assert(an_select(&a,&s,&m,&h,0,2));
    an_draw_selection((painter_t){&c,glyph},&a,&s,&m,&h,false,false,false,(mogo_rect_t){0,0,WIDTH,HEIGHT});
    assert(a.mode==AN_EXISTING && a.count==4);
    dump_reader_pgm(dir,"existing");
    an_reset(&a,&s);
    memcpy(pixels,window,sizeof pixels);
    h.index->entries[0].start=0; h.index->entries[0].end=6;
    reader_format_t guide={.line=3,.margin=1,.guide=BOOK_GUIDE_DEFAULT};
    reading_guides(&c,&m,&guide,false);
    an_draw((painter_t){&c,glyph},&a,&s,&m,&h,0,false,false,true);
    assert(mogo_gray(&c,60,359)==3 && mogo_gray(&c,60,364)==0 && mogo_gray(&c,60,368)==0);
    free(h.index); h.index=NULL;
    assert(reader_selection_select_range(&s,m.utf8,m.len,m.cells,m.count,0,1,9,30));
    a.mode=AN_NEW;
    an_draw((painter_t){&c,glyph},&a,&s,&m,&h,0,false,false,false);
    assert(a.count==2 && an_hit(&a,a.buttons[0].x+8,245)==AN_ADD);
    assert(an_hit(&a,676,245)==AN_DISMISS);
    memcpy(window,pixels,sizeof window);
    mogo_changed_area(&c,window);
    assert(!c.dirty.w);
    mogo_pixel(&c,24,103,15-mogo_gray(&c,24,103));
    mogo_pixel(&c,423,307,15-mogo_gray(&c,423,307));
    mogo_changed_area(&c,window);
    assert(c.dirty.x==24 && c.dirty.y==102 && c.dirty.w==400 && c.dirty.h==206);
    an_edit(&a,"下次经过石桥时，记得看看溪水流向哪里。");
    const unsigned digits[]={6,4,4,2,6};
    for (unsigned i=0;i<5;i++)
        ui_keyboard_tap(150+150*((digits[i]-1)%3),900+78*((digits[i]-1)/3),NOTE_TOP,0);
    an_editor_draw((painter_t){&c,glyph},&a,book,false);
    assert(ui_keyboard_pending());
    for (unsigned i=0;i<8;i++) {
        ui_keyboard_tap(i%2?65:145,1140,NOTE_TOP,0);
        an_editor_draw((painter_t){&c,glyph},&a,book,true);
    }
    an_edit(&a,"");
    memset(a.draft,'\n',HL_NOTE);
    a.draft[HL_NOTE]=0;
    ui_text_edit_place(&a.edit,HL_NOTE);
    an_editor_draw((painter_t){&c,glyph},&a,book,false);
    assert(a.rows==HL_NOTE+1 && a.first==HL_NOTE+1-7);
    ui_scale_apply(UI_SCALE_COUNT-1);
    an_editor_draw((painter_t){&c,glyph},&a,book,false);
    assert(a.rows==HL_NOTE+1 && a.first==HL_NOTE+1-4);
    an_editor_tap(&a,52,415,0,glyph);
    assert(a.edit.cursor==a.lines[a.first+1]);
    ui_scale_apply(UI_SCALE_STANDARD);
    assert(!ui_text_edit_insert(&a.edit,"🙂"));
    an_reset(&a,&s);
    assert(!ui_keyboard_layout_id());
}

static uint8_t auto_face[176*240];
static bool sample_face(mogo_canvas_t *target,mogo_rect_t r,uint8_t mode) {
    const cover_image_t im={auto_face,176,240};
    return mode && book_wallpaper_draw(&im,target,r,mode==WALL_CROP);
}
static const cover_image_t landscape={auto_face,176,240};
static bool photo_face(mogo_canvas_t *target,mogo_rect_t r,uint8_t mode) {
    return gallery_render(&landscape,target,r,!fit_wall(mode),true);
}
static lock_face_t preview_time;
static bool preview_clock(mogo_canvas_t *target,mogo_rect_t r,uint8_t mode) {
    return lock_face_preview(target,r,preview_time,mode==WALL_CLOCK_WIDE,false,lock_clock_draw);
}
static bool preview_calendar(mogo_canvas_t *target,mogo_rect_t r,uint8_t mode) {
    return lock_face_preview(target,r,preview_time,mode==WALL_MONTH,false,lock_calendar_draw);
}
static void test_calendar(void) {
    painter_t p={&c,glyph};
    c.rotation=0;
    preview_time=(lock_face_t){.valid=true,.year=2026,.month=12,.day=22};
    for (int lang=0;lang<2;lang++) for (int monthly=0;monthly<2;monthly++) {
        lock_face_t now=preview_time;
        lock_calendar_draw(&c,now,monthly,lang);
        lock_charge_draw(&c,278,12,lock_charge_sample(true,83,true,true),lang);
        assert(mogo_gray(&c,32,69)==(monthly?15:0));
        assert(mogo_gray(&c,300,14)==0);
        if (monthly) {
            assert(!mogo_gray(&c,48,192));
            /* 2026-12-22 is Tuesday on row four of five, 75 px per row. */
            assert(!mogo_gray(&c,228,724) && mogo_gray(&c,224,724)==15);
        } else assert(!mogo_gray(&c,240,158));
        if (monthly) { now.month=8; now.day=31; } /* six rows */
        else { now.year=2025; now.month=7; now.day=25; } /* leap month */
        lock_calendar_draw(&c,now,monthly,lang);
        if (!monthly) {
            uint8_t footer[2][42][172];
            for (int side=0;side<2;side++) for (int y=0;y<42;y++) for (int x=0;x<172;x++)
                footer[side][y][x]=mogo_gray(&c,x+48+side*416,y+1174);
            lock_calendar_off_hint(&c,lang);
            for (int side=0;side<2;side++) for (int y=0;y<42;y++) for (int x=0;x<172;x++)
                assert(footer[side][y][x]==mogo_gray(&c,x+48+side*416,y+1174));
        } else {
            /* Sixth row, Monday. */
            assert(!mogo_gray(&c,144,799) && mogo_gray(&c,140,799)==15);
        }
        assert(!c.rotation && c.dirty.w);
        now.year=2100;
        lock_calendar_draw(&c,now,monthly,lang);
        assert(mogo_gray(&c,32,69)==15 && mogo_gray(&c,48,192)==15);
    }
    for (int off=0;off<2;off++) {
        box(p,0,0,684,1216,15);
        wallpaper_settings_t prefs={.standby=WALL_ALMANAC,.shutdown=WALL_MONTH,.hint=1};
        wallpaper_picker(p,prefs,off,false,preview_calendar);
        int cal_cy=off?568:598;
        assert(mogo_gray(&c,378,cal_cy-20)==0 && mogo_gray(&c,400,880)==(off?15:0));
    }
    puts("PASS calendar GRAY4: daily, month, six rows, leap month, off hint and picker");
}
static void test_clock(void) {
    painter_t p={&c,glyph};
    preview_time=(lock_face_t){.valid=true,.hour=8,.minute=27,.month=12,.day=22,.weekday=2,
                               .charge=lock_charge_sample(true,82,true,true)};
    for (int i=0;i<6;i++) {
        bool wide=i&1;
        lock_face_t current=preview_time;
        if (i==1) current.charge=lock_charge_sample(true,100,true,false);
        if (i==2 || i==3) current.valid=false;
        if (i>=2) current.charge=lock_charge_sample(true,67,false,false);
        box(p,0,0,684,1216,15);
        c.dirty=(mogo_rect_t){0};
        lock_clock_draw(&c,current,wide,i>=4);
        assert(c.rotation==0 && c.dirty.w>0);
        assert(c.dirty.x>=(wide?128:160) && c.dirty.y>=(wide?128:288));
        assert(c.dirty.x+c.dirty.w<=(wide?528:544) && c.dirty.y+c.dirty.h<=(wide?1088:960));
        if (i==2) assert(mogo_gray(&c,234,396)==0);
    }
    for (int i=0;i<2;i++) {
        box(p,0,0,684,1216,15);
        wallpaper_settings_t prefs={.standby=i?WALL_CLOCK_WIDE:WALL_CLOCK};
        wallpaper_picker(p,prefs,false,false,preview_clock);
        assert(mogo_gray(&c,378,671-20)==0 && mogo_gray(&c,400,880)==(i?15:0));
    }
    for (int h=0;h<24;h++) {
        preview_time.hour=h;
        preview_time.minute=(h*7)%60;
        for (int w=0;w<2;w++) {
            c.dirty=(mogo_rect_t){0};
            lock_clock_draw(&c,preview_time,w,h&1);
            assert(!c.rotation && c.dirty.w && c.dirty.x>=(w?128:160) && c.dirty.y>=(w?128:288));
        }
    }
    puts("PASS clock GRAY4 digits, both orientations, charge badge, invalid time and previews");
}
static void test_gallery(void) {
    c.rotation=0;
    painter_t p={&c,glyph};
    gallery_path_t names[5]={"","/pictures/远山.jpg","/pictures/暮色.png","/images/星空.jpeg","/images/春雨.PNG"};
    gallery_t g={.paths=names,.count=5};
    for (int lang=0;lang<2;lang++) {
        g.photo.image=(cover_image_t){0};
        gallery_draw(p,&g,false,false,lang);
        assert(mogo_gray(&c,604,256)==15 && mogo_gray(&c,620,256)==0);
        g.photo.image=landscape;
        gallery_draw(p,&g,false,false,lang);
        assert(mogo_gray(&c,0,0)==15);
        gallery_draw(p,&g,true,true,lang);
        assert(mogo_gray(&c,98,155)==7 && mogo_gray(&c,208,1084)==0);
        wallpaper_settings_t settings={.standby=WALL_ART_CROP,.shutdown=WALL_OFF_FIT,.hint=1};
        for (int off=0;off<2;off++) {
            box(p,0,0,684,1216,15);
            pref_header(&c,lang,lang?"Wallpaper":"壁纸");
            wallpaper_picker_ex(p,settings,off,lang,photo_face,"/sdcard/pictures/wallpapers/远山.jpg",
                                (wall_order_t){.interval=4,.shuffle=1});
            mogo_nav_draw(&c,3);
            int row_cy=off?312:306;
            int fit_y=off?951:1041;
            assert(mogo_gray(&c,370,row_cy-20)==0 && mogo_gray(&c,400,fit_y+18)==(off?15:0));
            if (!lang) shelf_preview(off?"wall_off_custom":"wall_standby_custom");
        }
        box(p,0,0,684,1216,15);
        pref_header(&c,lang,lang?"Auto rotation":"自动轮换");
        wallpaper_rotation_draw(p,(wall_order_t){.interval=4,.shuffle=1},6,true,lang);
        mogo_nav_draw(&c,3);
        if (!lang) shelf_preview("wall_rotation");
    }
    assert(!gallery_render(&landscape,&c,(mogo_rect_t){0,0,685,1216},false,false));
    /* Rotation 2 takes the per-pixel path, with identical logical coordinates. */
    mogo_canvas_t ref={.bits=window,.rotation=2};
    mogo_rect_t full={0,0,WIDTH,HEIGHT};
    for (int book=0;book<2;book++) for (int crop=0;crop<2;crop++) {
        c.dirty=(mogo_rect_t){0};
        assert(book?book_wallpaper_draw(&landscape,&c,full,crop):gallery_render(&landscape,&c,full,crop,true));
        assert(book?book_wallpaper_draw(&landscape,&ref,full,crop):gallery_render(&landscape,&ref,full,crop,true));
        assert(c.dirty.w==WIDTH && c.dirty.h==HEIGHT);
        for (int x=0;x<WIDTH;x++) for (int y=0;y<HEIGHT;y++)
            assert(mogo_gray(&c,x,y)==mogo_gray(&ref,x,y));
    }
    puts("PASS photo viewer, wallpaper selection, crop, fit and rotation in both languages");
}
static void test_wallpaper(void) {
    painter_t p={&c,glyph};
    assert(book_auto_cover_render("/sdcard/books/山海经.txt","山海经","佚名",176,240,auto_face));
    wallpaper_settings_t prefs={.standby=WALL_FIT,.shutdown=WALL_CROP,.hint=1};
    for (int i=0;i<4;i++) {
        c.rotation=0;
        box(p,0,0,684,1216,15);
        pref_header(&c,i>1,i>1?"Wallpaper":"壁纸");
        wallpaper_picker(p,prefs,i&1,i>1,sample_face);
        mogo_nav_draw(&c,3);
        assert(mogo_gray(&c,124+306*(i&1)+50,226)==0);
        int book_cy=(i&1)?653:745;
        assert(mogo_gray(&c,356+16,book_cy-20)==0);
        assert(mogo_gray(&c,400,880)==((i&1)?0:15));
        assert(mogo_gray(&c,34,268)==10);
        if (i==0) shelf_preview("wall_standby_book");
        if (i==1) shelf_preview("wall_off_book");
    }
    /* Visual previews of E4P Reading Ticket, Ticket Gallery, and Bookshelf Collage. */
    {
        book_ticket_data_t td={0};
        snprintf(td.title,sizeof td.title,"山海经");
        snprintf(td.author,sizeof td.author,"佚名");
        snprintf(td.excerpt,sizeof td.excerpt,"有鸟焉，其状如鹤，一足，赤文青质而白喙，名曰毕方。");
        td.has_progress=true; td.chapter=3; td.pct=42;
        td.has_date=true; td.year=2026; td.month=12; td.mday=24;
        snprintf(td.date_str,sizeof td.date_str,"2026.12.24");
        snprintf(td.date_compact,sizeof td.date_compact,"2026-1224");
        td.has_today=true; td.today_min=36; td.today_turns=48;
        td.total_hours=12; td.total_min=45; td.total_turns=960;
        td.has_days=true;
        for (int k=0;k<30;k++) td.recent_days[k]=(uint32_t)((k%7+1)*360);
        td.cover_gray=auto_face; td.cover_w=176; td.cover_h=240; td.contrast=100;
        mogo_fill(&c,(mogo_rect_t){0,0,684,1216},15);
        book_ticket_style_draw(&c,TICKET_STYLE_STAMP_CLASSIC,&td,false);
        shelf_preview("wall_ticket_stamp");
        mogo_fill(&c,(mogo_rect_t){0,0,684,1216},15);
        book_ticket_style_draw(&c,TICKET_STYLE_ENVELOPE_WAX,&td,false);
        shelf_preview("wall_ticket_envelope");

        collage_book_entry_t cbooks[5]={
            {"/sdcard/books/山海经.txt","山海经","佚名",5,1000},
            {"/sdcard/books/红楼梦.epub","红楼梦","曹雪芹",4,2000},
            {"/sdcard/books/三体.epub","三体","刘慈欣",3,3000},
            {"/sdcard/books/世说新语.txt","世说新语","刘义庆",2,4000},
            {"/sdcard/books/人间词话.txt","人间词话","王国维",1,5000},
        };
        assert(book_lock_collage_render(&c,cbooks,5,28,"mogo",false,NULL,NULL));
        shelf_preview("wall_collage");

        box(p,0,0,684,1216,15);
        pref_header(&c,false,"壁纸");
        wallpaper_picker_v2(p,(wallpaper_settings_t){.standby=WALL_TICKET_TRANS,.hint=1},false,false,
                            sample_face,NULL,"/sdcard/pictures/covers/封面.png",TICKET_STYLE_STAMP_CLASSIC,
                            (wall_order_t){0});
        mogo_nav_draw(&c,3);
        shelf_preview("wall_standby_ticket");

        /* Unset custom image & unset transparent book cover browsed on overview page (E4P alignment). */
        box(p,0,0,684,1216,15);
        pref_header(&c,false,"壁纸");
        wallpaper_picker_v3(p,(wallpaper_settings_t){.standby=WALL_TICKET_TRANS,.hint=1},WALL_ART_CROP,
                            false,true,false,sample_face,NULL,NULL,TICKET_STYLE_STAMP_CLASSIC,(wall_order_t){0});
        mogo_nav_draw(&c,3);
        assert(mogo_gray(&c,370,306-20)==0 && mogo_gray(&c,400,1041+18)==0);
        shelf_preview("wall_standby_custom_unset");

        box(p,0,0,684,1216,15);
        pref_header(&c,false,"壁纸");
        wallpaper_picker_v3(p,(wallpaper_settings_t){.standby=WALL_TICKET_TRANS,.hint=1},WALL_BOOKMARK_FIT,
                            false,true,false,sample_face,NULL,NULL,TICKET_STYLE_STAMP_CLASSIC,(wall_order_t){0});
        mogo_nav_draw(&c,3);
        assert(mogo_gray(&c,370,525-20)==0 && mogo_gray(&c,400,951+18)==15);
        shelf_preview("wall_standby_bookmark_unset");

        const char *anames[3]={"远山.jpg","秋水.png","竹影.jpg"};
        box(p,0,0,684,1216,15);
        pref_header(&c,false,"壁纸");
        wallpaper_album_draw(p,(wallpaper_settings_t){.standby=WALL_ART_CROP,.hint=1},false,false,
                             false,true,0,5,anames,0,NULL,false,
                             (wallpaper_album_thumb_fn)sample_face);
        mogo_nav_draw(&c,3);
        shelf_preview("wall_album_custom");

        const char *bnames[3]={"白狐.png","荷塘.png","松鹤.png"};
        box(p,0,0,684,1216,15);
        pref_header(&c,false,"壁纸");
        wallpaper_album_draw(p,(wallpaper_settings_t){.standby=WALL_BOOKMARK_FIT,.hint=1},false,true,
                             false,true,0,3,bnames,1,NULL,false,
                             (wallpaper_album_thumb_fn)sample_face);
        mogo_nav_draw(&c,3);
        shelf_preview("wall_album_bookmark");
    }
    box(p,0,0,684,1216,15);
    pref_header(&c,false,"壁纸");
    wallpaper_picker(p,(wallpaper_settings_t){.shutdown=WALL_DEFAULT},true,false,sample_face);
    mogo_nav_draw(&c,3);
    shelf_preview("wall_off_default");
    box(p,0,0,684,1216,15);
    pref_header(&c,false,pref_label(PREF_SLEEP,false));
    pref_standby(&c,false,STANDBY_30);
    mogo_nav_draw(&c,3);
    shelf_preview("settings_sleep_header");
    mogo_rect_t full={0,0,684,1216};
    assert(sample_face(&c,full,WALL_FIT));
    assert(mogo_gray(&c,8,8)==15);
    assert(sample_face(&c,full,WALL_CROP));
    wallpaper_shutdown(p,true,false);
    assert(mogo_gray(&c,160,1172)==15);
    wallpaper_shutdown(p,false,false);
    assert(mogo_gray(&c,342,424)==0 && mogo_gray(&c,342,654)==11);
}

static void test_journal(void) {
    c.rotation=0;
    reading_journal_model_t model={0};
    reading_journal_date_t d;
    const char *names[]={"山海经","朝花夕拾","夜航西飞","重庆往事","边城","故乡"};
    assert(reading_stats_month_info(202612,&d));
    int32_t first=d.serial;
    for (int i=-105;i<=20;i++) {
        assert(reading_stats_date_from_serial(first+i,&d));
        reading_journal_sync(&model,&d);
        if (i<17 && i%5==-1) continue;
        for (int k=0;k<(i==20?3:1);k++) {
            int idx=(i+106+k)%6;
            char path[100];
            snprintf(path,sizeof path,"/sdcard/books/%s.txt",names[idx]);
            assert(reading_stats_record(&model,&d,path,names[idx],123,i+105,
                       (i+106)*111311%3150000+300000,(i+109)*5%95+10,(i+106)*64/126));
        }
    }
    reading_stats_ui_state_t st={.cal_month=202612,.cal_selected_day=21,.detail_month=202612,.detail_day=21};
    reading_stats_book_detail_t detail={.book=model.books[0],.valid=true,.file_exists=true};
    assert(reading_stats_book_detail_append_month(&detail,&model.active,detail.book.book));
    for (int lang=0;lang<2;lang++) for (int tab=0;tab<4;tab++) {
        st.tab=tab<3?tab:READING_STATS_TAB_BOOKS;
        st.book_detail_open=tab==3;
        for (int k=0;k<(tab==1?9:1);k++) {
            st.chart_style=k%3; st.chart_range=k/3;
            st.chart_metric=k%2;
            if (st.chart_style==READING_STATS_STYLE_HEATMAP && st.chart_range==READING_STATS_RANGE_12M) continue;
            mogo_fill(&c,(mogo_rect_t){0,0,684,1216},15);
            ui_reading_stats_detail(&c,lang,&st,&model,&model.active,&detail,&d,true,NULL);
            assert(mogo_gray(&c,195,1130)<15);
            assert(ui_reading_stats_hit(&st,&model,&model.active,&detail,&d,true,191,1160).kind==UI_STATS_HIT_BACK);
            assert(ui_reading_stats_hit(&st,&model,&model.active,&detail,&d,true,517,1160).kind==UI_STATS_HIT_HOME);
        }
    }
    reading_stats_book_detail_clear(&detail);
    reading_journal_clear(&model);
    puts("PASS monthly GRAY4 calendar, chart ranges, catalog, detail and footer in both languages");
}

static void test_typography(void) {
    c.rotation=0;
    painter_t p={&c,glyph};
    typography_t t={.current={.guide=BOOK_GUIDE_DEFAULT,.line=1,.follow=1,.margin=1,.size=1,.spacing=1},.panel=TYPE_GUIDE};
    reader_format_t *f=&t.current;
    mogo_page_map_t map={.utf8="ab ",.count=3,.len=3,.cells={{0,1,50,154,24,40},{1,1,74,154,24,40},{2,1,34,202,28,40}}};
    memset(pixels,255,sizeof(pixels));
    reading_guides(&c,&map,f,false);
    assert(mogo_gray(&c,50,190)==15 && mogo_gray(&c,58,190)==3 && mogo_gray(&c,98,190)==15);
    assert(mogo_gray(&c,34,238)==15);
    f->line=3;
    f->follow=0;
    f->offset=8;
    map.cells[2]=(book_layout_glyph_t){.start=0,.length=1,.x=58,.y=1074,.width=30,.height=40};
    memset(pixels,0,sizeof(pixels));
    reading_guides(&c,&map,f,true);
    assert(mogo_gray(&c,34,READER_BOTTOM-1)==15 && mogo_gray(&c,34,READER_BOTTOM)==0);
    f->line=2;
    f->guide.level[3]=4;
    memset(pixels,255,sizeof(pixels));
    reading_guides(&c,&map,f,false);
    assert(mogo_gray(&c,34,READER_BOTTOM-6)==15 && mogo_gray(&c,36,READER_BOTTOM-6)==3);
    assert(mogo_gray(&c,34,READER_BOTTOM-4)==3 && mogo_gray(&c,34,READER_BOTTOM)==15);
    const char *lines[]={"清晨的风从窗外吹来，","把书页轻轻翻过。","光落在昨天留下的记号上。","Morning light, a page turned."};
    for (int lang=0;lang<2;lang++) for (int step=0;step<5;step++) {
        bool dark=step==1;
        box(p,0,0,684,1216,dark?0:15);
        map.count=map.len=0;
        for (int i=0;i<4;i++) {
            int x=34,y=95+i*70;
            const char *s=lines[i];
            while (*s) {
                uint32_t cp;
                size_t n=book_txt_utf8_one((const uint8_t *)s,strlen(s),&cp);
                int w=dashboard_glyph(&c,x,y,cp,34,dark?15:0,dark?0:15);
                map.cells[map.count++]=(book_layout_glyph_t){map.len,n,x,y,w,60};
                memcpy(map.utf8+map.len,s,n);
                x+=w; s+=n; map.len+=n;
            }
        }
        f->line=step==1?2:1;
        f->offset=-2;
        f->follow=1;
        f->guide.level[3]=2;
        memcpy(window,pixels,sizeof(pixels));
        reading_guides(&c,&map,f,dark);
        for (int y=100;y<404;y++) for (int x=0;x<684;x++) {
            unsigned gray=(window[(x*HEIGHT+y)/2]>>((y&1)*4))&15;
            if (gray!=(unsigned)(dark?0:15)) assert(mogo_gray(&c,x,y)==gray);
        }
        t.store.loaded=true;
        t.store.slots[0]=(preset_slot_t){.used=1,.format=*f,.name="晚间阅读"};
        t.store.slots[1]=(preset_slot_t){.used=1,.format=*f,.name="长篇小说"};
        t.panel=step<2?TYPE_GUIDE:step==2?TYPE_SLOTS:step==3?TYPE_REPLACE:TYPE_NAME;
        if (t.panel==TYPE_NAME) {
            strcpy(t.draft,"人间词话");
            ui_text_edit_init(&t.edit,t.draft,sizeof(t.draft));
            ui_keyboard_begin(&t.edit,false);
        }
        typography_draw(p,&t,dark,lang);
        if (t.panel==TYPE_NAME) ui_keyboard_end();
    }
    puts("PASS guides: phase, whitespace, round dots, day/night, glyph protection, page bottom, five slots and modal");
}
static void test_weather(void) {
    c.rotation=0;
    painter_t p={&c,glyph};
    weather_screen_t screen={0};
    app_weather_view_t *v=&screen.service.view;
    weather_record_t *r=&v->record;
    r->city=(weather_location_t){.id="101010100",.name="北京",.country="中国",.timezone="Asia/Shanghai",.lat=39.9,.lon=116.4};
    int64_t now=weather_timestamp("2026-12-21T04:00:00Z");
    int day=weather_local_day(now);
    r->has_city=r->auto_refresh=r->has_forecast=1;
    r->forecast=(weather_forecast_t){.location=r->city,.fetched=now,.fresh=now+14400,.serve=now+36000,
        .days={{day,-4,8,42,100,"晴",now-15600,now+16800},{day+1,-3,4,66,301,"雨",now+70800,now+103200}}};
    int codes[]={100,301,101,400,500,302,503,404,104,999};
    mogo_rect_t sizes[]={{28,168,628,452},{28,636,628,218},{28,168,306,452},{350,168,306,218}};
    assert(weather_hit(sizes[0],592,203)==WX_TOMORROW && weather_hit(sizes[1],616,820)==WX_REFRESH);
    assert(weather_hit(sizes[2],62,200)==WX_CITY && weather_hit(sizes[3],400,303)==WX_SETTINGS);
    for (unsigned i=0;i<sizeof(codes)/sizeof(*codes);i++) {
        r->forecast.days[0].code=codes[i];
        assert(weather_forecast_valid(&r->forecast,now));
        memset(pixels,255,sizeof pixels);
        weather_card(&c,sizes[0],v,now,false,18);
        unsigned gray=0;
        for (int y=171;y<615;y++) for (int x=32;x<651;x++) gray+=mogo_gray(&c,x,y)==5;
        if (i<9) assert(gray>500);
    }
    r->forecast.days[0].code=100;
    /* Compare the full portrait fast path with small-damage rendering.
     * Exercise both background formats, odd origins and stencil edges. */
    v->scene=weather_scene(100);
    uint8_t *art=mogo_alloc(684*472/2);
    assert(art);
    for (int i=0;i<684*472/2;i++) art[i]=(uint8_t)(i*71+i/342);
    for (int mode=0;mode<2;mode++) for (int j=0;j<3;j++) {
        v->packed=mode?art:NULL;
        mogo_rect_t area=sizes[j];
        area.x++; area.y++;
        memset(pixels,255,sizeof pixels);
        for (int y=0;y<area.h;y+=11)
            mogo_pixel(&c,area.x+(y*13)%area.w,area.y+y,4);
        memcpy(window,pixels,sizeof pixels);
        mogo_canvas_t ref={.bits=window};
        c.dirty=(mogo_rect_t){0,0,MOGO_WIDTH,MOGO_HEIGHT};
        weather_card(&ref,area,v,now,false,18);
        weather_card(&c,area,v,now,false,18);
        assert(!memcmp(window,pixels,sizeof pixels));
    }
    v->packed=NULL;
    mogo_free(art);
    home_status_t wx_status={.face={.valid=true,.hour=8,.minute=9,.charge={.percent=86}},.wifi=true};
    for (int lang=0;lang<2;lang++) {
        memset(pixels,255,sizeof pixels);
        v->tomorrow=lang;
        v->bg_installed=lang?WEATHER_BG_SCENE_COUNT:0;
        v->bg_busy=false;
        weather_screen_draw(p,&screen,wx_status,now,lang,WEATHER_KEYS_TOP);
        assert(mogo_gray(&c,570,840)==0);
        memset(pixels,255,sizeof pixels);
        v->bg_busy=true;
        weather_screen_draw(p,&screen,wx_status,now,lang,WEATHER_KEYS_TOP);
        v->bg_busy=false;
        memset(pixels,255,sizeof pixels);
        screen.cities=true;
        v->results[0]=r->city; v->result_count=1; v->result_total=1;
        weather_screen_draw(p,&screen,wx_status,now,lang,WEATHER_KEYS_TOP);
        screen.cities=false;
        memset(pixels,255,sizeof pixels);
        weather_card(&c,sizes[2],v,now,lang,16);
        weather_card(&c,sizes[3],v,now,lang,16);
        weather_card(&c,sizes[1],v,now,lang,16);
        assert(mogo_gray(&c,342,622)==15);
    }
    puts("PASS weather GRAY4 four sizes, nine scenes, neutral fallback, settings, results and both languages");
}
static void test_home_header(void) {
    assert(mogo_canvas_init(&c,pixels,sizeof pixels));
    home_status_t status={.face={.valid=true,.hour=8,.minute=9,.charge={.percent=100}}};
    home_status_draw(&c,status);
    assert(mogo_gray(&c,606,40)==0 && mogo_gray(&c,635,40)==0 && mogo_gray(&c,645,40)==0);
    for (int x=225;x<505;x++) for (int y=0;y<60;y++) assert(mogo_gray(&c,x,y)==15);
    memcpy(window,pixels,sizeof window);
    status.wifi=status.bluetooth=status.face.charge.charging=true;
    home_status_draw(&c,status);
    int wireless=0,bolt=0;
    mogo_canvas_t old={.bits=window};
    for (int x=400;x<646;x++) for (int y=20;y<60;y++)
        if (mogo_gray(&c,x,y)!=mogo_gray(&old,x,y)) {
            if (x<520) wireless++;
            if (x>=606) bolt++;
        }
    assert(wireless>100 && bolt>20);
    reading_streak_view_t v={.valid=true,.days=1,.dates={28,29,30,31,1,2,3}};
    v.milliseconds[5]=READING_STREAK_GOAL_MS;
    v.milliseconds[6]=READING_STREAK_GOAL_MS-1;
    int x=home_streak_draw(&c,&v,false);
    assert(x>80 && x<155 && mogo_gray(&c,x+2,100)==9 && mogo_gray(&c,x+7,100)==15);
    assert(mogo_gray(&c,x+96,119)==9 && mogo_gray(&c,x+121,90)==15 && !mogo_gray(&c,x+134,144));
    v.milliseconds[6]++;
    memset(pixels,255,sizeof pixels);
    assert(home_streak_draw(&c,&v,false)==x);
    assert(!mogo_gray(&c,x+121,90) && mogo_gray(&c,x+125,75)==15);
    v.days=123;
    memset(pixels,255,sizeof pixels);
    assert(home_streak_draw(&c,&v,false)>x);
    dashboard_t d={0};
    unsigned index;
    assert(dashboard_hit(&d,NULL,500,35,&index)==DASH_NONE);
    assert(dashboard_hit(&d,NULL,130,130,&index)==DASH_JOURNAL);
    d.prefs.hide_streak=true;
    assert(dashboard_hit(&d,NULL,130,130,&index)==DASH_NONE);
    assert(dashboard_hit(&d,NULL,620,125,&index)==DASH_PREFERENCES);
    puts("PASS home status, wireless marks, charge, measured spines and 30-minute threshold");
}
#include "theme_render.h"
static void test_dashboard(void) {
    dashboard_t d;
    assert(!dashboard_init(&d,NULL));
    dash_books_t books={.count=5,.ready=true};
    uint32_t seconds[30];
    for (unsigned i=0;i<30;i++) seconds[i]=(i*361+2311)%3691;
    seconds[27]=seconds[28]=2600; seconds[29]=840;
    reading_journal_model_t model={0};
    reading_journal_date_t date;
    for (int i=0;i<30;i++) {
        assert(reading_stats_date_from_serial(20780+i,&date));
        reading_journal_sync(&model,&date);
        assert(reading_stats_record(&model,&date,"/sdcard/books/book.txt","山海经",100,1,seconds[i]*1000,7,38));
    }
    dash_view_t v={.books=&books,.model=&model,.today=&date,.available=true,.status={.face={.valid=true,.hour=13,.minute=35,.charge={.percent=85}},.wifi=true},
        .excerpt="山川之美，古来共谈。高峰入云，清流见底。两岸石壁，五色交辉。"};
    const char *names[]={"山海经","朝花夕拾","夜航西飞","重庆往事","边城","故乡"};
    uint8_t gray[164*214];
    for (int i=0;i<6;i++) {
        dash_title_t *t=books.titles+i;
        snprintf(t->book.path,sizeof t->book.path,"/sdcard/books/%s.txt",names[i]);
        strcpy(t->book.name,names[i]);
        strcpy(t->book.author,i?"读书人":"佚名");
        t->book.pct=38; t->book.has_progress=true;
        t->art.pixels=mogo_alloc(sizeof gray/2);
        assert(t->art.pixels && book_auto_cover_render(t->book.path,t->book.name,t->book.author,164,214,gray));
        shelf_pack_cover(&t->art,gray);
    }
    c.rotation=0;
    painter_t p={&c,glyph};
    for (int i=0;i<4;i++) {
        app_home_grid_preset((app_home_preset_t)i,&d.grid);
        d.prefs.border=i%3; d.prefs.reading=i%3; d.prefs.chart=i%3;
        for (int j=0;j<2;j++) {
            v.english=j;
            d.panel=DASH_NORMAL;
            box(p,0,0,684,1216,15);
            int spine=dashboard_draw(p,&d,&v);
            mogo_nav_draw(&c,0);
            if (!i && !j) themed_tab(0,spine);
            assert(mogo_gray(&c,90,180)==(i%3==0?9:i%3==1?2:15));
            dashboard_edit(&d,130,255);
            box(p,0,0,684,1216,15);
            dashboard_draw(p,&d,&v);
            assert(mogo_gray(&c,90,182)==0 && d.selected==0);
            for (int k=DASH_MOVE;k<=DASH_STATS;k++) {
                d.panel=(dash_panel_t)k;
                box(p,0,0,684,1216,15);
                dashboard_draw(p,&d,&v);
            }
        }
    }
    d.panel=DASH_NORMAL; d.prefs.border=0; v.english=false;
    /* The reading card must be complete while the mini-library is pending. */
    v.reading=books.titles;
    v.books=NULL;
    box(p,0,0,684,1216,15);
    dashboard_draw(p,&d,&v);
    memcpy(window,pixels,sizeof window);
    v.books=&books;
    v.reading=NULL;
    box(p,0,0,684,1216,15);
    dashboard_draw(p,&d,&v);
    assert(!memcmp(window,pixels,sizeof window));
    d.grid.items[1].widget=APP_HOME_WIDGET_MINI_LIBRARY;
    for (int style=0;style<3;style++) {
        d.prefs.reading=style;
        box(p,0,0,684,1216,15);
        dashboard_draw(p,&d,&v);
        mogo_nav_draw(&c,0);
        unsigned idx;
        assert(dashboard_hit(&d,&books,342,828,&idx)==DASH_BOOK && idx==0);
        assert(dashboard_hit(&d,&books,151,828,&idx)==DASH_SELECT && idx==3);
        assert(dashboard_hit(&d,&books,521,671,&idx)==DASH_MODE && idx==1);
    }
    d.grid.items[0].widget=APP_HOME_WIDGET_JOURNAL;
    for (int style=0;style<3;style++) {
        d.prefs.chart=style;
        box(p,0,0,684,1216,15);
        dashboard_draw(p,&d,&v);
        unsigned idx;
        assert(dashboard_hit(&d,&books,429+style*66,212,&idx)==DASH_CHART && idx==(unsigned)style);
    }
    /* Verify Paper Lift ("墨框纸影") calibrated 6-step shadow ramp and Weather border preservation. */
    app_home_grid_preset(APP_HOME_PRESET_CLASSIC,&d.grid);
    d.panel=DASH_NORMAL; d.prefs.border=APP_HOME_CARD_STYLE_PAPER; d.prefs.reading=APP_HOME_READING_STYLE_LAYERED;
    box(p,0,0,684,1216,15);
    dashboard_draw(p,&d,&v);
    for (int step=0;step<6;step++) assert(mogo_gray(&c,100,626+step)==9+step);
    assert(mogo_gray(&c,100,648)==2);
    /* Gallery cover and three full-width Paper cards. Check both straight
     * edges across all shelf columns, excluding only the rounded corners. */
    d.grid.items[1].h=1;
    d.grid.items[d.grid.count++]=(app_home_grid_item_t){APP_HOME_WIDGET_JOURNAL,0,3,2,1};
    d.prefs.reading=APP_HOME_READING_STYLE_GALLERY;
    v.english=false;
    box(p,0,0,684,1216,15);
    dashboard_draw(p,&d,&v);
    for (unsigned i=0;i<d.grid.count;i++) {
        const app_home_grid_item_t *it=&d.grid.items[i];
        mogo_rect_t slot=ui_home_grid_rect(it->col,it->row,it->w,it->h);
        mogo_rect_t face=ui_home_card_face_rect_for(slot,d.prefs.border);
        int corner=UI_HOME_CARD_RADIUS_PAPER+UI_HOME_CARD_SHADOW_PAPER;
        for (int step=0;step<6;step++) {
            for (int x=corner;x<face.w-corner;x++)
                assert(mogo_gray(&c,face.x+x,face.y+face.h+step)==9+step);
            for (int y=corner;y<face.h-corner;y++)
                assert(mogo_gray(&c,face.x+face.w+step,face.y+y)==9+step);
        }
    }
    for (int y=240;y<470;y++) assert(mogo_gray(&c,258,y)==13);
    mogo_nav_draw(&c,0);
    shelf_preview("paper_gallery");
    app_home_grid_preset(APP_HOME_PRESET_CLASSIC,&d.grid);
    d.prefs.reading=APP_HOME_READING_STYLE_LAYERED;
    /* Verify Layered quote band is soft A03 gray (14) with pure white halo cutout around overlapping cover. */
    d.prefs.border=APP_HOME_CARD_STYLE_SOFT;
    box(p,0,0,684,1216,15);
    dashboard_draw(p,&d,&v);
    assert(mogo_gray(&c,50,560)==14);
    assert(mogo_gray(&c,456,420)==15);
    assert(mogo_gray(&c,100,648)==9);
    /* Verify full-screen Home Components page rendering and hit geometry in both languages. */
    d.panel=DASH_APPEAR;
    for (int en=0;en<2;en++) {
        dash_appear_view_t av={
            .status=v.status,.nav_theme=1,
            .weather_summary=en?"Hangzhou · Every 6h":"杭州 · 每6小时",
            .theme_summary=en?"Solar terms · Frost":"二十四节气 · 霜降",
            .nav_bg_summary=en?"Sunset":"远山落日",
            .english=en!=0,
        };
        dashboard_appear_draw(p,&d,&av);
        unsigned val=99;
        assert(dashboard_appear_hit(&d,1,342,190,&val)==APPEAR_EDIT_LAYOUT);
        assert(dashboard_appear_hit(&d,1,456,326,&val)==APPEAR_BORDER && val==1);
        assert(dashboard_appear_hit(&d,1,580,410,&val)==APPEAR_READING && val==2);
        assert(dashboard_appear_hit(&d,1,400,494,&val)==APPEAR_CHART && val==0);
        assert(dashboard_appear_hit(&d,1,342,578,&val)==APPEAR_WEATHER);
        assert(dashboard_appear_hit(&d,1,590,720,&val)==APPEAR_STREAK);
        assert(dashboard_appear_hit(&d,1,342,804,&val)==APPEAR_THEME);
        assert(dashboard_appear_hit(&d,1,570,888,&val)==APPEAR_NAV_THEME && val==2);
        assert(dashboard_appear_hit(&d,1,342,972,&val)==APPEAR_NAV_BG);
        assert(dashboard_appear_hit(&d,1,180,1160,&val)==APPEAR_BACK);
        assert(dashboard_appear_hit(&d,1,500,1160,&val)==APPEAR_HOME);
    }
    reading_journal_clear(&model);
    for (int i=0;i<6;i++) mogo_free(books.titles[i].art.pixels);
}

static void shelf_preview(const char *name) {
    const char *dir=getenv("MOGO_SHELF_PREVIEW");
    if (!dir) return;
    char path[1024];
    snprintf(path,sizeof path,"%s/%s.pgm",dir,name);
    FILE *file=fopen(path,"wb");
    assert(file);
    fprintf(file,"P5\n684 1216\n255\n");
    for (int y=0;y<1216;y++) for (int x=0;x<684;x++) fputc(mogo_gray(&c,x,y)*17,file);
    assert(!fclose(file));
}

static void test_key_hints(shelf_t *s) {
    const int top=shelf_keyboard_top(s);
    const painter_t p={&c,glyph};
    const uint32_t now=UINT32_MAX-60;
    assert(top>0 && !ui_keyboard_pending());
    memcpy(window,pixels,sizeof pixels);
    assert(!ui_keyboard_hint_press(150,top+210,top)); /* 选词 */
    assert(ui_keyboard_hint_press(150,top+370,top));  /* PQRS */
    assert(!ui_keyboard_hint_expire(now) && ui_keyboard_hint_delay(now,900)==900);
    shelf_draw(p,s,true,false);
    assert(memcmp(window,pixels,sizeof pixels));
    shelf_preview("keyboard_t9");
    assert(!ui_keyboard_hint_release(false,now));
    assert(ui_keyboard_hint_delay(now+100,900)==40);
    assert(!ui_keyboard_hint_expire(now+139) && ui_keyboard_hint_expire(now+140));
    shelf_draw(p,s,true,false);
    assert(!memcmp(window,pixels,sizeof pixels) && !ui_keyboard_pending());
    assert(ui_keyboard_tap(200,top+15,top,0)==UI_KEYBOARD_CHANGED);
    assert(ui_keyboard_tap(480,top+460,top,0)==UI_KEYBOARD_CHANGED);
    shelf_draw(p,s,true,false);
    memcpy(window,pixels,sizeof pixels);
    assert(ui_keyboard_hint_press(50,top+210,top));
    shelf_draw(p,s,true,false);
    shelf_preview("keyboard_q");
    assert(!ui_keyboard_hint_release(false,200));
    assert(ui_keyboard_hint_press(620,top+210,top));
    assert(!ui_keyboard_hint_expire(500));
    shelf_draw(p,s,true,false);
    shelf_preview("keyboard_p");
    assert(ui_keyboard_hint_release(true,501));
    shelf_draw(p,s,true,false);
    assert(!memcmp(window,pixels,sizeof pixels) && !strcmp(s->draft,"夜航西飞"));
    assert(!ui_keyboard_hint_press(610,top+365,top));
    assert(ui_keyboard_tap(65,top+370,top,0)==UI_KEYBOARD_CHANGED);
    assert(ui_keyboard_hint_press(50,top+210,top));
    assert(ui_keyboard_tap(50,top+210,top,0)==UI_KEYBOARD_CHANGED);
    assert(!strcmp(s->draft,"夜航西飞Q"));
    ui_keyboard_begin(&s->edit,true);
    assert(!ui_keyboard_hint_press(50,top+210,top) && ui_keyboard_hint_delay(0,900)==900);
    ui_keyboard_hold_start(610,top+365,top,0);
    assert(ui_keyboard_hold_tick(true,610,top+365,1500)==UI_KEYBOARD_CHANGED);
    assert(!strcmp(s->draft,"夜航西飞"));
}

static void test_shelf(void) {
    book_shelf_entry_t items[9]={0};
    const char *names[]={"山海经","重庆往事：长书名测试","The Moon","夜航西飞","长安十二时辰","故乡","朝花夕拾","边城","大地之上"};
    char *folders[]={"文学","历史"};
    for (int i=0;i<9;i++) {
        items[i].art_id=i+1; items[i].size=(i+1)*135072;
        strcpy(items[i].name,names[i]);
        strcpy(items[i].author,i%2?"佚名":"读书人");
        items[i].author_checked=true;
        if (i<2) snprintf(items[i].path,sizeof items[i].path,"/books/文学/%s.%s",names[i],i%2?"epub":"txt");
        else if (i<4) snprintf(items[i].path,sizeof items[i].path,"/books/历史/%s.%s",names[i],i%2?"epub":"txt");
        else snprintf(items[i].path,sizeof items[i].path,"/books/%s.%s",names[i],i%2?"epub":"txt");
    }
    items[0].favorite=items[3].favorite=true;
    items[0].recent=3; items[0].has_progress=true; items[0].pct=34;
    items[1].recent=2; items[1].has_progress=false; /* Recent without progress must not paint a badge. */
    items[2].recent=1; items[2].has_progress=true; items[2].pct=100; /* Finished book paints dark corner tab. */
    shelf_t s={.store={.root="/books",.items=items,.count=9,.folders=folders,.folder_count=2}};
    s.prefs=(shelf_settings_t){.style=SH_ACRYLIC,.progress=3};
    shelf_filter(&s);
    shelf_prepare(&s);
    /* Overlay correction is local. The E4P guard has asymmetric corners,
     * a hollow screw head and single-pixel top/bottom highlights. */
    memset(pixels,255,sizeof pixels);
    c.dirty=(mogo_rect_t){0,0,MOGO_WIDTH,MOGO_HEIGHT};
    shelf_rail((painter_t){&c,glyph},false,192);
    int rail_y=192+181;
    assert(mogo_gray(&c,210,rail_y+20)==14 && mogo_gray(&c,210,rail_y+45)==15);
    assert(mogo_gray(&c,36,rail_y+27)==6 && mogo_gray(&c,36,rail_y+25)==14);
    assert(mogo_gray(&c,36,rail_y+22)==7 && mogo_gray(&c,648,rail_y+22)==14);
    assert(mogo_gray(&c,26,rail_y+44)==15 && mogo_gray(&c,27,rail_y+44)==14);
    memset(pixels,0,sizeof pixels);
    c.dirty=(mogo_rect_t){0};
    shelf_rail((painter_t){&c,glyph},false,193);
    assert(mogo_gray(&c,200,rail_y+21)==5 && mogo_gray(&c,200,rail_y)==0);
    /* Paint over an unacknowledged full frame and a clean one. */
    memset(pixels,255,sizeof pixels);
    c.dirty=(mogo_rect_t){0,0,MOGO_WIDTH,MOGO_HEIGHT};
    shelf_draw((painter_t){&c,glyph},&s,true,false);
    assert(mogo_gray(&c,52,192)==0 && mogo_gray(&c,216,192+100)==15);
    /* Compare an unobscured pair of rows to the original 8-bit renderer,
     * independently of both shelf_pack_cover and the display nibble order. */
    uint8_t original[164*214];
    assert(book_auto_cover_render(items[0].path,items[0].name,items[0].author,164,214,original));
    for (int y=120;y<122;y++) for (int x=1;x<163;x++)
        assert(mogo_gray(&c,52+x,192+y)==(original[y*164+x]+8)/17);
    /* Recent book without has_progress keeps its top-right cover pixels intact (no fabricated badge). */
    int recent_idx=-1,finished_idx=-1;
    for (int i=0;i<9;i++) {
        if (s.store.items[i].recent==2 && !s.store.items[i].has_progress) recent_idx=i;
        if (s.store.items[i].has_progress && s.store.items[i].pct==100) finished_idx=i;
    }
    assert(recent_idx>=0 && finished_idx>=0);
    assert(book_auto_cover_render(s.store.items[recent_idx].path,s.store.items[recent_idx].name,
                                  s.store.items[recent_idx].author,164,214,original));
    int rx=36+(recent_idx%3)*208+16,ry=192+(recent_idx/3)*282;
    for (int y=2;y<28;y++) for (int x=120;x<162;x++)
        assert(mogo_gray(&c,rx+x,ry+y)==(original[y*164+x]+8)/17);
    /* Finished book draws a solid black top-right corner tab. */
    int fx=36+(finished_idx%3)*208+16,fy=192+(finished_idx/3)*282;
    assert(mogo_gray(&c,fx+162,fy+2)==0 && mogo_gray(&c,fx+155,fy+2)==0);
    memcpy(window,pixels,sizeof pixels);
    memset(pixels,255,sizeof pixels);
    c.dirty=(mogo_rect_t){0};
    shelf_draw((painter_t){&c,glyph},&s,true,false);
    assert(!memcmp(pixels,window,sizeof pixels));
    unsigned templates=0;
    for (int i=0;i<9;i++) {
        assert(s.store.covers[i].pixels && s.store.covers[i].id==items[i].art_id);
        templates|=1u<<book_auto_cover_template(items[i].path,items[i].name,items[i].author);
    }
    assert(templates==7);
    assert(s.visible==9 && s.store.items[0].favorite && s.store.items[1].favorite);
    for (int lang=0;lang<2;lang++) {
        for (int i=0;i<7;i++) {
            s.panel=(shelf_panel_t)(i<6?i:0);
            s.bulk=s.selecting=i==6;
            if (s.panel==SH_SEARCH) {
                strcpy(s.draft,"夜航西飞");
                ui_text_edit_init(&s.edit,s.draft,sizeof s.draft);
                ui_keyboard_begin(&s.edit,false);
            }
            if (s.selecting) book_shelf_select_page(items,9,0,4);
            memset(pixels,255,sizeof pixels); c.dirty=(mogo_rect_t){0};
            if (!s.selecting && (s.panel==SH_BOOKS || s.panel==SH_FOLDERS)) mogo_nav_draw(&c,1);
            shelf_draw((painter_t){&c,glyph},&s,true,lang!=0);
            assert(c.dirty.w && c.dirty.h);
            if (!lang) {
                static const char *const names_p[]={"books","folders","initials","search","detail","confirm","bulk"};
                shelf_preview(names_p[i]);
                if (s.panel==SH_SEARCH) test_key_hints(&s);
                if (!i) themed_tab(1,0);
            }
            if (s.panel==SH_SEARCH) ui_keyboard_end();
        }
        shelf_cancel(&s);
    }
    const unsigned styles[]={SH_RAIL,SH_ACRYLIC,SH_LIST,SH_NOTEPAD};
    for (unsigned i=0;i<4;i++) for (int mode=0;mode<2;mode++) {
        s.selecting=mode;
        s.prefs.style=styles[i];
        s.prefs.titles=3;
        s.prefs.progress=3;
        if (mode) { items[0].selected=true; items[2].selected=true; }
        else book_shelf_clear_selection(items,9);
        shelf_prepare(&s);
        memset(pixels,255,sizeof pixels); c.dirty=(mogo_rect_t){0};
        if (!s.selecting) mogo_nav_draw(&c,1);
        shelf_draw((painter_t){&c,glyph},&s,true,false);
        assert(c.dirty.w && c.dirty.h);
        if (styles[i]==SH_RAIL) assert(mogo_gray(&c,120,(mode?280:192)+217)==0);
        if (styles[i]==SH_NOTEPAD) assert(mogo_gray(&c,50,mode?311:305)<15);
        static const char *const s_names[]={"rail","acrylic","list","notepad"};
        char pname[32];
        snprintf(pname,sizeof pname,"%s_%s",s_names[i],mode?"select":"normal");
        shelf_preview(pname);
    }
    /* Category management panels in both languages. */
    for (int lang=0;lang<2;lang++) {
        shelf_cat_open(&s,false,false,false);
        memset(pixels,255,sizeof pixels); c.dirty=(mogo_rect_t){0};
        shelf_draw((painter_t){&c,glyph},&s,true,lang!=0);
        assert(c.dirty.w && c.dirty.h);
        if (!lang) shelf_preview("cat_list");

        strcpy(s.cat_source,"文学");
        s.panel=SH_CAT_ACTIONS;
        memset(pixels,255,sizeof pixels); c.dirty=(mogo_rect_t){0};
        shelf_draw((painter_t){&c,glyph},&s,true,lang!=0);
        assert(c.dirty.w && c.dirty.h);
        if (!lang) shelf_preview("cat_actions");

        s.panel=SH_CAT_ORDER;
        memset(pixels,255,sizeof pixels); c.dirty=(mogo_rect_t){0};
        shelf_draw((painter_t){&c,glyph},&s,true,lang!=0);
        assert(c.dirty.w && c.dirty.h);
        if (!lang) shelf_preview("cat_order");

        shelf_cat_open_books(&s,"文学",false);
        shelf_prepare(&s);
        memset(pixels,255,sizeof pixels); c.dirty=(mogo_rect_t){0};
        shelf_draw((painter_t){&c,glyph},&s,true,lang!=0);
        assert(c.dirty.w && c.dirty.h);
        if (!lang) {
            /* Verify first row cover rect (92..156) drew real cover border + pixels. */
            assert(mogo_gray(&c,92,400)==0);
            shelf_preview("cat_books");
        }

        s.panel=SH_CAT_PREVIEW;
        s.cat_plan=(shelf_plan_t){.moves=2,.error=FT_OK};
        memset(pixels,255,sizeof pixels); c.dirty=(mogo_rect_t){0};
        shelf_draw((painter_t){&c,glyph},&s,true,lang!=0);
        assert(c.dirty.w && c.dirty.h);
        if (!lang) shelf_preview("cat_preview");

        shelf_cat_open(&s,false,false,true);
        strcpy(s.cat_draft,"科幻小说");
        ui_text_edit_init(&s.cat_input,s.cat_draft,sizeof s.cat_draft);
        memset(pixels,255,sizeof pixels); c.dirty=(mogo_rect_t){0};
        shelf_draw((painter_t){&c,glyph},&s,true,lang!=0);
        assert(c.dirty.w && c.dirty.h);
        if (!lang) shelf_preview("cat_edit");
        ui_keyboard_end();
        shelf_cancel(&s);
    }
    for (int i=0;i<9;i++) mogo_free(s.store.covers[i].pixels);
    puts("PASS shelf GRAY4 grid, category menu, category manager, initials, editor, details and multi-selection in both languages");
}

static void test_files_ui(void) {
    file_hub_t hub={
        .total=64ULL<<30,.used=18400ULL<<20,.mounted=true,
        .counts={14,3,5,2,1,8}
    };
    for (int lang=0;lang<2;lang++) {
        fonts_trim_masks();
        memset(pixels,255,sizeof pixels);
        c.dirty=(mogo_rect_t){0,0,MOGO_WIDTH,MOGO_HEIGHT};
        file_hub_draw(&c,&hub,lang!=0);
        memcpy(window,pixels,sizeof pixels);
        fonts_trim_masks();
        hub_warm_t cursor={0};
        hub_warm_t prev=cursor;
        while (file_hub_warm_glyph(&cursor,lang!=0)) {
            assert(cursor.line>prev.line || (cursor.line==prev.line && cursor.offset>prev.offset));
            prev=cursor;
        }
        assert(!file_hub_warm_glyph(&cursor,lang!=0));
        assert(!memcmp(window,pixels,sizeof pixels));
        memset(pixels,255,sizeof pixels);
        file_hub_draw(&c,&hub,lang!=0);
        assert(!memcmp(window,pixels,sizeof pixels));
        memset(pixels,255,sizeof pixels); c.dirty=(mogo_rect_t){0};
        mogo_nav_draw(&c,2);
        file_hub_draw(&c,&hub,lang!=0);
        assert(c.dirty.w && c.dirty.h);
        if (!lang) { shelf_preview("file_hub"); themed_tab(2,0); }
    }
    fm_item_t entries[6]={
        {"/sdcard/books","books",0,true},
        {"/sdcard/fonts","fonts",0,true},
        {"/sdcard/pictures","pictures",0,true},
        {"/sdcard/山海经注释精校版.epub","山海经注释精校版.epub",2458624,false},
        {"/sdcard/MogoSC-Medium.ttf","MogoSC-Medium.ttf",9840120,false},
        {"/sdcard/sample_cover.png","sample_cover.png",184320,false},
    };
    file_manager_t fm={0};
    fm_open(&fm,"/sdcard",HUB_ALL);
    fm.items=entries; fm.count=6; fm.capacity=6;
    for (int lang=0;lang<2;lang++) {
        fm.view=FM_LIST; fm.delete_confirm=false; fm.message[0]=0;
        memset(pixels,255,sizeof pixels); c.dirty=(mogo_rect_t){0};
        mogo_nav_draw(&c,2);
        fm_draw((painter_t){&c,glyph},&fm,true,lang!=0);
        assert(c.dirty.w && c.dirty.h);
        if (!lang) shelf_preview("fm_list");

        fm.selected=entries[3];
        fm.view=FM_ACTIONS; fm.delete_confirm=false;
        memset(pixels,255,sizeof pixels); c.dirty=(mogo_rect_t){0};
        mogo_nav_draw(&c,2);
        fm_draw((painter_t){&c,glyph},&fm,true,lang!=0);
        assert(c.dirty.w && c.dirty.h);
        if (!lang) shelf_preview("fm_actions");

        fm.delete_confirm=true;
        memset(pixels,255,sizeof pixels); c.dirty=(mogo_rect_t){0};
        mogo_nav_draw(&c,2);
        fm_draw((painter_t){&c,glyph},&fm,true,lang!=0);
        assert(c.dirty.w && c.dirty.h);
        if (!lang) shelf_preview("fm_delete");

        fm.delete_confirm=false;
        fm.view=FM_RENAME;
        strcpy(fm.editor,"山海经注释精校版");
        strcpy(fm.editor_ext,".epub");
        ui_text_edit_init(&fm.edit,fm.editor,sizeof fm.editor);
        ui_keyboard_begin(&fm.edit,false);
        memset(pixels,255,sizeof pixels); c.dirty=(mogo_rect_t){0};
        mogo_nav_draw(&c,2);
        fm_draw((painter_t){&c,glyph},&fm,true,lang!=0);
        assert(c.dirty.w && c.dirty.h);
        if (!lang) shelf_preview("fm_rename");
        ui_keyboard_end();

        fm.view=FM_MOVE; fm.count=3;
        memset(pixels,255,sizeof pixels); c.dirty=(mogo_rect_t){0};
        mogo_nav_draw(&c,2);
        fm_draw((painter_t){&c,glyph},&fm,true,lang!=0);
        assert(c.dirty.w && c.dirty.h);
        if (!lang) shelf_preview("fm_move");
        fm.count=6;
    }
    fm.items=NULL; fm.count=fm.capacity=0;
    puts("PASS files GRAY4 hub, file list, long-press action sheet, delete confirm, rename editor and move picker in both languages");
}

static void test_energy(void) {
    for (int n=7;n<=24;n+=17) for (int en=0;en<2;en++) {
        power_point_t points[25];
        power_view_t v={.points=points,.count=n,.length=n,.measured=true,.zone_minutes=480};
        uint32_t step=n==7?86400:3600;
        for (int i=0;i<=n;i++) {
            unsigned utc=1797868800u-(n-i)*step;
            int level=96-(i%5)*8;
            points[i]=(power_point_t){utc,level,i%5==4,i==3,0};
            if (!i) continue;
            int delta=level-points[i-1].level;
            unsigned used=delta<0 && i!=3?-delta:0;
            v.period[i-1]=(power_period_t){utc-step,utc,points[i-1].level,level,used,delta>0?delta:0,
                                            i==3?delta:0,i==3,i!=3};
            v.used+=used;
        }
        v.live=points[n]; v.level=v.live.level;
        assert(mogo_canvas_init(&c,pixels,sizeof pixels));
        ui_power_usage_draw(&c,&v,n-1,false,en);
        assert(mogo_gray(&c,100,194)<15 && mogo_gray(&c,118,648)<15);
        c.dirty=(mogo_rect_t){0};
        mogo_fill(&c,(mogo_rect_t){0,428,WIDTH,656},15);
        ui_power_usage_draw(&c,&v,2,true,en);
        assert(c.dirty.w && c.dirty.y>=428 && c.dirty.y+c.dirty.h<=1084);
        memcpy(window,pixels,sizeof window);
        memset(pixels,255,sizeof pixels);
        ui_power_usage_draw(&c,&v,2,false,en);
        assert(!memcmp(window,pixels,sizeof pixels));
    }
    for (int en=0;en<2;en++) {
        power_diagnostic_t d={0};
        memset(pixels,255,sizeof pixels);
        ui_power_diagnostic_draw(&c,&d,-1,0,en);
        memcpy(window,pixels,sizeof pixels);
        d=(power_diagnostic_t){.ready=true,.read_s=184,.read_idle_s=126,.read_returns=460,
            .read_pct=99,.read_mv=4130,.lock_pct=98,.lock_mv=4120,.lock_s=301,.standby_mode=STANDBY_60,
            .before_mv=4119,.wake_mv=4121,.attempts=1,.delay_s=61,.sleep_s=239,.tf_off=true,
            .entered=true,.deep_returns=3,.timer_wakes=2,
            .lock_key=true,.lock_frame_ok=true,.lock_queue_ms=15,.lock_paint_ms=98,.lock_present_ms=782};
        c.dirty=(mogo_rect_t){0};
        ui_power_diagnostic_draw(&c,&d,98,4114,en);
        assert(c.dirty.h && c.dirty.y>=UI_POWER_USAGE_CONTENT_TOP &&
               c.dirty.y+c.dirty.h<=UI_POWER_USAGE_CONTENT_BOTTOM && memcmp(window,pixels,sizeof pixels));
        shelf_preview(en?"power-sleep-en":"power-sleep");
        memcpy(window,pixels,sizeof pixels);
        d.entered=false; d.block=PD_GUARD; d.resets=4; d.error=-2;
        ui_power_diagnostic_draw(&c,&d,-1,0,en);
        assert(memcmp(window,pixels,sizeof pixels));
    }
    puts("PASS native energy charts, 24 hours and 7 days, both languages, partial and full frames match");
}

static void test_baseline_glyphs(void) {
    const uint32_t cps[]={0x673a,0x68b0,0x5e08,'g',0xff0c,0x1f600,0x10ffff};
    const unsigned flags[]={0,UI_GLYPH_BOLD,UI_GLYPH_ITALIC,0};
    for (unsigned aa=0;aa<=2;aa++) for (unsigned mode=0;mode<4;mode++) {
        fonts_set_aa(aa);
        int ink=mode&1?15:1, paper=mode&1?0:15, weight=mode==3?-6:0;
        mogo_canvas_t a={.bits=window}, b={.bits=pixels,.dirty={0,0,WIDTH,HEIGHT}};
        memset(window,paper*17,sizeof window);
        memset(pixels,paper*17,sizeof pixels);
        for (unsigned i=0;i<sizeof cps/sizeof *cps;i++) {
            int x=i?i*77:-6, y=115+i, px=30+5*i;
            ui_glyph_metrics_t ref={0},got={0};
            ui_text_glyph_styled(NULL,0,0,cps[i],px,ink,paper,true,weight,flags[mode],&ref);
            ui_glyph_metrics_t again={0};
            assert(ui_text_glyph_styled(NULL,0,0,cps[i],px,ink,paper,true,weight,flags[mode],&again)==ref.advance);
            assert(!memcmp(&again,&ref,sizeof ref));
            int advance=ui_text_glyph_styled(&a,x,y-ref.ascent,cps[i],px,ink,paper,true,weight,flags[mode],&ref);
            assert(advance==ui_text_glyph_styled(&b,x,y,cps[i],px,ink,paper,true,weight,
                                                   flags[mode]|UI_GLYPH_BASELINE,&got));
            assert(!memcmp(&ref,&got,sizeof ref));
        }
        assert(!memcmp(window,pixels,sizeof pixels));
    }
    fonts_set_aa(0);
    puts("PASS single-pass baseline, clipped and column-major glyphs vs measured pixel writes");
}

static void test_mask_reuse(void) {
    /* Exercise the same masks and system measurements on different paper,
     * across spaces, dashboard_bounds, and ring wrap eviction. */
    for (int pass=0;pass<3;pass++) {
        if (pass==2) for (unsigned px=40;px<=78;px+=2)
            for (unsigned cp=33;cp<=126;cp++)
                dashboard_glyph(&c,0,0,cp,px,0,15);
        memset(pixels,255,sizeof pixels);
        int top=1000,bottom=-1000;
        for (int i=0;i<10;i++) {
            unsigned cp=i>=8?' ':(i%2?0x58a8:'X'),px=i<4?30:36;
            int ink=(i&2)?15:0;
            ui_ink_t b0={0},b1={0};
            int w0=ui_text_glyph(NULL,0,0,cp,px,ink,15-ink,false,&b0);
            int w1=ui_text_glyph(NULL,0,0,cp,px,ink,15-ink,false,&b1);
            assert(w0>0 && w0==w1 && !memcmp(&b0,&b1,sizeof b0));
            assert(w0==dashboard_glyph(&c,48*i,100,cp,px,ink,15-ink));
            dashboard_bounds(cp,px,&top,&bottom);
        }
        static int ref_top,ref_bottom;
        if (!pass) { memcpy(window,pixels,sizeof pixels); ref_top=top; ref_bottom=bottom; }
        else assert(!memcmp(window,pixels,sizeof pixels) && top==ref_top && bottom==ref_bottom);
    }
    /* Reader chrome glyphs live in chrome_masks and survive reader_masks wraparound. */
    extern bool fonts_chrome_cached(uint32_t cp,unsigned px);
    fonts_trim_masks();
    assert(!fonts_chrome_cached(0x58a8,28));
    memset(pixels,255,sizeof pixels);
    int cw=ui_text_glyph(&c,20,20,0x58a8,28,0,15,true,NULL);
    assert(cw>0 && fonts_chrome_cached(0x58a8,28));
    memcpy(window,pixels,sizeof pixels);
    for (int i=0;i<600;i++)
        ui_text_glyph_styled(&c,20,60,0x4e00u+(unsigned)i,44,0,15,true,0,0,NULL);
    assert(fonts_chrome_cached(0x58a8,28));
    memset(pixels,255,sizeof pixels);
    assert(ui_text_glyph(&c,20,20,0x58a8,28,0,15,true,NULL)==cw);
    assert(!memcmp(window,pixels,sizeof pixels));
    /* Both large pools can shed space while the reader is idle. Exercise
     * compaction before wrap, after wrap, and after overwriting old masks. */
    extern unsigned fonts_mask_capacity(bool reader);
    extern bool fonts_reader_cached(uint32_t cp,unsigned px,uint32_t generation);
    for (unsigned pass=0;pass<3;pass++) {
        fonts_trim_masks();
        ui_text_glyph(&c,20,20,0x58a8,28,0,15,true,NULL);
        for (unsigned i=0;i<pass*500;i++) {
            ui_text_glyph_styled(&c,0,0,0x4e00+i,48,0,15,true,0,0,NULL);
            ui_text_glyph_styled(&c,0,0,0x4e00+i,39,0,15,false,0,0,NULL);
        }
        for (int after=0;after<=1;after++) {
            memset(pixels,255,sizeof pixels);
            for (unsigned i=0;i<40;i++) {
                int x=20+64*(i%10), y=120+150*(i/10);
                ui_text_glyph_styled(&c,x,y,0x5800+i,48,0,15,true,0,0,NULL);
                ui_text_glyph_styled(&c,x,y+60,0x5800+i,39,0,15,false,0,0,NULL);
            }
            ui_text_glyph_styled(&c,100,90,0x58a8,48,0,15,true,0,0,NULL);
            if (after) { assert(!memcmp(window,pixels,sizeof pixels)); break; }
            const font_source_t *src=fonts_source(FONT_READER);
            uint32_t generation=src?src->id.generation:0;
            assert(fonts_reader_cached(0x58a8,48,generation));
            memcpy(window,pixels,sizeof pixels);
            fonts_reclaim_masks(2u*1024*1024);
            assert(fonts_mask_capacity(true)==640u*1024 && fonts_mask_capacity(false)==384u*1024);
            mogo_host_available=2u*1024*1024-1;
            fonts_reclaim_masks(2u*1024*1024);
            mogo_host_available=SIZE_MAX;
            assert(fonts_mask_capacity(true)==256u*1024 && fonts_mask_capacity(false)==96u*1024);
            assert(fonts_chrome_cached(0x58a8,28) && fonts_reader_cached(0x58a8,48,generation));
            assert(!fonts_reader_cached(0x58a8,48,generation+1));
        }
    }
    puts("PASS native glyph reuse, mask ring compaction, hot glyphs, chrome and generations");
}

void test_transfer(mogo_canvas_t *);
void test_settings(mogo_canvas_t *);
void epic_scale_cases(void);
int main(int argc,char **argv)
{
    assert(argc==3);
    epic_scale_cases();
    test_pack();
    test_patterns();
    FILE *f=fopen(argv[1],"rb");
    assert(f && fread(&header,sizeof header,1,f)==1 && system_font_header_valid(&header));
    assert(fread(font,1,header.packed_bytes,f)==header.packed_bytes);
    fclose(f);
    assert(native_font_init());
    test_baseline_glyphs();
    fonts_trim_masks();
    test_baseline_glyphs();
    uint32_t sample[]={0x58,0x58a8,0x4e91,0x82af,0x9605,0x8bfb,0x3002};
    for (unsigned size=0;size<3;size++) for (unsigned i=0;i<sizeof sample/sizeof sample[0];i++) {
        memset(pixels,255,sizeof pixels);
        c.dirty=(mogo_rect_t){0};
        int width=glyph(NULL,0,0,sample[i],size,0,15);
        assert(width>0 && width==glyph(&c,32,64,sample[i],size,0,15));
        assert(c.dirty.w>0 && c.dirty.h>0 && c.dirty.x>20 && c.dirty.y>=55 && c.dirty.y<120);
    }
    test_nav(argv[2]);
    test_theme_render();
    test_transfer(&c);
    test_settings(&c);
    test_shared_status();
    test_chrome_gap();
    test_reader_chrome();
    test_controls();
    test_annotations();
    test_shelf();
    test_files_ui();
    test_wallpaper();
    test_gallery();
    test_clock();
    test_calendar();
    test_home_header();
    test_dashboard();
    test_weather();
    test_typography();
    test_journal();
    test_energy();
    test_power_dialog();
    test_mask_reuse();
    puts("PASS native Mogo SC glyph measurement and GRAY4 drawing");
}
