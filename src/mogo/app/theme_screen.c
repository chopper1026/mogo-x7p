// SPDX-License-Identifier: GPL-3.0-only
#include "theme_screen.h"
#include "reader_input.h"
#include "display/theme_draw.h"
#include "services/calendar.h"
#include "system_time.h"
#include <stdio.h>

#include "theme_layout.h"
#include "nav_theme.h"
#include "storage_file.h"

static bool hit(mogo_rect_t r,int x,int y) {
    return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}
static theme_layer_t *layer(theme_screen_t *s) { return s->nav?&s->service.menu:&s->service.header; }
static unsigned selected(const theme_layer_t *l) {
    for (unsigned i=0;i<l->catalog.pack_count;i++)
        if (!strcmp(l->choice.code,l->catalog.packs[i].code)) return i;
    return 0;
}
static void reload(theme_screen_t *s,bool locate) {
    theme_layer_t *l=layer(s);
    if (s->pack>=l->catalog.pack_count) s->pack=0;
    unsigned n=theme_page_size(s);
    if (locate && !strcmp(l->choice.code,l->catalog.packs[s->pack].code) && *l->active_key) {
        theme_gallery(&s->gallery,l,s->pack,0,0);
        for (unsigned i=0;i<s->gallery.count;i++)
            if (!strcmp(s->gallery.items[i].key,l->active_key)) s->page=i/n;
    }
    theme_gallery(&s->gallery,l,s->pack,s->page*n,n);
    if (s->page>=theme_pages(s)) {
        s->page=0;
        theme_gallery(&s->gallery,l,s->pack,0,n);
    }
    s->confirm=false;
}
void theme_enter(theme_screen_t *s,bool menu) {
    s->nav=menu;
    s->visible=true;
    s->detail=s->confirm=s->builtin=s->home=s->pending=false;
    s->pack=s->list=s->page=0;
    theme_gallery_close(&s->gallery);
    if (!s->service.job) s->service.status=WX_IDLE;
    s->media=storage_card_io_available()?storage_card_session():0;
    theme_counts(layer(s));
}
void theme_leave(theme_screen_t *s) {
    s->visible=s->pending=false;
    theme_cancel(&s->service);
    s->detail=s->confirm=false;
    theme_gallery_close(&s->gallery);
}
static void queue(theme_screen_t *s,theme_request_t request,const char *key) {
    s->confirm=false;
    s->pending=true;
    s->request=request;
    s->service.status=APP_WEATHER_LOADING;
    s->service.position=s->service.total=0;
    snprintf(s->item,sizeof s->item,"%s",key?key:"");
}
/* Start only after the frame carrying the busy state was accepted. */
void theme_presented(theme_screen_t *s) {
    if (!s->visible || !s->pending) return;
    s->pending=false;
    theme_start(&s->service,s->nav,s->request,s->pack,s->item);
    s->presented=true;
}
bool theme_tick(theme_screen_t *s,int32_t day) {
    theme_layer_t *l=&s->service.header;
    int term=l->term;
    if (l->day!=day) {
        struct tm tm;
        term=system_time_get_local(&tm)?calendar_solar_term_for_date(tm.tm_year+1900,tm.tm_mon+1,tm.tm_mday):-1;
    }
    bool busy=s->service.job!=NULL;
    bool changed=theme_poll(&s->service,day,term);
    uint32_t media=storage_card_io_available()?storage_card_session():0;
    if (s->visible && (s->media!=media || ((busy || s->presented) && !s->service.job))) {
        s->media=media;
        theme_counts(layer(s));
        if (s->detail && !s->builtin) reload(s,false);
        if (!s->detail && s->list>=theme_pages(s)) s->list=0;
        changed=true;
    }
    s->presented=false;
    return changed;
}
static void choose(theme_screen_t *s,theme_bg_mode_t mode,const char *code,const char *key) {
    s->service.failed=0;
    s->service.status=theme_choose(layer(s),mode,code,key)?WX_READY:WX_STORAGE;
}
static void builtin(theme_screen_t *s,unsigned bg,bool remember) {
    theme_layer_t *l=layer(s);
    unsigned old=s->style,next=nav_with_background(old,bg);
    if (!s->set_style || !s->set_style(next)) { s->service.status=WX_STORAGE; return; }
    if (l->choice.mode!=THEME_BG_MODE_OFF || (!remember && *l->choice.key)) {
        choose(s,THEME_BG_MODE_OFF,l->choice.code,remember?l->choice.key:NULL);
        if (s->service.status==WX_STORAGE) { s->set_style(old); return; }
    }
    if (bg) s->last_bg=bg;
    s->service.status=WX_READY;
}
static void toggle(theme_screen_t *s) {
    theme_layer_t *l=layer(s);
    bool off=l->choice.mode==THEME_BG_MODE_OFF;
    if (!s->nav) {
        choose(s,!off?THEME_BG_MODE_OFF:*l->choice.key?THEME_BG_MODE_FIXED:THEME_BG_MODE_AUTO,
               l->choice.code,*l->choice.key?l->choice.key:NULL);
        return;
    }
    unsigned bg=nav_background_of(s->style);
    if (bg || l->pixels) {
        if (bg) s->last_bg=bg;
        builtin(s,0,l->pixels!=NULL);
        return;
    }
    if (*l->choice.key) {
        theme_gallery(&s->gallery,l,selected(l),0,0);
        bool found=false;
        for (unsigned i=0;i<s->gallery.count;i++)
            if (s->gallery.items[i].installed && !strcmp(s->gallery.items[i].key,l->choice.key)) found=true;
        theme_gallery_close(&s->gallery);
        if (found) { choose(s,THEME_BG_MODE_FIXED,l->choice.code,l->choice.key); return; }
    }
    builtin(s,s->last_bg?s->last_bg:1,false);
}
static void step(theme_screen_t *s,int delta) {
    unsigned *page=s->detail?&s->page:&s->list;
    if (delta>0 && *page+1<theme_pages(s)) ++*page;
    else if (delta<0 && *page) --*page;
    else return;
    if (s->detail && !s->builtin) reload(s,false);
}
static const char *fixed_key(theme_screen_t *s) {
    theme_layer_t *l=layer(s);
    const char *best=NULL;
    for (unsigned i=0;i<s->gallery.count;i++) {
        theme_bg_item_view_t *it=&s->gallery.items[i];
        if (!it->installed) continue;
        if (!strcmp(l->choice.code,l->catalog.packs[s->pack].code) &&
            (!strcmp(it->key,l->choice.key) || !strcmp(it->key,l->active_key))) return it->key;
        if (!best) best=it->key;
    }
    return best?best:s->gallery.count?s->gallery.items[0].key:NULL;
}
bool theme_action(theme_screen_t *s,bool back,int swipe,int x,int y) {
    theme_layer_t *l=layer(s);
    bool nav=s->nav;
    if (!swipe && !back && y>=UI_NAV_TOP) {
        if (x>=354 && x<648) { s->home=true; theme_leave(s); return true; }
        if (x<36 || x>=330) return false;
        back=true;
    }
    if (back || (!swipe && s->detail && hit(theme_pack_back_rect(),x,y))) {
        if (!s->detail) { theme_leave(s); return true; }
        s->pending=false;
        theme_cancel(&s->service);
        s->detail=s->builtin=s->confirm=false;
        s->service.status=WX_IDLE;
        theme_gallery_close(&s->gallery);
        return false;
    }
    bool sync=!swipe && (s->detail?
        (!s->builtin && hit(nav?nav_pack_sync_button():theme_pack_sync_button(),x,y)):
        hit(nav?nav_sync_catalog_button():theme_sync_catalog_button(),x,y));
    if (s->pending || s->service.job) {
        if (sync) { s->pending=false; theme_cancel(&s->service); s->service.status=WX_IDLE; }
        return false;
    }
    if (swipe || hit(pager_prev_rect(),x,y) || hit(pager_next_rect(),x,y)) {
        step(s,swipe?swipe:x<342?-1:1);
    } else if (sync) queue(s,s->detail?THEME_INSTALL:THEME_CATALOG,NULL);
    else if (!s->detail) {
        if (hit(theme_master_toggle_rect(),x,y)) { toggle(s); return false; }
        int idx=-1;
        if (hit(nav?nav_hero_manage_button():theme_hero_manage_button(),x,y))
            idx=nav && !l->pixels?0:(int)selected(l)+nav;
        for (unsigned i=0;i<3;i++)
            if (hit(nav?nav_pack_card_rect(i):theme_pack_card_rect(i),x,y)) idx=s->list*3+i;
        if (idx>=0 && idx<l->catalog.pack_count+nav) {
            s->builtin=nav && idx==0;
            s->pack=s->builtin?0:idx-nav;
            s->detail=true;
            s->page=0;
            s->service.status=WX_IDLE;
            if (!s->builtin) reload(s,true);
        }
    } else if (s->builtin) {
        for (unsigned i=0;i<4;i++) if (hit(nav_builtin_card_rect(i),x,y)) builtin(s,i+1,false);
    } else if (hit(nav?nav_pack_clear_button():theme_pack_clear_button(),x,y)) {
        if (s->confirm) queue(s,THEME_CLEAR,NULL);
        else s->confirm=l->installed[s->pack]>0;
    } else {
        const char *code=l->catalog.packs[s->pack].code;
        s->confirm=false;
        if (!nav && hit(theme_pack_mode_tab(0),x,y)) choose(s,THEME_BG_MODE_AUTO,code,NULL);
        else if (!nav && hit(theme_pack_mode_tab(1),x,y)) {
            const char *key=fixed_key(s);
            if (key) choose(s,THEME_BG_MODE_FIXED,code,key);
            else s->service.status=WX_EMPTY;
        } else {
            unsigned n=theme_page_size(s);
            for (unsigned i=0;i<n && s->page*n+i<s->gallery.count;i++) {
                if (!hit(nav?nav_cloud_card_rect(i):n==12?theme_bg_term_cell(i):theme_pack_gallery_cell(i),x,y)) continue;
                theme_bg_item_view_t *item=&s->gallery.items[s->page*n+i];
                if (item->installed) choose(s,THEME_BG_MODE_FIXED,code,item->key);
                else queue(s,THEME_ITEM,item->key);
                break;
            }
        }
    }
    return false;
}
