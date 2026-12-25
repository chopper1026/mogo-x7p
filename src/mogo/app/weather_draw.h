// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "services/weather_service.h"
#include "home_header.h"
#include "reader_paint.h"
#include "ui_keyboard.h"

enum { WEATHER_KEYS_TOP = 560 };

typedef enum { WX_SETTINGS,WX_CITY,WX_TODAY,WX_TOMORROW,WX_REFRESH } weather_action_t;
typedef enum { WX_SCREEN_STAY=0, WX_SCREEN_BACK=1, WX_SCREEN_HOME=2 } weather_screen_result_t;
typedef struct {
    weather_service_t service;
    bool cities,editing,repeated,confirm_clear;
    char input[193];
    ui_text_edit_t edit;
} weather_screen_t;

weather_action_t weather_hit(mogo_rect_t face,int x,int y);
void weather_card(mogo_canvas_t *,mogo_rect_t,const app_weather_view_t *,int64_t,bool english,int radius);
void weather_screen_draw(painter_t,const weather_screen_t *,home_status_t status,int64_t,bool english,int keyboard_top);
bool weather_card_action(weather_screen_t *,weather_action_t,uint32_t ms);
weather_screen_result_t weather_screen_input(weather_screen_t *,bool back,int swipe,int x,int y,
                                             int start_x,int start_y,uint32_t ms,int keyboard_top);
void weather_screen_close(weather_screen_t *);
