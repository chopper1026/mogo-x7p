// SPDX-License-Identifier: GPL-3.0-only
/* Secondary TF file manager, long-press action sheet, rename editor and move picker aligned with E4P app_files. */
#pragma once
#include "file_hub.h"
#include "reader_paint.h"
#include "services/file_tree.h"
#include "storage.h"
#include "ui_keyboard.h"

typedef enum {
    FM_LIST = 0,
    FM_ACTIONS = 1,
    FM_RENAME = 2,
    FM_MOVE = 3,
} fm_view_t;

typedef enum {
    FM_STAY = 0,
    FM_EXIT_HUB,
    FM_RESCAN,
    FM_OPEN_BOOK,
    FM_OPEN_IMAGE,
    FM_SET_FONT,
    FM_COPY,
    FM_RENAME_COMMIT,
    FM_MOVE_COMMIT,
    FM_DELETE_COMMIT,
} fm_action_t;

typedef struct {
    char path[STORAGE_PATH_MAX];
    char name[256];
    uint64_t size;
    bool is_dir;
} fm_item_t;

typedef struct {
    fm_view_t view;
    hub_action_t shortcut;
    char sd_root[64];
    char dir[STORAGE_PATH_MAX];
    char entry_root[STORAGE_PATH_MAX];
    fm_item_t *items;
    unsigned count, capacity;
    int page;
    char message[128];
    fm_item_t selected;
    bool delete_confirm;
    /* Move origin state */
    hub_action_t move_origin_shortcut;
    int move_origin_page;
    char move_origin_dir[STORAGE_PATH_MAX];
    char move_origin_root[STORAGE_PATH_MAX];
    /* Rename editor state */
    char editor[121], editor_ext[16], editor_notice[128];
    char target_path[STORAGE_PATH_MAX], target_name[256];
    ui_text_edit_t edit;
    bool repeated;
} file_manager_t;

void fm_release(file_manager_t *fm);
void fm_open(file_manager_t *fm,const char *sd_root,hub_action_t shortcut);
void fm_open_focus(file_manager_t *fm,const char *sd_root,const char *file_path,bool open_actions);
/* Caller holds storage_lock() when calling fm_scan(). */
void fm_scan(file_manager_t *fm,bool available,bool english);
int fm_keyboard_top(const file_manager_t *fm);
void fm_turn(file_manager_t *fm,int delta);
fm_action_t fm_back(file_manager_t *fm);
int fm_hit(const file_manager_t *fm,int x,int y);
fm_action_t fm_tap(file_manager_t *fm,int x,int y,bool hold,uint32_t now,bool english);
void fm_draw(painter_t p,const file_manager_t *fm,bool available,bool english);
void fm_finish_copy(file_manager_t *fm,file_tree_err_t err,const char *copied_name,bool english);
void fm_finish_rename(file_manager_t *fm,file_tree_err_t err,bool meta_ok,bool english);
void fm_finish_move(file_manager_t *fm,file_tree_err_t err,bool meta_ok,bool english);
void fm_finish_delete(file_manager_t *fm,file_tree_err_t err,bool english);
