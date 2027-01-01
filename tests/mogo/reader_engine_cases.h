// SPDX-FileCopyrightText: 2026 chopper1026
// SPDX-License-Identifier: GPL-3.0-only
// 中文：阅读引擎桥接、脚注/内链返回、真正向后翻页、竖排、新排版面板与词典弹层回归测试。
// English: Regression tests for reader_engine bridge, footnotes/links/return, true backward turns, vertical layout, new panels, and dictionary sheet.
#include "book/palm_reader.h"

static void check_listen_text(home_t *h) {
    char buf[LISTEN_BYTES+1];
    reader_text_t text;
    uint32_t index=h->engine.page_index;
    assert(listen_text(h,buf,false,&text) && text.length);
    buf[text.length]=0;
    assert(tts_text_speakable(buf,text.length) && !strstr(buf,"<html") && !strstr(buf,"<body"));
    assert(h->engine.page_index==index);
}

static bool stop_neighbor(void *ctx) {
    unsigned *polls = ctx;
    return ++*polls >= 3;
}

static bool never_stop(void *ctx) { (void)ctx; return false; }
static void cursor_regression(void) {
    for (unsigned i=0;i<3;i++) {
        const char *path=i==2?"bad-cursor.zip":"cursor.zip";
        re_zip_archive_t *zip=NULL;
        assert(re_zip_open_metadata(path,&zip)==MOGO_OK);
        int id=re_zip_find(zip,i?"stored":"deflated");
        size_t size=re_zip_entry_size(zip,id);
        assert(size==256*257);
        uint8_t *buf=mogo_alloc(size);
        re_zip_cursor_t *read=NULL;
        unsigned polls=0;
        assert(re_zip_park(zip));
        assert(!re_zip_park(zip));
        assert(!re_zip_resume_idle(zip,"missing-archive",stop_neighbor,&polls));
        polls=0;
        assert(re_zip_resume_idle(zip,path,stop_neighbor,&polls));
        assert(re_zip_extract(zip,id,buf,size)!=MOGO_OK && re_zip_was_interrupted(zip));
        assert(re_zip_park(zip) && !re_zip_was_interrupted(zip));
        assert(re_zip_resume_idle(zip,path,never_stop,NULL));
        assert(re_zip_extract(zip,id,buf,size)==(i==2?MOGO_ERR_INVALID_CRC:MOGO_OK));
        polls=0;
        assert(buf && re_zip_cursor_begin(zip,id,buf,size,&read,stop_neighbor,&polls)==MOGO_ERR_NOT_FINISHED);
        re_zip_close(zip);
        polls=0;
        assert(re_zip_cursor_resume(read,path,stop_neighbor,&polls)==MOGO_ERR_NOT_FINISHED);
        assert(re_zip_cursor_resume(read,path,NULL,NULL)==(i==2?MOGO_ERR_INVALID_CRC:MOGO_OK));
        if (i!=2) for (size_t k=0;k<size;k++) assert(buf[k]==(uint8_t)k);
        re_zip_cursor_free(read);
        mogo_free(buf);
    }
}

static bool find_link_point(const reader_engine_t *eng, int *out_x, int *out_y) {
    const re_page_t *page = re_chapter_page(&eng->chapter, eng->page_index);
    if (!page) page = eng->materialized.page;
    if (!page || !re_page_hit_count(page)) return false;
    int ox = active->typography.current.font_px ? active->typography.current.margin_left : reader_margin(active->typography.current.margin);
    int oy = (eng->body.bottom ? eng->body.top : READER_TOP) +
             (active->typography.current.font_px ? active->typography.current.margin_top : 0);
    for (int y = 4; y < 1000; y += 8) {
        for (int x = 4; x < 640; x += 8) {
            if (re_page_hit(page, x, y)) {
                *out_x = ox + x;
                *out_y = oy + y;
                return true;
            }
        }
    }
    return false;
}

static bool find_link_point_after(const reader_engine_t *eng, uint32_t skip_link, int *out_x, int *out_y) {
    const re_page_t *page = re_chapter_page(&eng->chapter, eng->page_index);
    if (!page) page = eng->materialized.page;
    if (!page) return false;
    int ox = active->typography.current.font_px ? active->typography.current.margin_left : reader_margin(active->typography.current.margin);
    int oy = (eng->body.bottom ? eng->body.top : READER_TOP) +
             (active->typography.current.font_px ? active->typography.current.margin_top : 0);
    for (int y = 4; y < 1000; y += 8) {
        for (int x = 4; x < 640; x += 8) {
            uint32_t hit = re_page_hit(page, x, y);
            if (hit && hit != skip_link) {
                *out_x = ox + x;
                *out_y = oy + y;
                return true;
            }
        }
    }
    return false;
}

static void assert_close_frame(void) {
    assert(active->closing && !active->book && active->days_dirty);
    during_frame=NULL;
}

static void prime_png_regression(const char *path) {
    home_t *h=active;
    strcpy(h->settings.books->path,path);
    now+=1500;
    for (unsigned trial=0;trial<4;trial++) {
        unsigned initial=frames,prior_writes=writes;
        h->primed_recent=false;
        unsigned limit=1100;
        while (!h->reopen.art) {
            assert(--limit && home_warm_reader());
            assert(!h->reopen.images.used);
        }
        assert(!h->engine.edge.art && !h->engine.valid && !h->reopen.text);
        assert(home_warm_reader() && h->reopen.art && !h->reopen.images.used);
        assert(frames==initial && writes==prior_writes && !h->book);
        if (!trial) {
            home_touch(N_DOWN,(point_t){1,1});
            home_touch(N_CANCEL,(point_t){1,1});
            assert(!h->reopen.art);
            home_process();  /* Redraw the canceled press before the next idle attempt. */
            now+=1500;
        } else if (trial==1) {
            ++file_revision;
            (void)home_warm_reader();
            assert(!h->reopen.index);
        } else if (trial==2) {
            mogo_host_available=2u*1024*1024-1;
            home_process();
            mogo_host_available=SIZE_MAX;
        } else {
            while (h->reopen.art) {
                assert(--limit && !h->reopen.images.used);
                (void)home_warm_reader();
            }
            assert(h->reopen.images.used && h->reopen.images.item[0].data);
            assert(frames==initial && writes==prior_writes && !h->book);
        }
        assert(!h->reopen.art && (trial==3 || !h->reopen.images.used));
        discard_reopen(h);
    }
    h->primed_recent=false;
    h->settings.books->path[0]=0;
}

static void reopen_regression(const char *path) {
    home_t *h=active;
    unsigned polls=0;
    re_zip_archive_t *z=NULL;
    assert(re_zip_open_idle(path,&z,stop_neighbor,&polls)!=MOGO_OK && !z && polls>=3);
    strcpy(h->settings.books->path,path);
    now+=1500;
    unsigned initial=frames, prior_writes=writes;
    h->pressed=true;
    assert(!home_warm_reader() && !h->primed_recent);
    h->pressed=false;
    assert(home_warm_reader() && h->reopen.index && !h->book);
    unsigned limit=1100;
    while (home_warm_reader()) assert(--limit);
    assert(!h->reopen.text && h->reopen.images.used && !h->engine.valid);
    assert(frames==initial && writes==prior_writes && !h->book && !h->position_pending);
    book_epub_t *index=h->reopen.index;
    const void *pixels=h->reopen.images.item[0].data;
    assert(pixels && load(h,path,(mogo_position_t){0},true));
    home_process();
    assert(h->src.epub==index && !h->reopen.index && h->engine.images.item[0].data==pixels);
    assert(h->engine.valid && h->engine.page_index==0);
    size_t bytes=MOGO_PIXELS/2;
    uint8_t *first=malloc(bytes);
    assert(first);
    memcpy(first,h->c.bits,bytes);
    h->days_dirty=true;
    during_frame=assert_close_frame;
    home_navigate(true);
    home_process();
    assert(!during_frame && !h->days_dirty && !h->closing && h->view==DASHBOARD);
    assert(h->reopen.index==index && h->reopen.images.item[0].data==pixels && !h->src.epub);
    assert(load(h,path,(mogo_position_t){0},true));
    home_process();
    assert(h->src.epub==index && h->engine.images.item[0].data==pixels);
    assert(!memcmp(first,h->c.bits,bytes));
    h->days_dirty=true;
    home_navigate(true);
    fail_display=true;
    home_process();
    assert(!h->closing && h->display_failed && !h->days_dirty);
    fail_display=false;
    home_process();
    reading_state_t *s=reading_state_open(path,PRIVATE_ROOT,STORAGE_SD_ROOT,h->session);
    assert(can_reopen(&h->reopen,s));
    ++s->session;
    assert(!can_reopen(&h->reopen,s));
    --s->session;
    ++file_revision;
    assert(!can_reopen(&h->reopen,s));
    reading_state_release(s);
    home_trim_cache();
    assert(!h->reopen.index && !h->reopen.images.used);
    assert(load(h,path,(mogo_position_t){0},true));
    home_process();
    assert(!memcmp(first,h->c.bits,bytes));
    free(first);
    /* Still under pressure after the engine has been released. */
    mogo_host_available=3u*1024*1024-1;
    home_navigate(true);
    home_process();
    assert(!h->reopen.index && !h->reopen.images.used && !h->engine.valid);
    mogo_host_available=SIZE_MAX;
}

static void scan_priority_regression(re_zip_archive_t *zip) {
    reader_engine_t e={ .is_epub=true, .chapter_index=1, .chapter_count=3, .page_count=12 };
    assert(!plan_scan_edge(&e,false,true)); /* No cold directory read on open. */
    e.warm_zip=zip;
    assert(plan_scan_edge(&e,false,true));
    for (unsigned reverse=0;reverse<2;reverse++) {
        for (unsigned n=1;n<=12;n++) {
            e.page_count=n;
            for (unsigned left=0;left<n;left++) {
                e.page_index=reverse ? left : n-1-left;
                bool near=n>=3 && (!e.page_index || e.page_index+1==n);
                assert(boundary_backward(&e,reverse)==(near ? !e.page_index : (bool)reverse));
                assert(plan_scan_edge(&e,reverse,false)==(left<=1));
                assert(e.edge.index==(reverse ? 0u : 2u));
            }
        }
    }
    e.page_index=1;
    e.edge.tried=true;
    e.edge.attempt_page=e.page_index;
    assert(!plan_scan_edge(&e,true,false));
    e.chapter_index=0;
    e.page_index=0;
    assert(!boundary_backward(&e,false));
    assert(!plan_scan_edge(&e,true,false));
    e.chapter_index=2;
    e.page_index=e.page_count-1;
    assert(boundary_backward(&e,true));
    assert(!plan_scan_edge(&e,false,false));
}

static void sparse_contents_regression(void) {
    const char *path="sparse.epub";
    mogo_page_source_t src={0};
    mogo_position_t pos={0};
    assert(mogo_read_source(&src,path,&pos)==MOGO_OK && src.chapters==9 && mogo_toc_count(&src)==7);
    const unsigned chapters[]={0,1,2,3,6,7,8};
    for (unsigned i=0;i<7;i++) {
        assert(mogo_read_entry(&src,path,&pos,i)==MOGO_OK);
        assert(pos.chapter==chapters[i] && mogo_toc_selected(&src,pos)==i);
        assert(mogo_toc_level(&src,i)==(pos.chapter%3!=0));
        if (pos.chapter%3) assert(pos.offset>0);
    }
    reader_engine_t *engine=calloc(1,sizeof(*engine));
    mogo_type_t type={.font_px=57,.line_pct=130,.margin_left=28,.margin_right=28};
    assert(engine && reader_engine_load(engine,path,&src,&pos,&type,NULL,0,false));
    assert(re_chapter_pending(&engine->chapter) && engine->page_count==8);
    for (unsigned page=1;page<=18;page++) {
        assert(reader_engine_step_page(engine,path,&src,1,&type,NULL,&pos));
        assert(engine->page_index==page && pos.chapter==8 && pos.offset<reader_engine_page_end_offset(engine));
    }
    assert(reader_engine_paginate(engine,&type,NULL,RE_CHAPTER_PAGE_LIMIT,NULL,NULL));
    uint32_t count=engine->page_count;
    assert(!re_chapter_pending(&engine->chapter) && count>18);
    assert(count>104);
    uint32_t generation=engine->generation;
    mogo_position_t target={pos.chapter,engine->page_offsets[102]};
    assert(!reader_engine_seek_cached(engine,path,&src,target,&type,NULL,1));
    assert(reader_engine_seek_cached(engine,path,&src,target,&type,NULL,0));
    assert(engine->generation==generation && engine->page_index==102 && engine->materialized.page);
    const re_page_t *previous=engine->materialized.page;
    /* A long chapter can have room for the next view before submission
     * but less than 2 MiB while the panel holds its histogram. */
    size_t before_scan=2572516;
    mogo_host_available=1709248;
    assert(!reader_engine_warm_adjacent(engine,&type,NULL,0,false,before_scan));
    assert(!engine->ahead.page);
    mogo_host_available=SIZE_MAX;
    reader_engine_prepare_open(engine,&type,NULL,0);
    assert(engine->preview);
    mogo_host_available=1709248;
    assert(!reader_engine_warm_adjacent(engine,&type,NULL,0,false,0));
    assert(!reader_engine_warm_adjacent(engine,&type,NULL,0,false,2u*1024u*1024u));
    mogo_host_available=RE_ARENA_READER_RESERVE+512u*1024u+RE_ARENA_REPLAY_PAGE_BUDGET-1;
    assert(!reader_engine_warm_adjacent(engine,&type,NULL,0,false,before_scan));
    assert(!engine->ahead.page);
    mogo_host_available=1643652;
    while (reader_engine_warm_adjacent(engine,&type,NULL,0,false,before_scan)) {}
    assert(engine->ahead.page && engine->ahead_index==103);
    const re_page_t *prepared=engine->ahead.page;
    mogo_host_available=SIZE_MAX;
    assert(reader_engine_step_page(engine,path,&src,1,&type,NULL,NULL));
    assert(engine->materialized.page==prepared);
    while (reader_engine_warm_adjacent(engine,&type,NULL,0,false,0)) {}
    assert(reader_engine_step_page(engine,path,&src,-1,&type,NULL,NULL));
    assert(engine->page_index==102 && engine->materialized.page==previous);
    assert(reader_engine_seek_cached(engine,path,&src,pos,&type,NULL,0) && engine->page_index==18);
    /* Progress slider landing beyond the retained prefix. Both choices
     * must be available without any extra live preview slot. */
    uint8_t *pair_pixels=mogo_alloc(MOGO_PIXELS/2);
    mogo_page_map_t *pair_map=mogo_calloc(1,sizeof(*pair_map));
    mogo_canvas_t pair_canvas;
    assert(pair_pixels && pair_map && mogo_canvas_init(&pair_canvas,pair_pixels,MOGO_PIXELS/2));
    for (int dir=-1;dir<=1;dir+=2) {
        reader_engine_drop_preview(engine);
        assert(reader_engine_seek_cached(engine,path,&src,target,&type,NULL,0));
        assert(engine->seek_pair && !reader_engine_warm_seek_back(engine,&type,NULL,0));
        while (reader_engine_warm_adjacent(engine,&type,NULL,0,false,0)) {}
        struct reader_preview *next_preview=engine->preview;
        mogo_host_available=2u*1024*1024-1;
        assert(!reader_engine_warm_seek_back(engine,&type,NULL,0) && engine->seek_pair);
        mogo_host_available=SIZE_MAX;
        while (reader_engine_warm_seek_back(engine,&type,NULL,0)) {}
        assert(!engine->seek_pair && engine->preview==next_preview && engine->page_index==102);
        assert(engine->ahead.page && engine->ahead_index==103);
        assert(engine->behind.page && engine->behind_index==101);
        assert(reader_engine_step_page(engine,path,&src,dir,&type,NULL,NULL));
        assert(reader_engine_use_preview(engine,&pair_canvas,0,NULL,0,pair_map));
        assert(engine->page_index==(uint32_t)(102+dir) && pair_map->count);
        assert(reader_engine_seek_cached(engine,path,&src,pos,&type,NULL,0));
    }
    /* Build an independent second view, interrupt or finish its replay, then
     * compare the promoted frame and every selection coordinate with cold paint. */
    uint8_t *cold_pixels=mogo_alloc(MOGO_PIXELS/2);
    mogo_page_map_t *cold_map=mogo_calloc(1,sizeof(*cold_map));
    assert(cold_pixels && cold_map);
    for (unsigned origin=72;origin<=100;origin+=28)
    for (int dir=-1;dir<=1;dir+=2) for (int complete=0;complete<=1;complete++) {
        bool back=dir<0;
        reader_engine_drop_preview(engine);
        assert(reader_engine_goto_page(engine,path,&src,origin,&type,NULL,NULL));
        assert(!reader_engine_warm_lookahead(engine,&type,NULL,0,back));
        while (reader_engine_warm_adjacent(engine,&type,NULL,0,back,0)) {}
        struct reader_preview *first=engine->preview;
        mogo_host_available=2u*1024*1024;
        assert(!reader_engine_warm_lookahead(engine,&type,NULL,0,back) && !engine->lookahead);
        mogo_host_available=SIZE_MAX;
        assert(reader_engine_warm_lookahead(engine,&type,NULL,0,back));
        if (complete) while (reader_engine_warm_lookahead(engine,&type,NULL,0,back)) {}
        struct reader_preview *second=engine->lookahead;
        const re_page_t *predicted=engine->lookahead_view.page;
        assert(second && engine->preview==first && engine->page_index==origin);
        assert((predicted!=NULL)==(origin==100));
        assert(reader_engine_step_page(engine,path,&src,dir,&type,NULL,NULL));
        assert(reader_engine_use_preview(engine,&pair_canvas,0,NULL,0,pair_map));
        assert(!engine->lookahead && !engine->lookahead_view.page && engine->preview==second);
        assert((!predicted || engine->ahead.page==predicted) && engine->recent[0]==first);
        assert(reader_engine_step_page(engine,path,&src,dir,&type,NULL,NULL));
        assert(engine->materialized.page==predicted);
        mogo_canvas_t cold_canvas;
        assert(mogo_canvas_init(&cold_canvas,cold_pixels,MOGO_PIXELS/2));
        assert(mogo_canvas_init(&pair_canvas,pair_pixels,MOGO_PIXELS/2));
        memset(pair_map,0,sizeof(*pair_map));
        memset(cold_map,0,sizeof(*cold_map));
        assert(reader_engine_paint(engine,&cold_canvas,&type,NULL,false,cold_map));
        assert(reader_engine_use_preview(engine,&pair_canvas,0,NULL,0,pair_map));
        assert(!memcmp(cold_pixels,pair_pixels,MOGO_PIXELS/2) && !memcmp(cold_map,pair_map,sizeof(*pair_map)));
        assert(engine->recent[1]==first);
        while (reader_engine_warm_adjacent(engine,&type,NULL,0,back,0)) {}
        assert(reader_engine_warm_lookahead(engine,&type,NULL,0,back));
        if (complete) {
            mogo_host_available=2u*1024u*1024u;
            assert(reader_engine_reserve_space(engine) && !engine->lookahead && !engine->lookahead_view.page);
            mogo_host_available=SIZE_MAX;
            assert(!reader_engine_warm_lookahead(engine,&type,NULL,0,back) && !engine->lookahead);
        }
        assert(reader_engine_step_page(engine,path,&src,-dir,&type,NULL,NULL));
        assert(!engine->lookahead && !engine->lookahead_view.page);
        assert(reader_engine_use_preview(engine,&pair_canvas,0,NULL,0,pair_map) && engine->recent[0]==first);
    }
    mogo_free(cold_map);
    mogo_free(cold_pixels);
    puts("PASS two-page prediction, interruption, cold pixels/maps, reversal and pressure");
    mogo_free(pair_map);
    mogo_free(pair_pixels);
    assert(reader_engine_load(engine,path,&src,&target,&type,NULL,0,false));
    assert(engine->page_index==102 && reader_engine_page_start_offset(engine)==target.offset);
    assert(engine->page_count>103 && engine->page_count<=count);
    assert(reader_engine_load(engine,path,&src,&pos,&type,NULL,0,false) && engine->page_index==18);
    assert(reader_engine_load(engine,path,&src,&pos,&type,NULL,0,true) && engine->page_index==count-1);
    assert(!reader_engine_step_page(engine,path,&src,1,&type,NULL,&pos));
    reader_engine_reset(engine);
    pos=(mogo_position_t){7,0};
    assert(mogo_read_source(&src,path,&pos)==MOGO_OK);
    reader_engine_init(engine,engine_decode_art);
    type.vertical=true;
    assert(reader_engine_load(engine,path,&src,&pos,&type,NULL,0,false));
    assert(engine->vertical && re_chapter_pending(&engine->chapter) && engine->page_count==8);
    assert(reader_engine_paginate(engine,&type,NULL,RE_CHAPTER_PAGE_LIMIT,NULL,NULL));
    assert(engine->page_count>110);
    for (uint32_t i=1;i<engine->page_count;++i) {
        assert(engine->page_offsets[i]>=engine->page_offsets[i-1] && engine->page_offsets[i]<=src.len);
    }
    reader_engine_clear_images(engine);
    bool decoded=false;
    for (unsigned i=100;i<110 && !decoded;++i) {
        assert(reader_engine_goto_page(engine,path,&src,i,&type,NULL,&pos));
        assert(engine->materialized.page);
        if (re_page_has_images(engine->materialized.page)) {
            assert(engine->images.used);
            decoded=true;
        }
    }
    assert(decoded);
    reader_engine_reset(engine);
    free(engine);
    mogo_source_close(&src);
}

static unsigned adjacent_decodes;
static bool counted_decode(const uint8_t *data,size_t n,uint8_t **gray,unsigned *w,unsigned *h) {
    ++adjacent_decodes;
    return engine_decode_art(data,n,gray,w,h);
}
static bool stop_at_cursor(void *ctx) {
    return reader_engine_art_reading(ctx);
}

/* Restore on the text immediately after a PNG, then turn back before
 * extraction, during decoding, after publication and after cancellation. */
static void adjacent_art_regression(const char *path) {
    reader_engine_t *e=calloc(1,sizeof(*e));
    mogo_type_t type={.font_px=57,.line_pct=130,.margin_left=28,.margin_right=28};
    mogo_page_source_t src={0};
    mogo_position_t pos={1,0};
    assert(e && mogo_read_source(&src,path,&pos)==MOGO_OK);
    uint8_t reference[1024];
    size_t bytes=0;
    for (unsigned trial=0;trial<5;trial++) {
        reader_engine_init(e,counted_decode);
        pos.offset=trial?src.len/2:0;
        assert(reader_engine_load(e,path,&src,&pos,&type,NULL,0,false));
        assert(e->page_count>3 && e->warm_zip);
        if (!trial) {
            bytes=e->images.used;
            assert(bytes && bytes<=sizeof reference && e->images.item[0].data);
            memcpy(reference,e->images.item[0].data,bytes);
            reader_engine_reset(e);
            continue;
        }
        assert(reader_engine_goto_page(e,path,&src,1,&type,NULL,NULL));
        assert(!e->images.used && reader_engine_art_pending(e,false) && !e->art_target);
        mogo_host_available=2u*1024*1024;
        reader_engine_read_art(e,&src,never_stop,NULL);
        assert(!e->adjacent_art && reader_engine_art_pending(e,true));
        mogo_host_available=SIZE_MAX;
        reader_engine_read_art(e,&src,stop_at_cursor,e);
        assert(reader_engine_art_reading(e) && !e->images.used && e->warm_zip);
        if (trial==4) {
            reader_engine_clear_images(e);
            assert(!e->adjacent_art && !e->warm_zip && !e->images.used);
            reader_engine_reset(e);
            continue;
        }
        if (trial>1) {
            reader_engine_read_art(e,&src,never_stop,NULL);
            assert(e->adjacent_art && !reader_engine_art_reading(e));
            reader_engine_step_art(&e->adjacent_art,&e->images);
            assert(e->adjacent_art && !e->images.used);
            if (trial==3) {
                unsigned steps=0;
                while (e->adjacent_art) {
                    reader_engine_step_art(&e->adjacent_art,&e->images);
                    assert(++steps<512);
                }
                assert(steps>=126);
                assert(e->images.used==bytes && !reader_engine_art_pending(e,true));
            }
        }
        /* No fallback decode may be required for any handoff. */
        adjacent_decodes=0;
        assert(reader_engine_step_page(e,path,&src,-1,&type,NULL,NULL));
        assert(!adjacent_decodes && !e->page_index && !e->adjacent_art && e->images.used==bytes);
        assert(!memcmp(reference,e->images.item[0].data,bytes));
        reader_engine_reset(e);
    }
    /* A distant chapter cannot consume the only reverse bitmap when the
     * display histogram leaves 2111360 bytes (TURN 35). */
    reader_engine_init(e,engine_decode_art);
    pos.offset=0;
    assert(reader_engine_load(e,path,&src,&pos,&type,NULL,0,false));
    assert(e->page_count>=6 && !re_chapter_progressive(&e->chapter));
    uint8_t *pixels=mogo_alloc(MOGO_PIXELS/2);
    mogo_page_map_t *map=mogo_calloc(1,sizeof(*map));
    mogo_canvas_t canvas;
    assert(pixels && map && mogo_canvas_init(&canvas,pixels,MOGO_PIXELS/2));
    for (unsigned i=1;i<=2;i++) {
        while (reader_engine_warm_adjacent(e,&type,NULL,0,false,0)) {}
        assert(reader_engine_step_page(e,path,&src,1,&type,NULL,NULL));
        assert(reader_engine_use_preview(e,&canvas,0,NULL,0,map));
    }
    struct reader_preview *reverse=e->recent[1];
    assert(reverse && !e->preview);
    mogo_host_available=2974628;
    assert(reader_engine_reserve_space(e) && e->preview);
    mogo_host_available=2111360;
    while (reader_engine_warm_adjacent(e,&type,NULL,0,false,2974628)) {}
    reader_engine_warm_neighbor(e,&src,2,&type,NULL,never_stop,NULL);
    assert(e->recent[1]==reverse);
    mogo_host_available=SIZE_MAX;
    assert(reader_engine_step_page(e,path,&src,-1,&type,NULL,NULL));
    assert(reader_engine_use_preview(e,&canvas,0,NULL,0,map));
    assert(e->recent[0]==reverse);
    mogo_free(map);
    mogo_free(pixels);
    reader_engine_reset(e);
    mogo_source_close(&src);
    free(e);
}

static bool stop_boundary_read(void *ctx) {
    return reader_engine_edge_stage(ctx)==2;
}

enum boundary_case { BOUNDARY_WAIT, BOUNDARY_SCAN, BOUNDARY_BROKEN };
static void boundary_art_regression(const char *path,enum boundary_case trial) {
    reader_engine_t *e=calloc(1,sizeof(*e));
    mogo_type_t type={.font_px=57,.line_pct=130,.margin_left=28,.margin_right=28};
    mogo_page_source_t src={0};
    mogo_position_t pos={0};
    assert(e && mogo_read_source(&src,path,&pos)==MOGO_OK);
    reader_engine_init(e,counted_decode);
    assert(reader_engine_load(e,path,&src,&pos,&type,NULL,0,false) && e->warm_zip);
    assert(reader_engine_goto_page(e,path,&src,e->page_count-1,&type,NULL,NULL));
    if (trial==BOUNDARY_SCAN) {
        /* A missing destination slot must never evict live pixels. */
        assert(e->images.used);
        uint8_t *visible=e->images.item[0].data;
        size_t limit=e->images.limit_bytes;
        e->images.limit_bytes=e->images.used;
        ++e->images.item[0].key.resource;
        reader_engine_warm_neighbor(e,&src,1,&type,NULL,never_stop,NULL);
        assert(e->edge.art_block==ART_FULL && !reader_engine_edge_needs_io(e));
        assert(e->images.item[0].data==visible && !e->edge.art_done);
        e->images.limit_bytes=limit;
        reader_engine_reset(e);
        pos=(mogo_position_t){0};
        assert(reader_engine_load(e,path,&src,&pos,&type,NULL,0,false));
        assert(reader_engine_goto_page(e,path,&src,e->page_count-1,&type,NULL,NULL));
    }
    re_img_cache_reset(&e->images);
    adjacent_decodes=0;
    mogo_host_available=3231440;
    reader_engine_warm_neighbor(e,&src,1,&type,NULL,never_stop,NULL);
    assert(e->edge.boundary && e->warm_zip);
    if (trial==BOUNDARY_BROKEN) {
        unsigned limit=RE_PAINT_COMMAND_LIMIT;
        while (reader_engine_warm_boundary(e,&type,NULL,0)) assert(--limit);
        assert(!e->edge.art_done && !e->images.used && e->edge.art_block==ART_FAILED);
        assert(!reader_engine_edge_needs_io(e));
        mogo_host_available=SIZE_MAX;
        reader_engine_reset(e);
        mogo_source_close(&src);
        free(e);
        return;
    }
    if (trial==BOUNDARY_WAIT) {
        assert(!e->edge.art && !e->edge.art_done && e->edge.art_block==ART_WAIT);
        size_t gate=e->edge.art_retry_free;
        assert(gate>3231440 && gate<4045176);
        mogo_host_available=gate-1;
        assert(!reader_engine_edge_needs_io(e));
        reader_engine_warm_neighbor(e,&src,1,&type,NULL,never_stop,NULL);
        assert(e->edge.art_retry_free==gate && !e->edge.art);
        mogo_host_available=4045176;
        assert(reader_engine_edge_needs_io(e));
        reader_engine_warm_neighbor(e,&src,1,&type,NULL,stop_boundary_read,e);
        assert(reader_engine_edge_stage(e)==2 && reader_engine_edge_needs_io(e));
    } else {
        assert(reader_engine_edge_stage(e)==3 && !reader_engine_edge_needs_io(e));
        unsigned limit=RE_PAINT_COMMAND_LIMIT;
        while (reader_engine_warm_boundary(e,&type,NULL,0)) assert(--limit);
        assert(e->images.used && reader_engine_edge_stage(e)==5);
    }
    assert(e->edge.art_done && !e->edge.art_block && !e->edge.art_retry_free);
    mogo_host_available=SIZE_MAX;
    pos.chapter=1;
    assert(reader_engine_cross(e,path,&src,&pos,&type,NULL,0,false));
    assert(!adjacent_decodes && e->chapter_index==1 && e->images.used);
    reader_engine_reset(e);
    mogo_source_close(&src);
    free(e);
}

static void listen_chapter_regression(void) {
    extern atomic_uint test_requests;
    const char *path=BOOK_ROOT "/listen.txt";
    FILE *f=fopen(path,"wb");
    assert(f && fputs("第一章 起点\n这一章没有句号\n第二章 新的一天\n",f)>=0);
    for (unsigned i=0;i<250;i++) assert(fputs("清晨，门外传来了脚步声。",f)>=0);
    assert(!fclose(f));
    assert(home_create());
    home_process();
    home_t *h=active;
    assert(load(h,path,(mogo_position_t){0},true));
    home_process();
    assert(h->engine.is_txt && h->engine.page_count==1 && h->src.chapters==2);
    char preview[LISTEN_BYTES],page[LISTEN_BYTES];
    reader_text_t ahead={.bytes=preview,.cap=sizeof preview},actual;
    mogo_type_t type=book_type(h);
    mogo_host_available=2u*1024u*1024u;
    assert(!reader_engine_chapter_text(&h->engine,&h->src,&type,&h->typography.current,
                                       &ahead,never_stop,NULL));
    mogo_host_available=SIZE_MAX;
    assert(reader_engine_chapter_text(&h->engine,&h->src,&type,&h->typography.current,
                                      &ahead,never_stop,NULL) && ahead.length && !ahead.more);
    assert(!h->engine.chapter_index && !h->book->progress.pos.chapter);
    // A temporarily low PSRAM reading must not block the current chapter.
    // Keep that request in flight while the reader gets one more chance.
    extern atomic_int test_http;
    test_http=-1;
    unsigned started=test_requests;
    listen_open(h);
    listen_toggle(h);
    mogo_host_available=2u*1024u*1024u;
    home_process();
    mogo_host_available=SIZE_MAX;
    assert(!listen_ui.chapter_preview && listen_ui.chapter_retry);
    for (int i=0;i<2000 && test_requests==started;i++) usleep(500);
    assert(test_requests==started+1);
    for (int i=0;i<30 && !listen_ui.chapter_preview;i++) tick_reader(100);
    assert(listen_ui.chapter_preview && !listen_ui.chapter_retry && !h->engine.chapter_index);
    listen_close(h);
    for (int i=0;i<2000 && tts_busy();i++) usleep(500);
    assert(!tts_busy());
    test_http=200;
    home_process();
    for (int timer=1;timer>=0;--timer) {
        unsigned before=test_requests;
        listen_open(h);
        if (timer) listen_timer(READER_TTS_TIMER_CHAPTER);
        listen_toggle(h);
        listen_tick(h);
        assert(listen_ui.chapter_preview==!timer);
        unsigned requests=before+(timer?1:2);
        for (int i=0;i<2000 && (!tts_turn_due() || test_requests<requests);i++) usleep(500);
        assert(tts_turn_due() && test_requests>=requests && !h->book->progress.pos.chapter);
        if (timer) assert(test_requests==before+1);
        listen_tick(h);
        assert(h->engine.chapter_index==1 && h->position_pending && !h->book->progress.pos.chapter);
        assert(listen_ui.paused==!!timer && !listen_ui.starting);
        assert(listen_text(h,page,false,&actual) && actual.length==ahead.length &&
               !memcmp(preview,page,actual.length));
        home_process();
        assert(h->book->progress.pos.chapter==1);
        if (!timer) {
            listen_tick(h);
            assert(!listen_ui.awaiting && tts_busy());
        }
        listen_close(h);
        for (int i=0;i<2000 && tts_busy();i++) usleep(500);
        assert(!tts_busy());
        if (timer) {
            assert(test_requests==before+1);
            assert(load(h,path,(mogo_position_t){0},false));
            home_process();
        }
    }
    close_home();
    assert(!remove(path));
}

static void reader_engine_alignment_regression(const char *root) {
    cursor_regression();
    sparse_contents_regression();
    assert(!mkdir("engine_align", 0700) && !chdir("engine_align") && storage_mkdirs(BOOK_ROOT));
    has_recent = has_prefs = has_layout = has_walls = has_days = has_art =
        fail_save = fail_display = fail_card = fail_export = fail_catalog = fail_ack =
        exporting = parked = writing = false;
    memset(&legacy, 0, sizeof legacy);

    listen_chapter_regression();
    has_recent=has_prefs=has_layout=has_walls=has_days=has_art=false;
    memset(&legacy,0,sizeof legacy);

    /* The progress and tools overlays can extend the sealed prefix, but
     * never move the current page, repaint or run while a finger is down. */
    const char *long_path=BOOK_ROOT "/sparse.epub";
    assert(!rename("../sparse.epub",long_path));
    assert(home_create());
    home_process();
    assert(load(active,long_path,(mogo_position_t){0},true));
    home_process();
    assert(load(active,long_path,(mogo_position_t){8,0},false));
    home_process();
    active->position_pending=active->book->turn_pending=false;
    reader_engine_t *long_book=&active->engine;
    assert(re_chapter_pending(&long_book->chapter));
    uint32_t prefix=long_book->page_count, shown=long_book->page_index;
    unsigned snapshot=frames;
    active->controls.panel=RC_TOOLS;
    active->pressed=true;
    assert(!home_warm_reader() && long_book->page_count==prefix);
    active->pressed=false;
    mogo_host_available=2u*1024u*1024u;
    assert(!home_warm_reader() && long_book->page_count==prefix);
    mogo_host_available=SIZE_MAX;
    assert(home_warm_reader() && long_book->page_count==prefix+2);
    active->controls.panel=RC_SEEK;
    assert(home_warm_reader() && long_book->page_count==prefix+4);
    assert(long_book->page_index==shown && frames==snapshot);
    close_home();
    assert(!rename(long_path,"../sparse.epub"));
    has_recent = has_prefs = has_layout = has_walls = has_days = has_art = false;

    /* Large EPUB 2 index, SVG-wrapped WebP cover, nested navigation. */
    char volumes[PATH_MAX];
    snprintf(volumes, sizeof volumes, "%s/volumes.epub", root);
    const char *book = BOOK_ROOT "/volumes.epub";
    assert(!rename(volumes, book));
    assert(home_create());
    home_process();
    reopen_regression(book);
    tap(250, 1160);
    home_process();
    assert(active->shelf.store.covers[0].embedded);
    assert(load(active, book, (mogo_position_t){0}, true));
    home_process();
    assert(active->engine.valid && active->engine.images.used > 0);
    assert(re_page_has_images(re_chapter_page(&active->engine.chapter,0)));
    assert(active->toc.count == 2401 && !strcmp(mogo_toc_label(&active->src, 0), "Volume"));
    assert(mogo_toc_level(&active->src, 2400) == 1);
    assert(!strcmp(mogo_toc_label(&active->src, 2400), "Chapter 2399"));
    assert(re_toc_view_toggle(&active->toc, 0, chapter_level) && active->toc.visible == 1);
    assert(re_toc_view_toggle(&active->toc, 0, chapter_level) && active->toc.visible == 2401);
    assert(load_target(active, book, (mogo_position_t){0}, false, 2400));
    assert(active->engine.chapter_index == 2400 && strstr(active->src.bytes, "Chapter 2399"));
    close_home();
    has_recent = has_prefs = has_layout = has_walls = has_days = has_art = false;

    /* 1. Rich EPUB: CSS, inline PNG, footnote popup, cross-chapter link + return pill. */
    char rich_src[256];
    snprintf(rich_src, sizeof rich_src, "%s/rich.epub", root);
    const char *rich_dst = BOOK_ROOT "/rich.epub";
    assert(!rename(rich_src, rich_dst));

    assert(home_create()); home_process();
    char adjacent[PATH_MAX];
    snprintf(adjacent,sizeof adjacent,"%s/adjacent.epub",root);
    adjacent_art_regression(adjacent);
    boundary_art_regression(adjacent,BOUNDARY_WAIT);
    snprintf(adjacent,sizeof adjacent,"%s/boundary.epub",root);
    boundary_art_regression(adjacent,BOUNDARY_SCAN);
    snprintf(adjacent,sizeof adjacent,"%s/broken-boundary.epub",root);
    boundary_art_regression(adjacent,BOUNDARY_BROKEN);
    prime_png_regression(rich_dst);
    assert(load(active, rich_dst, (mogo_position_t){0}, true));
    home_t *h = active;
    re_zip_archive_t *parked_zip=h->engine.warm_zip;
    assert(parked_zip);
    /* A parked ZIP only needs the actual chapter admission budget.
     * Replay the observed post-turn headroom, then both exact limits. */
    assert(h->engine.chapter_count>1 && !h->headers.slot[0]);
    h->headers.slot[0]=mogo_alloc(1);
    assert(h->headers.slot[0]);
    mogo_host_available=3u*1024*1024;
    reserve_reader_space(h);
    assert(h->headers.slot[0]);
    mogo_host_available=3086964-301008;
    reserve_reader_space(h);
    assert(h->headers.slot[0]);
    mogo_host_available=2686976;
    reserve_reader_space(h);
    assert(h->headers.slot[0]);
    /* PAGE 37 had 2909824 B left after releasing 301008 B of headers. */
    mogo_host_available=2909824-301008;
    reserve_reader_space(h);
    assert(h->headers.slot[0] && h->engine.warm_zip==parked_zip);
    mogo_host_available=2u*1024*1024;
    reserve_reader_space(h);
    assert(h->headers.slot[0]);
    --mogo_host_available;
    reserve_reader_space(h);
    assert(!h->headers.slot[0] && h->engine.warm_zip==parked_zip);
    h->engine.warm_zip=NULL;
    h->headers.slot[0]=mogo_alloc(1);
    assert(h->headers.slot[0]);
    mogo_host_available=4u*1024*1024-1;
    reserve_reader_space(h);
    assert(!h->headers.slot[0]);
    h->engine.warm_zip=parked_zip;
    mogo_host_available=SIZE_MAX;
    scan_priority_regression(parked_zip);
    mogo_type_t warm_type=book_type(h);
    mogo_host_available=2u*1024u*1024u;
    warm_edge(h,&warm_type,false,neighbor_interrupted);
    assert(!h->engine.edge.chapter.data && !h->engine.edge.tried);
    assert(h->engine.warm_zip==parked_zip);
    mogo_host_available=SIZE_MAX;
    assert(h->opening && !h->book->turn_pending && home_reader_scan_begin(&h->c));
    while (!atomic_load(&prepaint.stop)) sched_yield();
    home_reader_scan_end();
    assert(h->engine.edge.boundary && h->engine.edge.index==1 && !h->engine.chapter_index);
    assert(reader_engine_edge_stage(&h->engine)==5 && !prepaint.owner);
    assert(h->engine.warm_zip==parked_zip);
    home_process();
    assert(h->engine.valid && h->engine.is_epub && h->engine.page_count >= 1);
    check_listen_text(h);
    assert(h->map.count > 0);
    /* Embedded WOFF1 + IDPF-obfuscated @font-face font registered automatically. */
    assert(ui_text_book_font_count() == 1);

    /* Find first link (noteref #fn1) and tap it -> opens half-screen footnote popup. */
    int lx = 0, ly = 0;
    assert(find_link_point(&h->engine, &lx, &ly));
    const re_page_t *p0 = re_chapter_page(&h->engine.chapter, h->engine.page_index);
    if (!p0) p0 = h->engine.materialized.page;
    int ox = h->typography.current.margin_left;
    int oy = (h->engine.body.bottom ? h->engine.body.top : READER_TOP) + h->typography.current.margin_top;
    uint32_t fn_link = re_page_hit(p0, lx - ox, ly - oy);
    assert(fn_link != 0);
    mogo_type_t hit_type=book_type(h);
    assert(reader_engine_link_hit(&h->engine,&hit_type,lx,ly)==fn_link);
    assert(!home_turn_intent((point_t){lx,ly},(point_t){lx,ly},false));
    tap(lx, ly);
    assert(h->engine.note_open && h->engine.note_count >= 1);
    /* Dismiss footnote popup by tapping above the sheet. */
    tap(342, 120);
    assert(!h->engine.note_open);

    /* Find second link (cross-chapter jump to chapter 1 #sec2) and tap it. */
    int jx = 0, jy = 0;
    assert(find_link_point_after(&h->engine, fn_link, &jx, &jy));
    mogo_type_t neighbor_type = book_type(h);
    reader_engine_clear_images(&h->engine);
    unsigned polls = 0;
    reader_engine_warm_neighbor(&h->engine, &h->src, 1, &neighbor_type, &h->typography.current,
                                stop_neighbor, &polls);
    assert(polls >= 3 && !h->engine.edge.chapter.data && !h->engine.images.used);
    reader_engine_warm_neighbor(&h->engine, &h->src, 1, &neighbor_type, &h->typography.current,
                                neighbor_interrupted, h);
    const re_chapter_data_t *original_chapter = h->engine.chapter.data;
    const re_chapter_data_t *ready_chapter = h->engine.edge.chapter.data;
    assert(ready_chapter && h->engine.edge.art_done && !h->engine.chapter_index);
    assert(h->engine.edge.art && !h->engine.images.used);
    assert(reader_engine_warm_boundary(&h->engine, &neighbor_type, &h->typography.current, fonts_weight()));
    assert(h->engine.edge.art && !h->engine.images.used);
    unsigned steps = 0;
    while (h->engine.edge.art) {
        assert(reader_engine_warm_boundary(&h->engine, &neighbor_type, &h->typography.current, fonts_weight()));
        assert(++steps < 128);
    }
    assert(steps > 1);
    assert(re_chapter_page(&h->engine.chapter, h->engine.page_index) == p0);
    const uint8_t *shared = h->engine.images.item[0].data;
    size_t shared_bytes = h->engine.images.used;
    uint32_t age = h->engine.images.item[0].age;
    assert(shared && shared_bytes);
    tap(jx, jy);
    assert(h->book->progress.pos.chapter == 1 && h->engine.chapter_index == 1);
    assert(h->engine.chapter.data == ready_chapter && h->engine.edge.chapter.data == original_chapter);
    assert(h->engine.images.item[0].age > age && h->engine.images.item[0].data == shared);
    assert(h->engine.images.used == shared_bytes);
    assert(reader_engine_has_return(&h->engine));
    /* Tap floating "返回原处" pill to return to chapter 0. */
    mogo_rect_t pill = reader_engine_return_rect(&h->engine);
    assert(pill.w > 0 && pill.h > 0);
    tap(pill.x + pill.w / 2, pill.y + pill.h / 2);
    assert(h->book->progress.pos.chapter == 0 && h->engine.chapter_index == 0);
    assert(!reader_engine_has_return(&h->engine));
    assert(h->engine.chapter.data == original_chapter && h->engine.edge.chapter.data == ready_chapter);
    reader_engine_clear_images(&h->engine);
    assert(!h->engine.edge.chapter.data && !h->engine.edge.returning);

    /* Warm a real illustrated chapter. Both source and paint handoff must
     * preserve the old chapter on rejection, then work in both directions. */
    while (h->engine.page_index + 1 < h->engine.page_count) {
        turn(h, true); home_process();
    }
    unsigned tail_page = h->engine.page_index;
    char *tail_text = h->src.bytes;
    uint32_t tail_pixels = storage_crc32(h->c.bits, MOGO_PIXELS / 2);
    reader_engine_warm_neighbor(&h->engine, &h->src, 1, &neighbor_type, &h->typography.current,
                                neighbor_interrupted, h);
    assert(h->engine.edge.boundary && h->engine.edge.art_done && h->engine.edge.art);
    reader_engine_clear_images(&h->engine);
    assert(!h->engine.edge.art && !h->engine.edge.boundary && !h->engine.warm_zip);
    reader_engine_warm_neighbor(&h->engine, &h->src, 1, &neighbor_type, &h->typography.current,
                                neighbor_interrupted, h);
    assert(h->engine.edge.art);
    mogo_position_t entry = { .chapter = 1 };
    assert(!reader_engine_cross(&h->engine, rich_dst, &h->src, &entry, &neighbor_type,
                                &h->typography.current, h->font_gen + 1, false));
    assert(!reader_engine_cross(&h->engine, rich_dst, &h->src, &entry, &neighbor_type,
                                &h->typography.current, h->font_gen, true));
    assert(h->src.bytes == tail_text && !h->engine.chapter_index && h->engine.edge.boundary);
    unsigned remaining = RE_PAINT_COMMAND_LIMIT;
    while (reader_engine_warm_boundary(&h->engine, &neighbor_type, &h->typography.current, fonts_weight()))
        assert(--remaining);
    assert(remaining < RE_PAINT_COMMAND_LIMIT && tail_pixels == storage_crc32(h->c.bits, MOGO_PIXELS / 2));
    char expected[LISTEN_BYTES],actual[LISTEN_BYTES];
    reader_text_t ahead={.bytes=expected,.cap=sizeof expected},landed;
    assert(reader_engine_chapter_text(&h->engine,&h->src,&neighbor_type,&h->typography.current,
                                      &ahead,never_stop,NULL) && ahead.length && !ahead.more);
    assert(h->engine.page_index==tail_page && h->src.bytes==tail_text && !h->engine.chapter_index);
    turn(h, true); home_process();
    assert(listen_text(h,actual,false,&landed) && landed.length==ahead.length &&
           !memcmp(expected,actual,ahead.length));
    assert((h->engine.edge.boundary || h->engine.other.boundary) && h->engine.recent[0] && h->engine.chapter_index == 1);
    assert(h->book->progress.pos.chapter == 1 && h->src.len == strlen(h->src.bytes));
    char *head_text = h->src.bytes;
    uint32_t head_pixels = storage_crc32(h->c.bits, MOGO_PIXELS / 2);
    /* Preload the far side immediately. Reversing must still recover the
     * original chapter and pixels with no idle time between the turns. */
    assert(h->engine.warm_zip);
    mogo_host_available=3129768;
    warm_edge(h,&neighbor_type,false,neighbor_interrupted);
    mogo_host_available=SIZE_MAX;
    assert(h->engine.edge.boundary && h->engine.edge.index==2);
    assert(h->engine.other.boundary && h->engine.other.index==0 && h->engine.other.returning);
    assert(!plan_scan_edge(&h->engine,true,false));
    assert(h->engine.edge.index==0 && h->engine.edge.returning && h->engine.other.boundary);
    assert(!plan_scan_edge(&h->engine,false,false));
    assert(h->engine.edge.index==2 && h->engine.other.returning);
    turn(h, false); home_process();
    assert(!h->engine.other.chapter.data);
    assert(h->src.bytes == tail_text && h->engine.page_index == tail_page && !h->engine.chapter_index);
    assert(tail_pixels == storage_crc32(h->c.bits, MOGO_PIXELS / 2));
    turn(h, true); home_process();
    assert(head_text == h->src.bytes && head_pixels == storage_crc32(h->c.bits, MOGO_PIXELS / 2));
    turn(h, false); home_process();
    home_trim_cache();
    assert(!h->engine.edge.boundary && !h->engine.edge.chapter.data && h->src.bytes == tail_text);

    /* Cold arrival at the start of a long middle chapter. Under the
     * recorded scan pressure a speculative far chapter must yield. */
    turn(h,true); home_process();
    assert(h->engine.chapter_index==1 && !h->engine.page_index && h->engine.page_count>=3);
    reader_engine_clear_images(&h->engine);
    warm_edge(h,&neighbor_type,false,neighbor_interrupted);
    assert(h->engine.warm_zip && h->engine.edge.index==2 && h->engine.edge.chapter.data);
    mogo_host_available=2148060;
    warm_edge(h,&neighbor_type,true,neighbor_interrupted);
    assert(!h->engine.other.chapter.data && !h->engine.edge.chapter.data &&
           !h->engine.edge.tried && h->engine.warm_zip);
    mogo_host_available=SIZE_MAX;
    remaining=RE_PAINT_COMMAND_LIMIT;
    while (home_warm_reader()) assert(--remaining);
    assert(h->engine.preview && h->engine.edge.index==0 && reader_engine_edge_stage(&h->engine)==5);
    const re_chapter_data_t *back=h->engine.edge.chapter.data;
    turn(h,false); home_process();
    assert(h->engine.chapter.data==back && h->engine.page_index==tail_page);
    assert(tail_pixels==storage_crc32(h->c.bits,MOGO_PIXELS/2));

    /* 2. Title style 6 themes + size & Book display 5 toggles + persistence. */
    drag(342, 1190, 342, 960); tap(342, 1150);
    assert(h->controls.panel == RC_LAYOUT);
    tap(340, 822); /* Row 2: Title style */
    assert(h->controls.panel == RC_TITLE_STYLE);
    tap(588, 621); /* Title size +6 -> 54 */
    assert(menu_format(h)->title_size == 54);
    tap(342, 1050); /* Select slot 2 (EMBLEM) */
    assert(menu_format(h)->title_style == READER_TITLE_EMBLEM);
    tap(64, 462); /* Back to RC_LAYOUT */
    assert(h->controls.panel == RC_LAYOUT);
    tap(340, 990); /* Row 4: Book display */
    assert(h->controls.panel == RC_BOOK_DISPLAY);
    /* Toggle book_fonts (Row 1) off -> releases embedded fonts; toggle back on -> reloads. */
    tap(340, 750);
    assert(h->format_pending); now+=FORMAT_IDLE_MS; home_process();
    assert(h->typography.current.book_fonts == 0 && ui_text_book_font_count() == 0);
    tap(340, 750);
    assert(h->format_pending); now+=FORMAT_IDLE_MS; home_process();
    assert(h->typography.current.book_fonts == 1 && ui_text_book_font_count() == 1);
    uint8_t prev_bs = h->typography.current.book_styles;
    uint8_t prev_cp = h->typography.current.compact_punct;
    uint8_t prev_ti = h->typography.current.text_ink;
    tap(340, 630); /* Row 0: book_styles */
    tap(340, 870); /* Row 2: compact_punct */
    tap(340, 990); /* Row 3: text_ink */
    assert(h->format_pending && h->typography.current.book_styles == prev_bs);
    now+=FORMAT_IDLE_MS; home_process();
    assert(h->typography.current.book_styles == !prev_bs);
    assert(h->typography.current.compact_punct == !prev_cp);
    assert(h->typography.current.text_ink == !prev_ti);
    tap(64, 525); /* Back to RC_LAYOUT */
    tap(342, 200); /* Dismiss to body */
    assert(h->controls.panel == RC_BODY);

    /* 3. Vertical text toggle via RC_PAGE_SETTINGS + vertical highlight draw. */
    drag(342, 1190, 342, 960); tap(475, 1150); tap(342, 550);
    assert(h->controls.panel == RC_PAGE_SETTINGS);
    tap(340, 904); /* Row 5 (card 2): vertical text */
    assert(h->typography.current.vertical == 1 && h->engine.vertical);
    check_listen_text(h);
    tap(342, 200); /* Back to body */
    assert(h->map.count > 2);
    /* Night mode daytime-boot verification: enable dark, reboot, assert dark==0. */
    drag(342, 1190, 342, 960); tap(475, 1150); tap(342, 550); tap(302, 1144);
    assert(h->settings.dark == 1);
    close_home();
    assert(home_create()); home_process();
    assert(active->settings.dark == 0);
    assert(active->typography.current.title_style == READER_TITLE_EMBLEM);
    assert(active->typography.current.title_size == 54);
    assert(active->typography.current.vertical == 1);
    /* Restore horizontal mode for subsequent tests. */
    reader_format_t horiz = active->typography.current;
    horiz.vertical = 0;
    horiz.book_styles = 1;
    horiz.compact_punct = 1;
    horiz.text_ink = 1;
    assert(commit_format(&horiz));
    close_home();

    /* 4. True backward turn across chapter boundary with empty progress.history. */
    const char *multi_path = BOOK_ROOT "/twopart.txt";
    FILE *mf = fopen(multi_path, "wb");
    assert(mf);
    assert(fputs("第一章 起步\n", mf) >= 0);
    for (int i = 0; i < 140; i++) assert(fputs("前章段落测试内容，用来填满多页以便回翻。\n", mf) >= 0);
    assert(fputs("第二章 续篇\n后章正文。\n", mf) >= 0);
    assert(!fclose(mf));

    assert(home_create()); home_process();
    assert(load(active, multi_path, (mogo_position_t){0}, true)); home_process();
    h = active;
    assert(h->src.chapters == 2);
    unsigned ch0_pages = h->engine.page_count;
    assert(ch0_pages >= 5);
    /* The opening page must survive the first forward scan. */
    assert(h->engine.recent[0] && !h->engine.recent[1]);
    struct reader_preview *opened=h->engine.recent[0];
    assert(!home_reader_scan_begin(&h->c));
    h->position_pending = h->book->turn_pending = true;
    uint8_t old_aa = fonts_aa();
    uint32_t crc_before = storage_crc32(h->c.bits, MOGO_PIXELS / 2);
    assert(home_reader_scan_begin(&h->c));
    while (!atomic_load(&prepaint.stop)) sched_yield();
    home_reader_scan_end();
    assert(prepaint.steps && !prepaint.engine && h->engine.preview && fonts_aa() == old_aa);
    assert(!h->engine.page_index && crc_before == storage_crc32(h->c.bits, MOGO_PIXELS / 2));
    assert(h->engine.recent[0]==opened);
    reader_engine_drop_preview(&h->engine);
    h->position_pending = h->book->turn_pending = false;
    /* Run the same next page from a partial cursor and from a completed
     * preview. Compare the original cold painter, including source offsets. */
    for (int complete=0;complete<2;complete++) {
        mogo_type_t type=book_type(h);
        reader_format_t *fmt=&h->typography.current;
        mogo_position_t target=h->settings.books->pos;
        unsigned old_frames=frames;
        uint8_t *expected=mogo_alloc(MOGO_PIXELS/2), *got=mogo_alloc(MOGO_PIXELS/2);
        mogo_page_map_t *cold=mogo_calloc(1,sizeof(*cold)), *warm=mogo_calloc(1,sizeof(*warm));
        assert(expected && got && cold && warm);
        memcpy(expected,h->c.bits,MOGO_PIXELS/2);
        h->pressed=true;
        assert(!home_warm_reader() && !h->engine.preview);
        h->pressed=false;
        assert(home_warm_reader());
        if (complete) {
            unsigned limit=RE_PAINT_COMMAND_LIMIT;
            while (home_warm_reader()) assert(--limit);
        }
        assert(h->engine.preview && !h->engine.page_index && old_frames==frames);
        assert(!memcmp(expected,h->c.bits,MOGO_PIXELS/2));
        assert(reader_engine_step_page(&h->engine,multi_path,&h->src,1,&type,fmt,&target));
        mogo_canvas_t a,b;
        assert(mogo_canvas_init(&a,expected,MOGO_PIXELS/2) && mogo_canvas_init(&b,got,MOGO_PIXELS/2));
        mogo_pixel(&a,10,10,4); mogo_pixel(&b,10,10,4);
        assert(reader_engine_paint(&h->engine,&a,&type,fmt,type.dark,cold));
        assert(!reader_engine_use_preview(&h->engine,&b,HEIGHT,fmt,fonts_weight(),warm));
        assert(!reader_engine_use_preview(&h->engine,&b,11,fmt,fonts_weight()+1,warm));
        assert(reader_engine_use_preview(&h->engine,&b,11,fmt,fonts_weight(),warm));
        assert(cold->count>0 && !memcmp(expected,got,MOGO_PIXELS/2));
        assert(!memcmp(cold,warm,sizeof(*cold)));
        /* Reuse the last two pages in both directions. A turn completed in
         * the foreground must preserve exactly the same mapping on return. */
        assert(home_warm_reader());
        assert(reader_engine_step_page(&h->engine,multi_path,&h->src,1,&type,fmt,&target));
        assert(reader_engine_use_preview(&h->engine,&b,11,fmt,fonts_weight(),warm));
        assert(h->engine.recent[0] && h->engine.recent[1]);
        if (complete) {
            struct reader_preview *reverse=h->engine.recent[1];
            mogo_host_available=2366016;
            /* The host free-space override is fixed even after a free. */
            assert(!reader_engine_reserve_space(&h->engine));
            assert(h->engine.recent[0]==reverse && !h->engine.recent[1]);
            mogo_host_available=SIZE_MAX;
        }
        assert(reader_engine_step_page(&h->engine,multi_path,&h->src,-1,&type,fmt,&target));
        if (complete) {
            assert(home_warm_reader());
            unsigned limit=RE_PAINT_COMMAND_LIMIT;
            while (home_warm_reader()) assert(--limit);
        } else assert(!home_warm_reader());
        memset(warm,0,sizeof(*warm));
        assert(reader_engine_use_preview(&h->engine,&b,11,fmt,fonts_weight(),warm));
        assert(!memcmp(expected,got,MOGO_PIXELS/2) && !memcmp(cold,warm,sizeof(*cold)));
        assert(reader_engine_step_page(&h->engine,multi_path,&h->src,1,&type,fmt,&target));
        assert(reader_engine_use_preview(&h->engine,&b,11,fmt,fonts_weight(),warm));
        assert(reader_engine_step_page(&h->engine,multi_path,&h->src,-1,&type,fmt,&target));
        assert(reader_engine_step_page(&h->engine,multi_path,&h->src,-1,&type,fmt,&target));
        assert(!reader_engine_use_preview(&h->engine,&b,11,fmt,fonts_weight(),warm));
        /* After a reverse turn, a page outside the two recent slots must
         * be drawn in the correct direction during the display loan. */
        assert(reader_engine_step_page(&h->engine,multi_path,&h->src,1,&type,fmt,&target));
        h->position_pending=h->book->turn_pending=h->backward=true;
        assert(home_reader_scan_begin(&h->c));
        while (!atomic_load(&prepaint.stop)) sched_yield();
        home_reader_scan_end();
        h->position_pending=h->book->turn_pending=h->backward=false;
        assert(reader_engine_step_page(&h->engine,multi_path,&h->src,-1,&type,fmt,&target));
        assert(reader_engine_use_preview(&h->engine,&b,11,fmt,fonts_weight(),warm));
        home_trim_cache();
        assert(!h->engine.preview && !h->engine.recent[0] && !h->engine.recent[1]);
        mogo_free(expected); mogo_free(got); mogo_free(cold); mogo_free(warm);
    }
    assert(home_warm_reader());
    puts("PASS partial and complete page preview vs cold pixels, selection and source map");
    /* Only confirmed same-direction turns justify the second bitmap. */
    unsigned idle_steps=RE_PAINT_COMMAND_LIMIT;
    while (home_warm_reader()) assert(--idle_steps);
    assert(!h->consecutive_turns && !h->engine.lookahead);
    turn(h,true); home_process();
    while (home_warm_reader()) assert(--idle_steps);
    assert(h->consecutive_turns==1 && !h->engine.lookahead);
    fail_display=true;
    turn(h,true); home_process();
    assert(h->position_pending && h->consecutive_turns==1 && !home_warm_reader());
    fail_display=false;
    home_process();
    assert(!h->position_pending && h->consecutive_turns==2);
    unsigned confirmed_frames=frames;
    mogo_position_t confirmed=h->book->progress.pos;
    while (home_warm_reader()) assert(--idle_steps);
    assert(h->engine.lookahead && h->engine.lookahead_index==4 && h->engine.page_index==2);
    assert(frames==confirmed_frames && h->book->progress.pos.offset==confirmed.offset);
    turn(h,false); home_process();
    assert(h->consecutive_turns==1 && !h->engine.lookahead && h->engine.page_index==1);
    /* Jump straight to chapter 1 and clear history to prove true backward pagination. */
    jump(h, mogo_chapter_start(&h->src, 1)); home_process();
    assert(h->engine.chapter_index == 1 && !h->engine.preview && !h->consecutive_turns);
    h->book->progress.depth = 0;
    turn(h, false); home_process();
    assert(h->engine.chapter_index == 0 && h->engine.page_index == ch0_pages - 1);
    turn(h, false); home_process();
    assert(h->engine.chapter_index == 0 && h->engine.page_index == ch0_pages - 2);
    touch_bridge(true);
    /* #36 completes before the final page of chapter 0 is submitted.
     * #58 spans the first frame across a chapter, here in reverse. */
    crossing_case((turn_timing_t){240,8,-42},true);
    assert(h->engine.chapter_index==1 && !h->engine.page_index);
    assert(!home_replay_turn(1));
    reverse_crossing_case(false);
    assert(h->engine.chapter_index==1 && !h->engine.page_index);
    crossing_case((turn_timing_t){37,8,96},false);
    assert(!h->engine.chapter_index && h->engine.page_index==ch0_pages-2);
    during_frame=NULL;
    touch_bridge(false);
    close_home();

    /* 5. E4P-aligned dictionary view pagination, Chinese per-char toggle, and EN-ZH/EN-EN switch. */
    dict_view_t dv;
    dict_view_reset(&dv);
    book_dictionary_result_t res = {0};
    res.status = BOOK_DICTIONARY_OK;
    res.kind = BOOK_DICTIONARY_EN_ZH;
    strcpy(res.query, "serendipity");
    strcpy(res.reading, "ˌserənˈdɪpəti");
    size_t pos = 0;
    for (int i = 0; i < 45 && pos + 80 < sizeof res.definition; i++)
        pos += (size_t)snprintf(res.definition + pos, sizeof res.definition - pos,
                                "%d. The occurrence of finding valuable things by chance.\n", i + 1);
    dict_view_ready(&dv, &res, "serendipity", BOOK_DICTIONARY_EN_ZH, false);
    assert(dv.open && dv.next_offset > 0 && dv.offset == 0);
    mogo_canvas_t dc = {0};
    dict_view_draw(&dc, &dv, &res, false);
    assert(dict_view_step(&dv, &res, DICT_ACT_NEXT) && dv.offset > 0 && dv.depth == 1);
    assert(dict_view_step(&dv, &res, DICT_ACT_PREV) && dv.offset == 0 && dv.depth == 0);
    int bar_y = DICT_VIEW_TOP + 500;
    assert(dict_view_hit(&dv, 342, 100) == DICT_ACT_CLOSE);
    assert(dict_view_hit(&dv, 260, bar_y) == DICT_ACT_EN_ZH);
    assert(dict_view_hit(&dv, 400, bar_y) == DICT_ACT_EN_EN);
    assert(dict_view_hit(&dv, 560, bar_y) == DICT_ACT_NEXT);
    /* Chinese per-char lookup toggle. */
    book_dictionary_result_t zh = {0};
    zh.status = BOOK_DICTIONARY_OK;
    zh.kind = BOOK_DICTIONARY_CHINESE;
    strcpy(zh.query, "山水");
    strcpy(zh.definition, "山和水，泛指风景。");
    dict_view_ready(&dv, &zh, "山水", BOOK_DICTIONARY_CHINESE, false);
    assert(dv.open && dv.can_char && !dv.char_mode);
    dict_view_draw(&dc, &dv, &zh, false);
    assert(dict_view_hit(&dv, 342, bar_y) == DICT_ACT_CHAR);
    dict_view_reset(&dv);
    assert(!dv.open);

    /* 6. Multi-chapter MOBI6 with TOC + embedded PNG record (<img recindex="00001"/>). */
    char mobi_src[256];
    snprintf(mobi_src, sizeof mobi_src, "%s/rich.mobi", root);
    const char *mobi_dst = BOOK_ROOT "/rich.mobi";
    assert(!rename(mobi_src, mobi_dst));
    assert(home_create()); home_process();
    assert(load(active, mobi_dst, (mogo_position_t){0}, true)); home_process();
    h = active;
    assert(h->engine.valid && h->engine.is_palm && h->src.chapters == 2);
    check_listen_text(h);
    assert(!strcmp(mogo_chapter_title(&h->src, 0), "第一章 启程"));
    assert(!strcmp(mogo_chapter_title(&h->src, 1), "第二章 远航"));
    assert(h->engine.images.used > 0);
    turn(h, true); home_process();
    assert(h->engine.chapter_index == 1 && h->book->progress.pos.chapter == 1);
    turn(h, false); home_process();
    assert(h->engine.chapter_index == 0 && h->book->progress.pos.chapter == 0);
    close_home();
    assert(ui_text_book_font_count() == 0);

    /* 7. Real Chinese multi-character per-character ("逐字") lookup against MGDICT v1. */
    assert(storage_mkdirs(STORAGE_SD_ROOT "/dictionaries"));
    char dict_src[256];
    snprintf(dict_src, sizeof dict_src, "%s/chinese.mgdict", root);
    assert(!rename(dict_src, STORAGE_SD_ROOT "/dictionaries/chinese.mgdict"));
    const char *zh_book = BOOK_ROOT "/zhdict.txt";
    FILE *zf = fopen(zh_book, "wb");
    assert(zf && fputs("山水风景如画。\n", zf) >= 0 && !fclose(zf));
    assert(home_create()); home_process();
    assert(load(active, zh_book, (mogo_position_t){0}, true)); home_process();
    h = active;
    hold_span(0, 1); /* Select "山水" */
    assert(!strcmp(h->selection.query, "山水"));
    choose(AN_LOOKUP);
    assert(h->show_entry && h->dict_view.open && h->dict_view.can_char && !h->dict_view.char_mode);
    assert(h->entry.status == BOOK_DICTIONARY_OK && strstr(h->entry.definition, "风景"));
    /* Tap "逐字" pill -> aggregates 【山】 and 【水】 and keeps can_char active. */
    tap(342, DICT_VIEW_TOP + 500);
    assert(h->show_entry && h->dict_view.char_mode && h->dict_view.can_char);
    assert(h->entry.status == BOOK_DICTIONARY_OK &&
           strstr(h->entry.definition, "【山】") && strstr(h->entry.definition, "【水】"));
    /* Tap again -> toggles back to whole-word "山水". */
    tap(342, DICT_VIEW_TOP + 500);
    assert(h->show_entry && !h->dict_view.char_mode && strstr(h->entry.definition, "风景"));
    close_home();

    /* 8. Multi-chapter AZW3 (KF8) with FDST external CSS flow, url(kindle:embed:...) rewrite,
     *    cross-chapter <head> link preservation, and zero CSS text leakage into Flow 0. */
    char azw_src[256];
    snprintf(azw_src, sizeof azw_src, "%s/rich.azw3", root);
    const char *azw_dst = BOOK_ROOT "/rich.azw3";
    assert(!rename(azw_src, azw_dst));
    {
        char *raw = NULL;
        size_t body_len = 0;
        mogo_palm_meta_t pm = {0};
        assert(mogo_palm_load(azw_dst, &raw, &body_len, &pm) == MOGO_OK);
        assert(pm.is_kf8 && pm.flow_count == 2 && pm.flows && body_len == pm.body_len && pm.stream_len > body_len);
        assert(mogo_palm_flow_index(&pm, "kindle:flow:0001?mime=text/css", 30) == 1);
        assert(mogo_palm_flow_index(&pm, "kindle:flow:0002?mime=text/css", 30) == -1);
        char *rw = NULL;
        size_t rw_len = 0;
        const char *css_raw = raw + pm.flows[1].start;
        size_t css_len = pm.flows[1].end - pm.flows[1].start;
        assert(mogo_palm_rewrite_css(&pm, css_raw, css_len, 65536u, &rw, &rw_len) == MOGO_OK);
        assert(rw && strstr(rw, "url('mobi-3')") != NULL);
        mogo_free(rw);
        mogo_free(raw);
        mogo_palm_meta_free(&pm);
    }
    assert(home_create()); home_process();
    assert(load(active, azw_dst, (mogo_position_t){0}, true)); home_process();
    h = active;
    assert(h->engine.valid && h->engine.is_palm && h->src.chapters == 2);
    check_listen_text(h);
    assert(h->engine.images.used > 0);
    /* Chapter 0 <p class="lead"> must receive font-weight:bold from FDST flow 1 CSS. */
    {
        const re_dom_t *dom = re_chapter_dom(&h->engine.chapter);
        const re_css_styles_t *st = re_chapter_styles(&h->engine.chapter);
        bool saw_bold_lead = false;
        for (uint32_t id = 1; id < re_dom_count(dom); id++) {
            const char *cls = re_dom_attr(dom, id, "class");
            if (cls && !strcmp(cls, "lead")) {
                const re_style_t *rs = re_css_style(st, id);
                if (rs && rs->value[RE_CSS_FONT_WEIGHT] >= 600) saw_bold_lead = true;
            }
        }
        assert(saw_bold_lead);
    }
    /* Turn to chapter 1 -> must STILL receive <head><link> external CSS and must NOT contain leaked CSS text. */
    turn(h, true); home_process();
    assert(h->engine.chapter_index == 1 && h->src.bytes && !strstr(h->src.bytes, "font-weight"));
    {
        const re_dom_t *dom = re_chapter_dom(&h->engine.chapter);
        const re_css_styles_t *st = re_chapter_styles(&h->engine.chapter);
        bool saw_bold_lead = false;
        for (uint32_t id = 1; id < re_dom_count(dom); id++) {
            const char *cls = re_dom_attr(dom, id, "class");
            if (cls && !strcmp(cls, "lead")) {
                const re_style_t *rs = re_css_style(st, id);
                if (rs && rs->value[RE_CSS_FONT_WEIGHT] >= 600) saw_bold_lead = true;
            }
        }
        assert(saw_bold_lead);
    }
    close_home();

    /* 9. Custom image reading background: Settings bridge, X7P SD 4bpp cache, white-point clamp, and 4-way rotation. */
    {
        assert(storage_mkdirs(STORAGE_SD_ROOT "/pictures/backgrounds"));
        char bg_src[256];
        snprintf(bg_src, sizeof bg_src, "%s/bg_paper.png", root);
        const char *bg_file = STORAGE_SD_ROOT "/pictures/backgrounds/paper.png";
        assert(!rename(bg_src, bg_file));
        assert(home_create()); home_process();
        home_paper_bg_open();
        (void)home_paper_bg_warm();
        assert(home_paper_bg_select(0, false));
        assert(!strcmp(home_paper_bg_name(), "paper.png"));
        /* X7P per-orientation cache file must exist under .mogo-x7p/reader-bg/rot0.bin. */
        FILE *cf = fopen(STORAGE_SD_ROOT "/.mogo-x7p/reader-bg/rot0.bin", "rb");
        assert(cf != NULL); fclose(cf);
        /* Verify RAM cache reload from SD cache + landscape (rot=1) cache + compositing. */
        reader_bg_release_cache(&active->reader_bg);
        assert(reader_bg_ensure(&active->reader_bg, active->session, 0));
        assert(active->reader_bg.full && active->reader_bg.full_rotation == 0);
        assert(reader_bg_ensure(&active->reader_bg, active->session, 1));
        assert(active->reader_bg.full && active->reader_bg.full_rotation == 1);
        cf = fopen(STORAGE_SD_ROOT "/.mogo-x7p/reader-bg/rot1.bin", "rb");
        assert(cf != NULL); fclose(cf);
        /* Check both packed samples, black ink, white clamping and intermediate grays. */
        uint8_t *fb = mogo_alloc(MOGO_PIXELS / 2);
        assert(fb != NULL);
        mogo_canvas_t rc = {0};
        mogo_canvas_init(&rc, fb, MOGO_PIXELS / 2);
        for (unsigned rot = 0; rot < 4; rot++) {
            assert(reader_bg_ensure(&active->reader_bg, active->session, rot));
            rc.rotation = rot;
            int w = rot & 1 ? MOGO_HEIGHT : MOGO_WIDTH;
            int hgt = rot & 1 ? MOGO_WIDTH : MOGO_HEIGHT;
            mogo_canvas_t texture = {.bits = active->reader_bg.full, .rotation = rot};
            mogo_fill(&rc, (mogo_rect_t){0, 0, w, hgt}, 15);
            for (int i = 0; i < 16; i++) mogo_pixel(&rc, i, i, i);
            reader_bg_composite(&rc, &active->reader_bg);
            for (int i = 0; i < 16; i++)
                assert(mogo_gray(&rc, i, i) == (mogo_gray(&texture, i, i) * i + 7) / 15);
            assert(mogo_gray(&rc, w - 1, hgt - 1) == 15);
            assert(mogo_gray(&rc, 20, 20) < 15);
        }
        rc.rotation = 0;
        home_paper_bg_close();
        active->typography.current.bars = chrome_defaults(true);
        open_at(zh_book);
        h = active;
        assert(h->map.body.top == 160 && h->map.body.bottom == 1126);
        /* The left gutter stays clear of text and spans status, header, body and footer. */
        mogo_canvas_t paper = {.bits = h->reader_bg.full};
        assert(paper.bits && mogo_gray(&paper, 0, 0) < mogo_gray(&paper, 0, MOGO_HEIGHT - 1));
        assert(mogo_gray(&paper, 0, MOGO_HEIGHT - 1) < 15);
        for (int y = 0; y < MOGO_HEIGHT; ++y)
            assert(mogo_gray(&h->c, 0, y) == mogo_gray(&paper, 0, y));
        /* The unfilled track is drawn on top of the texture. */
        assert(mogo_gray(&h->c, 98, h->map.body.bottom + 8 + 28 + 8 + 3) == 11);
        unsigned before = frames;
        wifi_online = !wifi_online;
        tick_reader(5000);
        assert(frames == before + 1 && damage.w && damage.y + damage.h <= 80);
        assert(mogo_gray(&h->c, 0, 40) == mogo_gray(&paper, 0, 40));
        wifi_online = !wifi_online;
        h->settings.dark = true;
        h->dirty = true;
        home_process();
        for (int y = 0; y < MOGO_HEIGHT; ++y) assert(mogo_gray(&h->c, 0, y) == 0);
        h->settings.dark = false;
        for (unsigned kind = PAPER_GRID; kind <= PAPER_DOTS; ++kind) {
            assert(home_set_paper(kind) && !*home_paper_bg_name());
            h->dirty = true;
            home_process();
            /* Reuse the full-page pattern reference already checked against E4P in native.c. */
            mogo_fill(&rc, (mogo_rect_t){0, 0, MOGO_WIDTH, MOGO_HEIGHT}, 15);
            reader_pattern(&rc, kind, (mogo_rect_t){0, 0, MOGO_WIDTH, MOGO_HEIGHT});
            for (int y = 0; y < MOGO_HEIGHT; ++y)
                assert(mogo_gray(&h->c, 0, y) == mogo_gray(&rc, 0, y));
            assert(mogo_gray(&h->c, 98, h->map.body.bottom + 8 + 28 + 8 + 3) == 11);
        }
        mogo_free(fb);
        close_home();
    }

    puts("PASS reader_engine alignment: EPUB CSS/PNG/WOFF1-IDPF/footnote/return-stack, MOBI/AZW3 FDST-CSS+TOC+PNG, custom bg cache+4way, true backward turns, vertical layout, panels, daytime-boot, per-char dictionary");
}
