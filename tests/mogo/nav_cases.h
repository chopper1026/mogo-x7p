// SPDX-License-Identifier: GPL-3.0-only
static void nav_regression(void) {
    for (int i=0;i<4;i++) {
        int x=i*171;
        assert(nav_tab(x,1096,x+170,1215)==i);
        assert(nav_tab(x,1095,x,1215)<0 && nav_tab(x,1112,x+171,1112)<0);
        assert(nav_tab(x,1112,x,1216)<0 && nav_tab(x,1112,x,1095)<0);
    }
    assert(nav_tab(-1,1150,0,1150)<0 && nav_tab(684,1112,683,1112)<0);
    assert(!mkdir("nav",0700) && !chdir("nav") && storage_mkdirs(BOOK_ROOT));
    has_recent=has_days=has_art=has_layout=has_walls=has_prefs=fail_save=fail_display=parked=exporting=false;
    memset(&legacy,0,sizeof legacy);
    assert(home_create()); home_process();
    dashboard_t *d=&active->dashboard;
    assert(active->view==DASHBOARD && !home_nav_style());
    touch(N_DOWN,136,302); touch(N_HOLD,136,302); touch(N_UP,136,302);
    tap(480,111); assert(d->panel==DASH_APPEAR);
    tap(342,972); assert(d->panel==DASH_THEME && active->themes.nav);
    tap(200,544); assert(active->themes.builtin);
    fail_save=true; tap(140,288);
    assert(active->themes.service.status==WX_STORAGE && !home_nav_style());
    fail_save=false;
    unsigned ids[5][3]={{0,1,5},{3,4,2},{6,7,8},{9,10,11},{12,13,14}};
    for (int bg=0;bg<5;bg++) {
        if (bg) tap(360,288+194*(bg-1));
        tap(150,1160); assert(!active->themes.detail);
        if (bg) {
            tap(580,110); assert(!nav_background_of(home_nav_style()));
            tap(580,110); assert(nav_background_of(home_nav_style())==(unsigned)bg);
        }
        tap(150,1160); assert(d->panel==DASH_APPEAR);
        for (int type=0;type<3;type++) {
            tap(340+117*type,888);
            uint8_t copy=255;
            assert(home_nav_style()==ids[bg][type] && !d->failed);
            if (bg || type) {
                assert(storage_record_load(NAV_FILE,NAV_MAGIC,1,&copy,sizeof copy));
                assert(copy==ids[bg][type]);
            }
        }
        if (bg<4) { tap(342,972); tap(210,544); assert(active->themes.builtin); }
    }
    /* Inline nav bar style selector on Home Components page preserves background. */
    tap(340,888); assert(nav_theme_of(home_nav_style())==0 && nav_background_of(home_nav_style())==4);
    tap(570,888); assert(home_nav_style()==14);
    tap(500,1160);
    assert(d->panel==DASH_NORMAL);
    tap(255,1160); assert(library(active));
    tap(415,1160); assert(active->files);
    tap(610,1160); assert(opened_page==N_SETTINGS);
    home_pause(); home_select_tab(0); assert(active->view==SHELF);
    home_resume(); home_select_tab(0); home_process(); assert(active->view==DASHBOARD);
    assert(home_nav_style()==14);
    assert(home_customize() && d->panel==DASH_EDIT);
    opened_page=N_HOME_VIEW;
    tap(600,120);
    assert(opened_page==N_SETTINGS && d->panel==DASH_NORMAL);
    assert(storage_mkdirs(PRIVATE_ROOT));
    assert(home_set_widget(PREF_WIDGET_CHART,2) && home_widgets().choice[PREF_WIDGET_CHART]==2);
    assert(!home_set_widget(PREF_WIDGET_STREAK,2));
    assert(home_apply_preset(APP_HOME_PRESET_CLASSIC) && d->grid.count==2);
    assert(home_set_paper(PAPER_GRID));
    fail_save=true;
    assert(!home_set_widget(PREF_WIDGET_CHART,1) && home_widgets().choice[PREF_WIDGET_CHART]==2);
    assert(!home_apply_preset(APP_HOME_PRESET_ALL_IN_ONE) && d->grid.count==2);
    assert(!home_set_paper(PAPER_DOTS));
    fail_save=false;
    assert(home_paper()==PAPER_GRID);
    close_home();
    assert(home_create() && home_nav_style()==14);
    assert(home_paper()==PAPER_GRID && active->dashboard.grid.count==2 && active->dashboard.prefs.chart==2);
    home_identity("mogo",NULL,true);
    unsigned before=refreshes;
    home_process();
    assert(refreshes==before+1);
    active->dirty=true;
    home_process();
    assert(refreshes==before+1);
    home_identity(NULL,NULL,false);
    home_process();
    active->themes.set_style=set_nav_style;
    active->themes.style=home_nav_style();
    theme_enter(&active->themes,true);
    theme_action(&active->themes,false,0,580,110);
    close_home();
    assert(home_create() && nav_background_of(home_nav_style())==0);
    home_process();
    active->themes.set_style=set_nav_style;
    active->themes.style=home_nav_style();
    theme_enter(&active->themes,true);
    theme_action(&active->themes,false,0,580,110);
    assert(home_nav_style()==14);
    theme_leave(&active->themes);
    close_home();
    uint8_t invalid=15;
    assert(storage_record_save(NAV_FILE,NAV_MAGIC,1,&invalid,1));
    assert(home_create() && home_nav_style()==0);
    close_home();
    puts("PASS navigation: E4P IDs, touch boundaries, all combinations, settings return and rollback");
}
