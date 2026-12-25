// SPDX-FileCopyrightText: 2026 mindreset
// SPDX-License-Identifier: Apache-2.0
// E4P app_components.c, adapted for X7pro native GRAY4.
#pragma once
#include "reader_paint.h"
enum { COMP_FONT_SCALE_MIN=100, COMP_FONT_SCALE_MAX=130 };
static inline int comp_scale_pct(void) {
    int pct = (int)ui_zoom();
    if (pct < COMP_FONT_SCALE_MIN) pct = COMP_FONT_SCALE_MIN;
    if (pct > COMP_FONT_SCALE_MAX) pct = COMP_FONT_SCALE_MAX;
    return pct;
}

static inline int comp_scaled(int base) {
    return (base * comp_scale_pct() + 50) / 100;
}

static inline int comp_px(int base_px) {
    return ((base_px + 2) * comp_scale_pct() + 50) / 100;
}

static inline int comp_px_cap(int base_px, int max_px) {
    int px = comp_px(base_px);
    return px > max_px ? max_px : px;
}


static inline mogo_rect_t pager_prev_rect(void) { return (mogo_rect_t){36, 1044, 112, 56}; }
static inline mogo_rect_t pager_next_rect(void) { return (mogo_rect_t){536, 1044, 112, 56}; }
static inline mogo_rect_t nav_back_button(void) { return (mogo_rect_t){36, 1130, 294, 62}; }
static inline mogo_rect_t nav_home_button(void) { return (mogo_rect_t){354, 1130, 294, 62}; }

static inline mogo_rect_t nav_hero_rect(void) { return (mogo_rect_t){36, 162, 612, 224}; }

static inline mogo_rect_t nav_hero_manage_button(void) {
    mogo_rect_t hero = nav_hero_rect();
    int bw = comp_scaled(126);
    if (bw > 152) bw = 152;
    int bh = 48;
    int meta_top = hero.y + 14 + 122;
    int meta_h = hero.h - (14 + 122);
    return (mogo_rect_t){hero.x + hero.w - 18 - bw, meta_top + (meta_h - bh) / 2, bw, bh};
}

static inline int nav_list_sec_cy(void) { return 418; }

static inline mogo_rect_t nav_sync_catalog_button(void) {
    int cy = nav_list_sec_cy();
    return (mogo_rect_t){448, cy - 24, 200, 48};
}

static inline mogo_rect_t nav_pack_card_rect(unsigned slot_on_page) {
    return (mogo_rect_t){36, 476 + (int)slot_on_page * 174, 612, 160};
}

static inline mogo_rect_t nav_pack_ctrl_rect(void) { return (mogo_rect_t){36, 160, 612, 136}; }
static inline mogo_rect_t nav_pack_sync_button(void) { return (mogo_rect_t){54, 178, 400, 54}; }
static inline mogo_rect_t nav_pack_clear_button(void) { return (mogo_rect_t){468, 178, 162, 54}; }

static inline mogo_rect_t nav_builtin_card_rect(unsigned index) {
    return (mogo_rect_t){36, 244 + (int)index * 194, 612, 178};
}

static inline mogo_rect_t nav_cloud_card_rect(unsigned slot_on_page) {
    return (mogo_rect_t){36, 316 + (int)slot_on_page * 178, 612, 164};
}

static inline mogo_rect_t theme_master_toggle_rect(void) { return (mogo_rect_t){440, 82, 208, 60}; }
static inline mogo_rect_t theme_hero_rect(void) { return (mogo_rect_t){36, 162, 612, 266}; }

static inline mogo_rect_t theme_hero_manage_button(void) {
    mogo_rect_t hero = theme_hero_rect();
    int bw = comp_scaled(126);
    if (bw > 152) bw = 152;
    int bh = 48;
    int meta_top = hero.y + 14 + 164;
    int meta_h = hero.h - (14 + 164);
    return (mogo_rect_t){hero.x + hero.w - 18 - bw, meta_top + (meta_h - bh) / 2, bw, bh};
}

static inline int theme_list_sec_cy(void) { return 456; }

static inline mogo_rect_t theme_sync_catalog_button(void) {
    int cy = theme_list_sec_cy();
    return (mogo_rect_t){448, cy - 24, 200, 48};
}

static inline mogo_rect_t theme_pack_card_rect(unsigned slot_on_page) {
    return (mogo_rect_t){36, 514 + (int)slot_on_page * 172, 612, 158};
}

static inline mogo_rect_t theme_pack_back_rect(void) { return (mogo_rect_t){20, 78, 430, 68}; }
static inline mogo_rect_t theme_pack_ctrl_rect(void) { return (mogo_rect_t){36, 160, 612, 198}; }

static inline mogo_rect_t theme_pack_mode_tab(unsigned index) {
    mogo_rect_t ctrl = theme_pack_ctrl_rect();
    return (mogo_rect_t){58 + (int)index * 284, ctrl.y + 18, 284, 44};
}

static inline mogo_rect_t theme_pack_sync_button(void) {
    mogo_rect_t ctrl = theme_pack_ctrl_rect();
    return (mogo_rect_t){54, ctrl.y + 80, 400, 54};
}

static inline mogo_rect_t theme_pack_clear_button(void) {
    mogo_rect_t sync = theme_pack_sync_button();
    return (mogo_rect_t){468, sync.y, 162, sync.h};
}

static inline int theme_pack_grid_top(void) { return 374; }

static inline mogo_rect_t theme_bg_term_cell(unsigned local_index) {
    int top = theme_pack_grid_top();
    return (mogo_rect_t){36 + (int)(local_index % 4u) * 156, top + (int)(local_index / 4u) * 180, 144, 166};
}

static inline mogo_rect_t theme_pack_gallery_cell(unsigned local_index) {
    int top = theme_pack_grid_top();
    return (mogo_rect_t){36 + (int)(local_index % 2u) * 314, top + (int)(local_index / 2u) * 192, 298, 178};
}

