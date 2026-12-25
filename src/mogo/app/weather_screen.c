// SPDX-License-Identifier: GPL-3.0-only
#include "weather_draw.h"

static void keyboard_end(weather_screen_t *s) {
    if (s->editing) ui_keyboard_end();
    s->editing=s->repeated=false;
}
void weather_screen_close(weather_screen_t *s) {
    weather_cancel(&s->service);
    keyboard_end(s);
    s->cities=s->confirm_clear=false;
    s->service.view.result_count=s->service.view.result_total=0;
    s->service.query[0]=s->input[0]=0;
}
bool weather_card_action(weather_screen_t *s,weather_action_t a,uint32_t ms) {
    app_weather_view_t *v=&s->service.view;
    if (a==WX_TODAY || a==WX_TOMORROW) { v->tomorrow=a==WX_TOMORROW; return false; }
    if (a==WX_REFRESH && v->record.has_city) {
        weather_start(&s->service,WX_FETCH,NULL,0,ms);
        return false;
    }
    s->cities=a!=WX_SETTINGS;
    return true;
}
static int hit(const weather_screen_t *s,int x,int y,int top) {
    if (y>=UI_NAV_TOP) {
        if (x>=36 && x<330) return 1;
        if (x>=354 && x<648) return 8;
        return 0;
    }
    if (s->cities) {
        if (x>=440 && x<648 && y>=165 && y<221) return 2;
        if (y>=270 && y<338) {
            if (x>=36 && x<516) return 3;
            if (x>=540 && x<648) return 4;
        }
        if (s->editing) return ui_keyboard_contains(x,y,top)?5:9;
        if (x>=36 && x<648 && y>=350 && y<1022) return 10+(y-350)/84;
        if (y>=1036 && y<1100) {
            if (x>=36 && x<108) return 6;
            if (x>=576 && x<648) return 7;
        }
    } else {
        const app_weather_view_t *v=&s->service.view;
        if (y>=168 && y<640) return 20+weather_hit((mogo_rect_t){0,168,684,472},x,y);
        if (x>=36 && x<648 && y>=704 && y<896) return y<800?2:3;
        if (y>=974 && y<1022) {
            bool show_clear=!v->bg_busy && v->bg_installed>0;
            if (show_clear) {
                if (x>=106 && x<358) return 4;
                if (x>=374 && x<632) return 5;
            } else if (x>=106 && x<632) return 5;
        }
    }
    return 0;
}
/* WX_SCREEN_BACK returns to previous panel; WX_SCREEN_HOME returns directly to Home. */
weather_screen_result_t weather_screen_input(weather_screen_t *s,bool back,int swipe,
                                             int x,int y,int sx,int sy,uint32_t ms,int top) {
    weather_service_t *w=&s->service;
    app_weather_view_t *v=&w->view;
    int id=back || swipe?0:hit(s,x,y,top);
    if (id && id!=hit(s,sx,sy,top)) return WX_SCREEN_STAY;
    if (id==8) {
        weather_screen_close(s);
        return WX_SCREEN_HOME;
    }
    if (back || id==1) {
        if (s->editing) { keyboard_end(s); return WX_SCREEN_STAY; }
        if (s->confirm_clear) { s->confirm_clear=false; return WX_SCREEN_STAY; }
        bool exit=!s->cities;
        weather_screen_close(s);
        return exit?WX_SCREEN_BACK:WX_SCREEN_STAY;
    }
    if (!s->cities && v->bg_busy && id==5) {
        weather_cancel(w);
        return WX_SCREEN_STAY;
    }
    if (w->job) return WX_SCREEN_STAY;
    if (!s->cities) {
        if (id!=4) s->confirm_clear=false;
        if (id>=20) {
            weather_action_t act=(weather_action_t)(id-20);
            if (act!=WX_SETTINGS) weather_card_action(s,act,ms);
        }
        if (id==2) s->cities=true;
        if (id==3) weather_toggle_auto(w);
        if (id==4) {
            if (s->confirm_clear) weather_start(w,WX_CLEAR,NULL,0,ms);
            s->confirm_clear=!s->confirm_clear;
        }
        if (id==5) weather_start(w,WX_SYNC,NULL,0,ms);
        return WX_SCREEN_STAY;
    }
    if (id==9 && s->editing) { keyboard_end(s); return WX_SCREEN_STAY; }
    if (id==3 && !s->editing) {
        s->editing=true;
        ui_text_edit_init(&s->edit,s->input,sizeof(s->input));
        ui_keyboard_begin(&s->edit,false);
    }
    if (id==5 && ui_keyboard_tap(x,y,top,ms)==UI_KEYBOARD_DONE) id=4;
    if (id==4 && (!s->editing || !ui_keyboard_pending())) {
        keyboard_end(s);
        v->result_count=v->result_total=v->result_page=0;
        weather_start(w,WX_SEARCH,s->input,0,ms);
    } else if (id==2) {
        keyboard_end(s);
        weather_start(w,WX_LOCATE,NULL,0,ms);
    } else if (!s->editing) {
        if (id>=10 && (unsigned)(id-10)<v->result_count && weather_select(w,&v->results[id-10],ms)) {
            s->cities=false;
            v->result_count=v->result_total=0;
        }
        int step=id==6?-1:id==7?1:swipe;
        int page=(int)v->result_page+step;
        if (step && page>=0 && (unsigned)page*WEATHER_CITY_LIMIT<v->result_total)
            weather_start(w,WX_SEARCH,w->query,(unsigned)page,ms);
    }
    return WX_SCREEN_STAY;
}
