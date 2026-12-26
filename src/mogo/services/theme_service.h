// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "theme_bg_model.h"
#include "weather_service.h"

typedef enum { THEME_CATALOG, THEME_INSTALL, THEME_ITEM, THEME_CLEAR } theme_request_t;
typedef struct {
    uint8_t mode;
    char code[THEME_BG_CODE_MAX],key[THEME_BG_CODE_MAX];
} theme_choice_t;
typedef struct {
    theme_choice_t choice;
    theme_bg_catalog_t catalog;
    const char *prefs,*directory;
    bool nav;
    int32_t day;
    int term;
    uint32_t session;
    uint32_t generation;
    uint8_t *pixels;
    char active_key[THEME_BG_CODE_MAX];
    uint8_t installed[THEME_BG_MAX_PACKS];
    char name[THEME_BG_NAME_MAX];
} theme_layer_t;
typedef struct {
    theme_bg_item_view_t items[THEME_BG_MAX_ITEMS];
    uint8_t count;
    uint32_t revision;
    uint8_t *thumbs;
} theme_gallery_t;
typedef enum {
    THEME_NONE, THEME_MEMORY, THEME_NETWORK, THEME_INDEX, THEME_METADATA,
    THEME_ART, THEME_HASH, THEME_DECODE
} theme_failure_t;
typedef struct theme_job theme_job_t;
typedef struct {
    theme_layer_t header,menu;
    theme_job_t *job;
    weather_status_t status;
    theme_failure_t failure;
    unsigned position,total,downloaded,skipped,failed;
} theme_service_t;
void theme_init(theme_service_t *,const char *header,const char *menu,const char *directory);
bool theme_choose(theme_layer_t *,theme_bg_mode_t,const char *pack,const char *fixed);
bool theme_start(theme_service_t *,bool nav,theme_request_t,unsigned pack,const char *key);
void theme_counts(theme_layer_t *);
void theme_cancel(theme_service_t *);
bool theme_poll(theme_service_t *,int32_t day,int term);
void theme_gallery(theme_gallery_t *,const theme_layer_t *,unsigned pack,unsigned first,unsigned count);
void theme_gallery_close(theme_gallery_t *);
enum { THEME_BANNER_BYTES=THEME_BG_WIDTH*THEME_BG_NAV_HEIGHT/2 };
