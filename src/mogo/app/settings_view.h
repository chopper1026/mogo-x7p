// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "home_header.h"
#include "shelf.h"
#include "ui_text_edit.h"
#include "ui/ui_nav_layout.h"
#include "standby.h"

enum { PREF_TOP=160, PREF_TABS=4, PREF_KEYS_Y=560, PREF_AVATAR_ROWS=7, PREF_AVATAR_BYTES=82*82/2 };
typedef enum {
    PREF_NONE, PREF_TAB, PREF_PROFILE=PREF_TAB+PREF_TABS,
    PREF_WIFI,PREF_BT,PREF_TIME,PREF_TTS,
    PREF_FONT,PREF_FULL,PREF_RIPPLE,PREF_LOCK_WAIT,PREF_SLEEP,
    PREF_SHELF,PREF_WALL,PREF_SIGNATURE,PREF_GESTURES,PREF_PAPER,PREF_GRID,PREF_QUICK,
    PREF_LANGUAGE,PREF_GUIDE,PREF_UPGRADE,PREF_USAGE,PREF_LOG,PREF_COUNT
} pref_action_t;
typedef struct {
    unsigned tab;
    bool english,bluetooth,full;
    const char *value[PREF_COUNT],*version;
} pref_view_t;
pref_action_t pref_hit(unsigned tab,int x,int y);
int pref_swipe(unsigned tab,int x,int y,int end_x,int end_y);
void pref_title(mogo_canvas_t *,bool english);
void pref_draw(mogo_canvas_t *,const pref_view_t *);
void pref_header(mogo_canvas_t *,bool english,const char *title);
const char *pref_label(pref_action_t,bool english);
void pref_card(mogo_canvas_t *,int top,int height);
void pref_row(mogo_canvas_t *,int top,int index,const char *label,const char *value,bool selected);
int pref_row_hit(int top,int count,int x,int y);
enum { PREF_TIME_TOP=396, PREF_FONT_TOP=197, PREF_SIZE_H=100, PREF_WAIT_TOP=250, PREF_SETUP_TOP=356, PREF_SETUP_FOOT=1036 };
typedef struct {
    enum { SETUP_LANG, SETUP_WIFI, SETUP_FONT, SETUP_HOME } step;
    bool english;
    bool first_boot;
    int preset;
    bool downloading,installed;
    unsigned progress;
    const char *notice;
} pref_setup_t;
void pref_setup(mogo_canvas_t *,const pref_setup_t *,bool replay,bool connected);
void pref_setup_meter(mogo_canvas_t *,const pref_setup_t *);
typedef enum { PREF_FACES, PREF_SYNC, PREF_DOWNLOAD, PREF_DOWNLOADING } pref_font_modal_t;
typedef struct {
    unsigned page,count,selected,progress;
    pref_font_modal_t modal;
    bool partial,missing;
    const char *current,*download_status;
    const char *(*item)(unsigned index);
} pref_fonts_t;
static inline unsigned pref_font_rows(unsigned percent) { return percent>=150?2:4; }
enum { PF_BACK=-8, PF_PREV, PF_NEXT, PF_SMALLER, PF_RESET, PF_LARGER, PF_GET, PF_NONE };
int pref_size_hit(int x,int y,int top);
int pref_font_hit(int x,int y,unsigned percent,pref_font_modal_t modal);
void pref_font(mogo_canvas_t *,bool english,unsigned percent,const pref_fonts_t *);
void pref_check(mogo_canvas_t *,int cx,int cy);
void pref_toggle(mogo_canvas_t *,int left,int cy,bool on);
void pref_button(mogo_canvas_t *,int x,int y,int w,int h,const char *title,bool primary);
void pref_timeout(mogo_canvas_t *,bool english,int count);
void pref_standby(mogo_canvas_t *,bool english,unsigned mode);
int pref_standby_hit(int x,int y,unsigned mode);
enum { PREF_WIFI_ROWS=6, WIFI_POWER, WIFI_SCAN, WIFI_NEAR, WIFI_SAVED, WIFI_PREV, WIFI_NEXT, WIFI_CONNECT, WIFI_FORGET };
typedef struct {
    const char *ssid;
    bool connected,saved,secure;
    int rssi;
} pref_network_t;
typedef struct {
    bool enabled,scanning,saved,linked,connected,connecting,can_forget;
    const char *error;
    const char *current;
    unsigned start,total,known,count;
    pref_network_t rows[PREF_WIFI_ROWS];
} pref_wifi_t;
void pref_connection_header(mogo_canvas_t *,const char *title);
void pref_connection_card(mogo_canvas_t *,int top,int height);
void pref_connection_row(mogo_canvas_t *,int top,int row,const char *name,const char *info);
void pref_pager(mogo_canvas_t *,const char *caption,bool rescan);
const char *pref_signal(bool english,int rssi);
void pref_password(mogo_canvas_t *,bool english,const char *ssid,const ui_text_edit_t *,bool reveal);
bool pref_password_tap(ui_text_edit_t *,int x,int y,bool reveal);
void pref_wifi(mogo_canvas_t *,bool english,const pref_wifi_t *);
int pref_wifi_hit(int x,int y);
enum { PREF_WIDGET_EDIT=0, PREF_WIDGET_BORDER, PREF_WIDGET_READING, PREF_WIDGET_CHART,
       PREF_WIDGET_RECENT, PREF_WIDGET_STREAK, PREF_WIDGET_COUNT };
typedef struct { unsigned count; uint8_t choice[PREF_WIDGET_COUNT]; } pref_widgets_t;
pref_widgets_t home_widgets(void);
bool home_set_widget(unsigned row,unsigned option);
void pref_widgets(mogo_canvas_t *,bool english,pref_widgets_t);
int pref_widget_hit(int x,int y);
enum {
    PREF_PAPER_PREVIEW = 3,
    PREF_PAPER_SCOPE   = 4,
    PREF_PAPER_PREV    = 5,
    PREF_PAPER_NEXT    = 6,
    PREF_PAPER_ITEM    = 7,
};
typedef struct pref_paper_bg {
    bool offline, show_all;
    unsigned count, page, pages;
    const char *active_name, *notice;
    const uint8_t *full; /* optional 684x1216 rot-0 4bpp buffer for hero/fullscreen preview */
    struct {
        const char *name;
        const uint8_t *pixels;
        uint16_t w, h;
        bool active;
    } items[3];
} pref_paper_bg_t;
const char *pref_paper_name(unsigned paper,bool english);
void pref_paper(mogo_canvas_t *,bool english,unsigned paper,bool preview);
void pref_paper_thumb(mogo_canvas_t *,const pref_paper_bg_t *,unsigned slot);
void pref_paper_ex(mogo_canvas_t *,bool english,unsigned paper,bool preview,const pref_paper_bg_t *bg);
int pref_paper_hit(int x,int y);
void pref_profile(mogo_canvas_t *,const char *name);
void pref_profile_header(mogo_canvas_t *,const char *title);
void pref_edit(mogo_canvas_t *,bool english,bool signature,const ui_text_edit_t *);
bool pref_edit_tap(ui_text_edit_t *,int x,int y);
void pref_avatars(mogo_canvas_t *,bool english,bool custom,const char *names[],unsigned count,int active);
int pref_avatar_hit(int x,int y);

void pref_shelf_draw(mogo_canvas_t *,bool english,shelf_settings_t prefs);
int pref_shelf_hit(int x,int y);
bool pref_shelf_change(shelf_settings_t *,int hit);
const char *pref_shelf_name(unsigned id,bool english);
enum { PREF_QUICK_TOP=244, PREF_QUICK_STEP=70, PREF_QUICK_RESET=976, PREF_QUICK_UP=476, PREF_QUICK_DOWN=556 };
void pref_quick_draw(mogo_canvas_t *,bool english,const char *const names[],int count,int total);
int pref_quick_hit(int x,int y,int total);
enum { PREF_GEST_NONE=-1, PREF_GEST_TOGGLE=0, PREF_GEST_WIDTH=1 };
void pref_gestures_draw(mogo_canvas_t *,bool english,bool enabled,unsigned width);
int pref_gestures_hit(int x,int y);
