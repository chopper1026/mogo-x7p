// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "reader_paint.h"
#include "services/wall_art.h"

typedef bool (*wallpaper_preview_fn)(mogo_canvas_t *,mogo_rect_t,uint8_t);
typedef bool (*wallpaper_ticket_preview_fn)(mogo_canvas_t *,mogo_rect_t,uint8_t,uint8_t);
typedef bool (*wallpaper_album_thumb_fn)(mogo_canvas_t *,mogo_rect_t,int);
typedef enum {
    WALL_UI_NONE = 0,
    WALL_UI_TAB,
    WALL_UI_BROWSE,
    WALL_UI_CHANGED,
    WALL_UI_PICK_IMAGE,
    WALL_UI_PICK_BOOKMARK,
    WALL_UI_ROTATION,
    WALL_UI_TICKET_GALLERY,
} wall_ui_action_t;
typedef enum {
    WALL_ALBUM_NONE = 0,
    WALL_ALBUM_TAB,
    WALL_ALBUM_EXIT,
    WALL_ALBUM_SCOPE,
    WALL_ALBUM_PAGE,
    WALL_ALBUM_SELECT,
    WALL_ALBUM_FIT,
    WALL_ALBUM_HINT,
} wall_album_action_t;

void wallpaper_picker_v3(painter_t p,wallpaper_settings_t prefs,uint8_t browsed_mode,bool off,
                         bool mounted,bool english,wallpaper_preview_fn preview,
                         const char *custom_path,const char *bookmark_path,
                         uint8_t ticket_style,wall_order_t order);
void wallpaper_picker_v2(painter_t p,wallpaper_settings_t prefs,bool off,bool english,
                         wallpaper_preview_fn preview,const char *custom_path,
                         const char *bookmark_path,uint8_t ticket_style,wall_order_t order);
void wallpaper_picker_ex(painter_t p,wallpaper_settings_t prefs,bool off,bool english,
                         wallpaper_preview_fn preview,const char *custom_path,wall_order_t order);
void wallpaper_picker(painter_t p,wallpaper_settings_t prefs,bool off,bool english,
                      wallpaper_preview_fn preview);
wall_ui_action_t wallpaper_tap_v3(wallpaper_settings_t *prefs,uint8_t *browsed,bool *off,
                                  bool has_custom,bool has_bookmark,
                                  bool custom_fit,bool bookmark_fit,int x,int y);
wall_ui_action_t wallpaper_tap_ex(wallpaper_settings_t *prefs,bool *off,bool has_custom,
                                  bool has_bookmark,int x,int y);
wall_ui_action_t wallpaper_tap(wallpaper_settings_t *prefs,bool *off,bool has_custom,int x,int y);
bool wallpaper_choose(wallpaper_settings_t *prefs,bool *off,int x,int y);
void wallpaper_album_draw(painter_t p,wallpaper_settings_t prefs,bool off,bool bookmark,
                          bool show_all,bool mounted,int page,int total_count,
                          const char *names[3],int active_slot,const char *notice,
                          bool english,wallpaper_album_thumb_fn thumb);
wall_album_action_t wallpaper_album_tap(wallpaper_settings_t *prefs,bool *off,bool bookmark,
                                        int *page,int total_count,int *slot_out,int x,int y);
int wallpaper_album_hit_card(int x,int y);
void wallpaper_album_preview_draw(painter_t p,const char *name,bool english,
                                  wallpaper_album_thumb_fn draw_large);
void wallpaper_ticket_gallery_draw(painter_t p,wallpaper_settings_t prefs,bool off,
                                   uint8_t active_style,int scope,int page,bool english,
                                   wallpaper_ticket_preview_fn preview);
int wallpaper_ticket_gallery_tap(wallpaper_settings_t *prefs,bool off,uint8_t *active_style,
                                 int *scope,int *page,int x,int y);
void wallpaper_rotation_draw(painter_t p,wall_order_t order,unsigned folder_count,bool mounted,bool english);
bool wallpaper_rotation_tap(wall_order_t *order,int x,int y);
void wallpaper_rotation_controls(painter_t p,wall_order_t order,bool english);
void wallpaper_shutdown(painter_t p,bool hint_only,bool english);
