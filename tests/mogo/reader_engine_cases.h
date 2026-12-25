// SPDX-FileCopyrightText: 2026 chopper1026
// SPDX-License-Identifier: GPL-3.0-only
// 中文：阅读引擎桥接、脚注/内链返回、真正向后翻页、竖排、新排版面板与词典弹层回归测试。
// English: Regression tests for reader_engine bridge, footnotes/links/return, true backward turns, vertical layout, new panels, and dictionary sheet.
#include "book/palm_reader.h"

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
    home_navigate(true);
    home_process();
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
    assert(!plan_scan_edge(&e,true,false));
    e.chapter_index=2;
    e.page_index=e.page_count-1;
    assert(!plan_scan_edge(&e,false,false));
}

static void reader_engine_alignment_regression(const char *root) {
    cursor_regression();
    assert(!mkdir("engine_align", 0700) && !chdir("engine_align") && storage_mkdirs(BOOK_ROOT));
    has_recent = has_prefs = has_layout = has_walls = has_days = has_art =
        fail_save = fail_display = fail_card = fail_export = fail_catalog = fail_ack =
        exporting = parked = writing = false;
    memset(&legacy, 0, sizeof legacy);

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
    assert(load(active, rich_dst, (mogo_position_t){0}, true));
    home_t *h = active;
    re_zip_archive_t *parked_zip=h->engine.warm_zip;
    assert(parked_zip);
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
    turn(h, true); home_process();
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

    /* 2. Title style 6 themes + size & Book display 5 toggles + persistence. */
    drag(342, 1190, 342, 960); tap(342, 1150);
    assert(h->controls.panel == RC_LAYOUT);
    tap(340, 822); /* Row 2: Title style */
    assert(h->controls.panel == RC_TITLE_STYLE);
    tap(588, 621); /* Title size +6 -> 54 */
    assert(h->typography.current.title_size == 54);
    tap(342, 1050); /* Select slot 2 (EMBLEM) */
    assert(h->typography.current.title_style == READER_TITLE_EMBLEM);
    tap(64, 462); /* Back to RC_LAYOUT */
    assert(h->controls.panel == RC_LAYOUT);
    tap(340, 990); /* Row 4: Book display */
    assert(h->controls.panel == RC_BOOK_DISPLAY);
    /* Toggle book_fonts (Row 1) off -> releases embedded fonts; toggle back on -> reloads. */
    tap(340, 750);
    assert(h->typography.current.book_fonts == 0 && ui_text_book_font_count() == 0);
    tap(340, 750);
    assert(h->typography.current.book_fonts == 1 && ui_text_book_font_count() == 1);
    uint8_t prev_bs = h->typography.current.book_styles;
    uint8_t prev_cp = h->typography.current.compact_punct;
    uint8_t prev_ti = h->typography.current.text_ink;
    tap(340, 630); /* Row 0: book_styles */
    tap(340, 870); /* Row 2: compact_punct */
    tap(340, 990); /* Row 3: text_ink */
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
    tap(342, 200); /* Back to body */
    assert(h->map.count > 2);
    /* Night mode daytime-boot verification: enable dark, reboot, assert dark==0. */
    drag(342, 1190, 342, 960); tap(610, 1150); tap(302, 1056);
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
    for (int i = 0; i < 80; i++) assert(fputs("前章段落测试内容，用来填满多页以便回翻。\n", mf) >= 0);
    assert(fputs("第二章 续篇\n后章正文。\n", mf) >= 0);
    assert(!fclose(mf));

    assert(home_create()); home_process();
    assert(load(active, multi_path, (mogo_position_t){0}, true)); home_process();
    h = active;
    assert(h->src.chapters == 2);
    unsigned ch0_pages = h->engine.page_count;
    assert(ch0_pages >= 3);
    assert(!home_reader_scan_begin(&h->c));
    h->position_pending = h->book->turn_pending = true;
    uint8_t old_aa = fonts_aa();
    uint32_t crc_before = storage_crc32(h->c.bits, MOGO_PIXELS / 2);
    assert(home_reader_scan_begin(&h->c));
    while (!atomic_load(&prepaint.stop)) sched_yield();
    home_reader_scan_end();
    assert(prepaint.steps && !prepaint.engine && h->engine.preview && fonts_aa() == old_aa);
    assert(!h->engine.page_index && crc_before == storage_crc32(h->c.bits, MOGO_PIXELS / 2));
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
        assert(reader_engine_step_page(&h->engine,multi_path,&h->src,-1,&type,fmt,&target));
        assert(!home_warm_reader());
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
    /* Jump straight to chapter 1 and clear history to prove true backward pagination. */
    jump(h, mogo_chapter_start(&h->src, 1)); home_process();
    assert(h->engine.chapter_index == 1 && !h->engine.preview);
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
