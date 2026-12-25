// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "shelf.h"

enum {
    SH_IC_FIRST=0, SH_IC_LEFT=1, SH_IC_RIGHT=2, SH_IC_LAST=3, SH_IC_SEARCH=4, SH_IC_DOWN=5,
    SH_IC_REFRESH=6, SH_IC_BM_CHECK=7, SH_IC_CHECK=8, SH_IC_UP=9, SH_IC_LIBRARY=10,
    SH_IC_FOLDER_OPEN=11, SH_IC_EYE_CLOSED=12, SH_IC_BOOK_OPEN=13, SH_IC_BOOKMARK=14,
    SH_IC_PLUS=15, SH_IC_ELLIPSIS=16, SH_IC_FOLDER=17, SH_IC_FOLDER_INPUT=18,
    SH_IC_UNDO=19, SH_IC_TRASH=20
};

void shelf_icon_draw(painter_t p,int i,int cx,int cy,int size,int ink);
void shelf_control_frame(painter_t p,mogo_rect_t r,int radius,int border,int fill_gray);
void shelf_thin_frame(painter_t p,mogo_rect_t r,int radius,int border,int fill_gray);
void shelf_selection_button(painter_t p,mogo_rect_t r,int base_px,const char *text,bool enabled,bool primary);
void shelf_book_folder_name(const shelf_t *s,const char *path,char *out,size_t cap);
int shelf_category_book_count(const shelf_t *s,int idx);
void shelf_select_folder_by_name(shelf_t *s,const char *folder_name,bool uncategorized);
void shelf_cat_draw(painter_t p,const shelf_t *s,bool english);
int shelf_cat_hit(const shelf_t *s,int x,int y);
shelf_action_t shelf_cat_tap(shelf_t *s,int x,int y,bool hold,uint32_t now);
shelf_action_t shelf_cat_back(shelf_t *s);
void shelf_cat_turn(shelf_t *s,int delta);
