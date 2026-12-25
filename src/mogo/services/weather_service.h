// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "weather_bg_model.h"

typedef enum { WX_FETCH, WX_LOCATE, WX_SEARCH, WX_SYNC, WX_CLEAR } weather_request_t;
typedef enum {
    WX_IDLE, APP_WEATHER_LOADING, WX_READY, WX_DISABLED, WX_OFFLINE, WX_FAILED,
    WX_NO_CHANNEL, WX_NO_CARD, WX_CLOCK, WX_STORAGE, WX_EMPTY, WX_QUERY, WX_SYNCED, WX_CLEARED, WX_SELECT_CITY
} weather_status_t;
typedef struct {
    uint8_t has_city,auto_refresh,has_forecast;
    weather_location_t city;
    weather_forecast_t forecast;
} weather_record_t;
typedef struct {
    weather_record_t record;
    weather_location_t results[WEATHER_CITY_LIMIT];
    unsigned result_count,result_total,result_page;
    weather_status_t state;
    weather_scene_t scene;
    uint8_t *packed;
    uint32_t session;
    uint8_t bg_installed;
    bool bg_busy;
    bool tomorrow;
} app_weather_view_t;

typedef struct weather_job weather_job_t;
typedef struct {
    app_weather_view_t view;
    weather_job_t *job;
    const char *flash_path,*card_path;
    char query[193];
    int64_t server_time;
    uint32_t server_ms,last_attempt;
    bool attempted;
} weather_service_t;
int64_t weather_now(const weather_service_t *,uint32_t ms);
void weather_init(weather_service_t *,const char *flash_path,const char *card_path);
bool weather_start(weather_service_t *,weather_request_t,const char *query,unsigned page,uint32_t ms);
void weather_cancel(weather_service_t *);
bool weather_poll(weather_service_t *,uint32_t ms,bool auto_allowed);
void weather_release_art(app_weather_view_t *);
void weather_prepare_art(weather_service_t *,int64_t now);
bool weather_select(weather_service_t *,const weather_location_t *,uint32_t ms);
bool weather_toggle_auto(weather_service_t *);

