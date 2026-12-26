// SPDX-License-Identifier: GPL-3.0-only
static void chrome_regression(void) {
    chrome_config_t c=chrome_defaults(false);
    assert(chrome_valid(&c) && !chrome_needs_pages(&c,false) && chrome_needs_pages(&c,true));
    assert(chrome_body(&c).top==89 && chrome_body(&c).bottom==1195);
    assert(chrome_hit(57,163)==CH_NONE && chrome_hit(58,163)==CH_SELECT && chrome_hit(238,163)==CH_NONE);
    assert(chrome_hit(647,1199)==CH_PROGRESS && chrome_hit(648,1199)==CH_NONE);
    for (int i=0;i<2;i++) {
        while (chrome_update(&c,CH_HEIGHT+2*i,0)) assert(chrome_valid(&c));
        assert(c.height[i]==(i?41:40));
        while (chrome_update(&c,CH_HEIGHT+2*i+1,0)) assert(chrome_valid(&c));
        assert(c.height[i]==(i?121:144));
    }
    assert(!chrome_update(&c,CH_NONE,0) && !chrome_update(&c,CH_PROGRESS,6));
    assert(!mkdir("bars",0700) && !chdir("bars") && storage_mkdirs(BOOK_ROOT));
    const char *path=BOOK_ROOT "/远山.上卷.txt";
    FILE *f=fopen(path,"wb");
    assert(f);
    for (int i=0;i<1200;i++) assert(fputs("大海深处 page 1. 跨窗口分页。\r\n",f)>=0);
    assert(!fclose(f));
    has_recent=has_prefs=has_layout=has_walls=has_days=has_art=fail_save=fail_display=exporting=parked=writing=false;
    memset(&legacy,0,sizeof legacy);
    sample=(lock_face_t){.valid=true,.hour=14,.minute=57,.charge={.percent=75}};
    assert(home_create()); home_process();
    home_t *h=active;
    assert(load(h,path,(mogo_position_t){0},true)); home_process();
    assert(!strcmp(bars_data(h,false).title,"远山.上卷"));
    assert(!strcmp(bars_data(h,true).title,"远山.上卷") && !strcmp(h->settings.books->path,path));
    assert(h->map.body.top==89 && h->map.body.bottom==1195 && !h->pages.step);
    wifi_online=true; tick_reader(5000);
    assert(h->bar_status.wifi && damage.y+damage.h<=80);
    unsigned wifi_frames=frames;
    bluetooth_on=true; tick_reader(5000);
    assert(h->bar_status.bluetooth && frames==wifi_frames+1 && damage.w && damage.y+damage.h<=80);
    bluetooth_on=false; tick_reader(5000);
    assert(!h->bar_status.bluetooth && frames==wifi_frames+2 && damage.w && damage.y+damage.h<=80);
    wifi_online=false;
    tap(580,500);
    uint32_t position=h->book->progress.pos.offset;
    assert(position && !h->src.resident && h->src.end>16384);
    drag(342,1190,342,960); tap(475,1150); tap(342,550);
    assert(h->controls.panel==RC_PAGE_SETTINGS);
    fail_save=true; tap(340,665); assert(h->typography.current.bars.status);
    fail_save=false; tap(340,665); assert(!h->typography.current.bars.status);
    tap(340,784);
    assert(h->controls.panel==RC_CHROME && h->bar_slot==0);
    for (int i=0;i<6;i++) {
        tap(144+i%3*194,i<3?192:390);
        assert(h->bar_slot==(unsigned)i);
    }
    unsigned bar_writes=format_writes;
    int choices[]={SLOT_TITLE,SLOT_CHAPTER,SLOT_PAGE,SLOT_CLOCK,SLOT_DATE,SLOT_PERCENT,
                   SLOT_BATTERY,SLOT_ICON,SLOT_BOTH,SLOT_BLANK,SLOT_COMBINED};
    for (int i=0;i<SLOT_COUNT;i++) {
        tap(95+i%3*208,575+i/3*80);
        assert(menu_format(h)->bars.items[5]==choices[i]);
    }
    tap(160,950); tap(160,1050); tap(608,950); tap(433,1050);
    now+=FORMAT_IDLE_MS+1; home_process();
    const chrome_config_t *draft=&menu_format(h)->bars;
    assert(draft->visible[0] && draft->visible[1] && draft->height[0]==88 && draft->height[1]==49);
    assert(h->format_pending && format_writes==bar_writes);
    home_pause();
    assert(h->paused && !h->format_pending && format_writes==bar_writes+1);
    home_resume(); home_process();
    assert(h->controls.panel==RC_CHROME && h->typography.current.bars.items[5]==SLOT_COMBINED);
    tap(550,55);
    assert(menu_format(h)->bars.items[5]==SLOT_BOTH);
    fail_save=true; tap(62,57); fail_save=false;
    assert(!h->format_pending && h->typography.current.bars.items[5]==SLOT_COMBINED);
    tap(340,784); tap(550,55);
    assert(!menu_format(h)->bars.status && menu_format(h)->bars.items[5]==SLOT_BOTH &&
           chrome_body(&menu_format(h)->bars).bottom==1126);
    tap(340,1150);
    assert(!menu_format(h)->bars.progress && chrome_body(&menu_format(h)->bars).bottom==1145);
    tap(62,57); assert(h->controls.panel==RC_PAGE_SETTINGS);
    assert(!h->format_pending && format_writes==bar_writes+3 && !h->typography.current.bars.progress);
    tap(330,259); assert(h->controls.panel==RC_BODY && h->book->progress.pos.offset==position);
    assert(h->map.body.top==80 && h->map.body.bottom==1145 &&
           h->map.cells[0].y>=80 && h->map.cells[0].y<120);
    tap(560,50); tap(570,1170);
    assert(h->controls.panel==RC_BODY && h->book->progress.pos.offset==position);
    /* Engine provides immediate exact chapter pagination. */
    assert(h->engine.valid);
    assert(h->engine.page_count>10);
    assert(h->shown_page==2);
    unsigned total=h->engine.page_count;
    for (unsigned i=2;i<total;i++) {
        tap(570,550);
        assert(h->shown_page==i+1 && h->engine.page_offsets[i]==h->book->progress.pos.offset);
    }
    assert(h->page.more && h->page.next.chapter==1 && h->page.next.offset==h->src.end);
    tap(96,550); assert(h->shown_page==total-1);
    reader_pages_t *p=&h->pages;
    reader_pages_clear(p);
    unsigned rp=0;
    for (unsigned i=0;i<32 && !rp;i++)
        rp=reader_pages_query(p,h->book,&h->src,(mogo_position_t){0},book_type(h),glyph,16);
    assert(rp==1);
    chrome_config_t saved=h->typography.current.bars;
    h->controls.timer.active=true;
    tick_reader(2250);
    unsigned last=frames;
    sample.minute++; tick_reader(3000);
    assert(frames==last+1 && damage.y+damage.h<=80);
    tick_reader(5000);
    assert(h->shown_page==total && h->page.next.chapter==1);
    h->controls.timer.active=false;
    sample.charge.charging=true; tick_reader(5250);
    assert(h->bar_status.face.charge.charging);
    unsigned before_total=h->engine.page_count;
    h->typography.current.bars.height[0]=144; h->dirty=true; home_process();
    assert(h->engine.valid && h->engine.page_count>=before_total && h->shown_page==h->engine.page_index+1);
    reader_pages_clear(p);
    exporting=true;
    assert(!reader_pages_query(p,h->book,&h->src,h->book->progress.pos,book_type(h),glyph,2) && !p->seen);
    exporting=false;
    while (h->engine.chapter_index==0 && h->engine.page_index+1<h->engine.page_count) tap(570,550);
    tap(570,550); home_process();
    assert(h->shown_page==1 && h->engine.chapter_index==1 && h->engine.page_count==1 && !h->page.more);
    // One newline per page isolates sparse lookup from font metrics.
    static char lines[20003];
    memset(lines,'\n',sizeof lines);
    mogo_page_source_t resident={.bytes=lines,.len=sizeof lines,.end=sizeof lines,.chapters=1,.resident=true};
    mogo_type_t small={.body={0,78}};
    assert(reader_pages_query(p,h->book,&resident,(mogo_position_t){0},small,glyph,sizeof lines)==1);
    assert(p->step==4 && p->total==sizeof lines && p->capacity==8192);
    unsigned offsets[]={19999,38,128,3,0,20002};
    for (unsigned i=0;i<sizeof offsets/sizeof *offsets;i++) {
        unsigned page=0;
        for (unsigned j=0;j<4 && !page;j++)
            page=reader_pages_query(p,h->book,&resident,(mogo_position_t){0,offsets[i]},small,glyph,1);
        assert(page==offsets[i]+1);
    }
    session++; home_process(); assert(!h->book && !p->samples);
    close_home();
    assert(home_create() && !memcmp(&active->typography.current.bars,&saved,sizeof saved));
    close_home();
    saved.items[5]=SLOT_COUNT; assert(!chrome_valid(&saved));
    reader_format_t corrupt_bars={.bars=saved,.size=2};
    assert(storage_record_save(FORMAT_FILE,FORMAT_MAGIC,2,&corrupt_bars,sizeof corrupt_bars));
    c=chrome_defaults(false);
    assert(home_create() && !memcmp(&active->typography.current.bars,&c,sizeof c));
    close_home();
    assert(storage_record_save(FORMAT_FILE,FORMAT_MAGIC,1,&corrupt_bars,offsetof(reader_format_t,bars)));
    assert(home_create() && active->settings.size==2 && !memcmp(&active->typography.current.bars,&c,sizeof c));
    home_process();
    assert(load(active,path,(mogo_position_t){0},true)); home_process();
    for (unsigned i=0;i<2;i++) active->controls.input.keys[i][RC_HOLD]=RC_NONE;
    drag(342,1190,342,960); tap(606,1150); tap(300,1152);
    assert(!home_reader_active() && !active->book);
    close_home();
    puts("PASS reader bars: six slots, layout, chapter counts, clock, auto turn, storage handoff and rollback");
}
