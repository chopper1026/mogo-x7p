// SPDX-License-Identifier: GPL-3.0-only
bool storage_info(storage_volume_t v,storage_info_t *info) {
    assert(v==STORAGE_SD);
    *info=(storage_info_t){true,64ull<<30,23ull<<30};
    return true;
}
static void touch_file(const char *path,const char *body) {
    FILE *f=fopen(path,"wb");
    assert(f && fputs(body,f)>=0 && !fclose(f));
}
static void file_hub_regression(void) {
    assert(!mkdir("files-hub",0700) && !chdir("files-hub") && !mkdir("card",0700));
    int counts[HUB_SHORTCUT_COUNT];
    assert(file_hub_scan_counts("card",counts));
    assert(!file_hub_scan_counts(NULL,counts));
    file_manager_t fm={0};
    for (int i=0;i<HUB_SHORTCUT_COUNT;i++) {
        assert(counts[i]==0);
        fm_open(&fm,"card",HUB_BOOKS+i);
        fm_scan(&fm,true,false);
        assert(!fm.count && !*fm.message && access(fm.dir,F_OK)!=0);
    }
    fm_open(&fm,"card",HUB_ALL);
    fm_scan(&fm,true,false);
    assert(!fm.count && !*fm.message);
    strcpy(fm.dir,"card/removed");
    fm_scan(&fm,true,true);
    assert(!fm.count && *fm.message);
    fm_release(&fm);
    assert(storage_mkdirs(BOOK_ROOT "/Cat1"));
    assert(storage_mkdirs("card/fonts") && storage_mkdirs("card/pictures/wallpapers") &&
           storage_mkdirs("card/pictures/covers") && storage_mkdirs("card/pictures/backgrounds"));
    touch_file(BOOK_ROOT "/Alpha.txt","hello world");
    touch_file(BOOK_ROOT "/Cat1/Beta.epub","epub");
    touch_file("card/fonts/Demo.ttf","ttf");
    touch_file("card/pictures/wallpapers/w1.png","png");
    touch_file("card/pictures/covers/c1.jpg","jpg");
    touch_file("card/pictures/backgrounds/b1.png","png");
    parked=exporting=fail_card=fail_save=fail_display=false;
    has_layout=has_walls=has_recent=has_art=false;
    assert(home_create()); home_process();
    home_t *h=active;
    bool ready=h->deck.ready;
    h->deck.ready=true;
    now+=600;
    touch_bridge(false);
    ++now;
    touch_sample(200,1100);
    assert(!warm_tabs(h) && !h->hub_warm.offset);
    native_poll();
    assert(!warm_tabs(h) && !h->hub_warm.offset);
    touch_lift(); native_poll();
    assert(warm_tabs(h) && h->hub_warm.offset);
    h->deck.ready=ready;
    tap(426,1160);
    assert(h->hub && h->files_home.total==(64ull<<30));
    /* Verify E4P shortcut counts: 2 books (root + 1 subfolder), 1 font, 1 wall, 1 cover, 1 bg, 3 pictures total. */
    assert(h->files_home.counts[0]==2 && h->files_home.counts[1]==1 &&
           h->files_home.counts[2]==1 && h->files_home.counts[3]==1 &&
           h->files_home.counts[4]==1 && h->files_home.counts[5]==3);
    assert(h->counts_volume==volume_revision && h->counts_session==session);
    uint32_t old_volume=volume_revision;
    tap(75,1160);
    touch_file(BOOK_ROOT "/new.txt","extra");
    ++volume_revision;
    unsigned checks=0;
    assert(!file_hub_probe_counts("card",counts,cancel_probe,&checks) && checks==8);
    assert(h->files_home.counts[0]==2 && h->counts_volume==old_volume);
    h->refresh_counts=true;
    h->background_pending=true;
    assert(!warm_file_counts(h) && h->refresh_counts);
    h->background_pending=false;
    idle_probe_t expired={h,now-150};
    assert(stop_count_probe(&expired));
    assert(warm_file_counts(h) && !h->refresh_counts);
    assert(h->files_home.counts[0]==3 && h->counts_volume==volume_revision);
    h->refresh_counts=true;
    assert(!warm_file_counts(h) && !h->refresh_counts);
    tap(426,1160);
    assert(h->counts_volume!=old_volume && h->files_home.counts[0]==3);
    assert(!remove(BOOK_ROOT "/new.txt"));
    ++volume_revision;
    tap(75,1160); tap(426,1160);
    assert(h->files_home.counts[0]==2);
    assert(file_hub_hit(548,284)==HUB_USB && file_hub_hit(238,284)==HUB_NONE);
    tap(130,286); assert(opened_page==N_WIFI_TRANSFER);
    tap(340,286); assert(opened_page==N_HOTSPOT);
    tap(630,286); assert(opened_page==N_USB);
    tap(130,286); assert(opened_page==N_WIFI_TRANSFER);
    tap(260,420);
    assert(h->view==READ_SYNC && h->sync.view.phase==SYNC_MENU && !home_frame_ready());
    tap(458,329); assert(h->sync.hotspot);
    tap(274,852); assert(opened_page==N_TRANSFER);
    tap(121,330); assert(!h->sync.hotspot);
    tap(274,852); assert(opened_page==N_WIFI);
    tap(65,110); assert(h->view==SHELF && h->hub);
    tap(540,286); assert(opened_page==N_USB);
    /* Tap Books shortcut -> enters full secondary file manager (FM_LIST). */
    tap(158,567); assert(!h->hub && !strcmp(h->folder,BOOK_ROOT) && h->fm.view==FM_LIST && h->fm.count==2);
    /* Sorted: row 0 = Cat1 (dir), row 1 = Alpha.txt (file). Long-press row 1 -> FM_ACTIONS sheet! */
    touch(N_DOWN,200,340); touch(N_HOLD,200,340); touch(N_UP,200,340);
    assert(h->fm.view==FM_ACTIONS && !strcmp(h->fm.selected.name,"Alpha.txt"));
    /* Copy (button 1 at 498,698) -> creates "Alpha 副本.txt" / "Alpha copy.txt". */
    tap(498,698); assert(h->fm.view==FM_ACTIONS);
    assert(!access(BOOK_ROOT "/Alpha 副本.txt",F_OK));
    /* Rename (button 0 at 186,698) -> FM_RENAME with locked .txt extension. */
    tap(186,698); assert(h->fm.view==FM_RENAME && !strcmp(h->fm.editor_ext,".txt"));
    h->fm.editor[0]=0; h->fm.edit.cursor=0;
    assert(ui_text_edit_insert(&h->fm.edit,"Gamma"));
    tap(620,107); /* Done -> renames Alpha.txt to Gamma.txt and returns to FM_ACTIONS */
    assert(h->fm.view==FM_ACTIONS && !strcmp(h->fm.selected.name,"Gamma.txt"));
    assert(access(BOOK_ROOT "/Alpha.txt",F_OK)!=0 && !access(BOOK_ROOT "/Gamma.txt",F_OK));
    /* Move (button 2 at 186,820) -> FM_MOVE starting at card root, enter books -> Cat1 -> Move here. */
    tap(186,820); assert(h->fm.view==FM_MOVE && !strcmp(h->fm.dir,STORAGE_SD_ROOT));
    /* Row 0 is books (dirs sorted: books, fonts, pictures). */
    tap(200,250); assert(!strcmp(h->fm.dir,BOOK_ROOT));
    tap(200,250); assert(!strcmp(h->fm.dir,BOOK_ROOT "/Cat1"));
    tap(500,913); /* Move here */
    assert(h->fm.view==FM_LIST && !access(BOOK_ROOT "/Cat1/Gamma.txt",F_OK));
    /* Long-press row 1 (Alpha 副本.txt) -> Delete (button 3 at 498,820) -> Confirm (495,826). */
    touch(N_DOWN,200,340); touch(N_HOLD,200,340); touch(N_UP,200,340);
    assert(h->fm.view==FM_ACTIONS);
    tap(498,820); assert(h->fm.delete_confirm);
    assert(!remove("card/fonts/Demo.ttf") && !rmdir("card/fonts"));
    tap(495,826); assert(h->fm.view==FM_LIST && access(BOOK_ROOT "/Alpha 副本.txt",F_OK)!=0);
    assert(access("card/fonts",F_OK)!=0);
    /* Return to hub -> counts refreshed (still 2 books: Beta.epub + Gamma.txt inside Cat1). */
    tap(66,120); assert(h->hub && h->files_home.counts[0]==2);
    tap(485,784); assert(!h->hub && !strcmp(h->folder,"card/pictures/covers"));
    shelf_go_back(); assert(h->hub);
    tap(230,1010); assert(!h->hub && !strcmp(h->folder,"card"));
    tap(66,120); assert(h->hub);
    close_home(); assert(!chdir(".."));
    puts("PASS file hub, shortcut counts, file manager, long-press actions (rename/copy/move/delete), transfer routes and reading sync");
}
