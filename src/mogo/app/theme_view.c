// SPDX-FileCopyrightText: 2026 mindreset
// SPDX-License-Identifier: Apache-2.0
/* Native adapter for the E4P app_components.c theme pages. Only immutable
 * snapshots are passed to the renderer. No storage or network access here. */
#include "theme_screen.h"
#include "theme_layout.h"
#include "nav_theme.h"
#include "display/theme_draw.h"
#include "../../../assets/mogo/theme_icons.inc"
#include <stdio.h>

enum { UI_GRAY_BLACK=0, UI_GRAY_WHITE=255, APP_NAV_BG_SUNSET=1, APP_NAV_BG_COUNT=5,
    COMP_NAV_LIST_PER_PAGE=3,COMP_NAV_PACK_PER_PAGE=4,COMP_THEME_GALLERY_PER_PAGE=6,
    COMP_THEME_LIST_PER_PAGE=3,COMP_THEME_SOLAR_PER_PAGE=12 };
enum { UI_ICON_CHEVRON_LEFT,UI_ICON_CHEVRON_RIGHT,UI_ICON_HOUSE,UI_ICON_CHECK,UI_ICON_REFRESH_CW,UI_ICON_DOWNLOAD };

typedef struct {
    const char *code,*name,*description;
    unsigned installed_count,total_count;
    theme_bg_rotation_t rotation;
    bool active;
} theme_bg_pack_summary_t;
typedef struct {
    painter_t p;
    const theme_screen_t *s;
    const theme_layer_t *layer;
    const char *notice,*busy_pack,*current_key,*active_name,*item_name;
    bool english,busy,cloud,enabled;
    int active_index;
    unsigned installed,total;
    theme_bg_pack_summary_t packs[THEME_BG_MAX_PACKS];
    const theme_bg_pack_summary_t *active,*pack;
} theme_view_t;

static const char *translate(const theme_view_t *fb,const char *label) {
    static const struct { const char *zh,*en; } words[]={
#include "theme_locale.inc"
    };
    if (fb->english)
        for (unsigned i=0;i<sizeof words/sizeof words[0];i++)
            if (!strcmp(words[i].zh,label)) return words[i].en;
    return label;
}
static void ui_text_fixed_ink_vc(theme_view_t *fb,int x,int y,int size,const char *label,
                                 enum chart_align align,int color) {
    const char *value=translate(fb,label);
    int ink=color>>4;
    int w=align==ALIGN_LEFT?684-x:align==ALIGN_RIGHT?x:2*(x<342?x:684-x);
    ui_line_px(fb->p.c,x,y,w,size+10,size,value,align,ink,ink==15?0:mogo_gray(fb->p.c,x,y),UI_FIT);
}
static void ui_text_fixed_vc(theme_view_t *fb,int x,int y,int size,const char *label,enum chart_align align,bool inverted) {
    ui_text_fixed_ink_vc(fb,x,y,size,label,align,inverted?255:0);
}
static int ui_text_fixed_width_px(int px,const char *label) {
    return ui_fixed_run(NULL,0,0,px,label,0,15,false);
}
static void ui_fill_rect_fast(mogo_rect_t r,int color,theme_view_t *fb) { mogo_fill(fb->p.c,r,color>>4); }
static void ui_fill_round_rect_raw(theme_view_t *fb,mogo_rect_t r,int rad,int color) {
    rounded(fb->p,r.x,r.y,r.w,r.h,rad,color>>4);
}
static void ui_draw_icon(theme_view_t *fb,int cx,int cy,int side,unsigned id,int color) {
    const uint8_t *mask=mogo_theme_icons+id*512;
    for (int y=0;y<side;y++) for (int x=0;x<side;x++) {
        int i=(y*32/side)*32+x*32/side;
        int white=(mask[i/2]>>(i%2?0:4))&15;
        if (white==15) continue;
        int dx=cx-side/2+x,dy=cy-side/2+y;
        int bg=mogo_gray(fb->p.c,dx,dy);
        mogo_pixel(fb->p.c,dx,dy,(white*bg+(15-white)*(color>>4)+7)/15);
    }
}
static void epd_fill_circle(int x,int y,int rad,int color,theme_view_t *fb) {
    for (int dy=-rad;dy<=rad;dy++) for (int dx=-rad;dx<=rad;dx++)
        if (dx*dx+dy*dy<=rad*rad) mogo_pixel(fb->p.c,x+dx,y+dy,color>>4);
}
static void epd_draw_circle(int x,int y,int rad,int color,theme_view_t *fb) {
    for (int dy=-rad;dy<=rad;dy++) for (int dx=-rad;dx<=rad;dx++) {
        int d=dx*dx+dy*dy;
        if (d<=rad*rad && d>(rad-1)*(rad-1)) mogo_pixel(fb->p.c,x+dx,y+dy,color>>4);
    }
}
static bool ui_nav_bg_draw(theme_view_t *fb,unsigned slot,int left,int top,int w) {
    if (!fb->s->gallery.thumbs || !slot || slot>4) return false;
    const uint8_t *data=fb->s->gallery.thumbs+(slot-1)*THEME_BANNER_BYTES;
    int h=(w*THEME_BG_NAV_HEIGHT+342)/684;
    theme_preview(fb->p.c,data,THEME_BG_NAV_HEIGHT,(mogo_rect_t){left,top,w,h});
    return true;
}
static const char *nav_theme_name(unsigned id) {
    const char *names[]={"经典","索引页签","墨色圆章"};
    return names[id<3?id:0];
}

static void draw_stroke_rect(theme_view_t *fb,mogo_rect_t r,int radius,int n,int color) {
    painter_t p=fb->p;
    int ink=color>>4;
    if (r.w<=0 || r.h<=0) return;
    if (radius*2>r.w) radius=r.w/2;
    if (radius*2>r.h) radius=r.h/2;
    for (int y=0;y<r.h;y++) {
        int left=0,inner=n;
        while (left<radius && !ui_home_card_in_round_rect(left,y,r.w,r.h,radius)) ++left;
        if (y<n || y>=r.h-n) box(p,r.x+left,r.y+y,r.w-2*left,1,ink);
        else {
            while (inner<radius && !ui_home_card_in_round_rect(inner-n,y-n,r.w-2*n,r.h-2*n,radius-n)) ++inner;
            if (inner<=left) inner=left+1;
            box(p,r.x+left,r.y+y,inner-left,1,ink);
            box(p,r.x+r.w-inner,r.y+y,inner-left,1,ink);
        }
    }
}
static void text(theme_view_t *fb, int x, int y, int px, const char *value, enum chart_align align) {
    ui_text_fixed_vc(fb, x, y, px, value, align, false);
}

static void fitted_align(theme_view_t *fb, int x, int y, int px, const char *value, int width,
                         enum chart_align align, bool inverted) {
    char shown[193];
    snprintf(shown, sizeof(shown), "%s", translate(fb, value ? value : ""));
    while (*shown && ui_text_fixed_width_px(px, shown) > width) {
        size_t n = strlen(shown) - 1;
        while (n && ((unsigned char)shown[n] & 192u) == 128u) --n;
        shown[n] = 0;
    }
    ui_text_fixed_vc(fb, x, y, px, shown, align, inverted);
}

static void fitted(theme_view_t *fb, int x, int y, int px, const char *value, int width) {
    fitted_align(fb, x, y, px, value, width, ALIGN_LEFT, false);
}

static void fill_iso_triangle(theme_view_t *fb, int cx, int top_y, int base_y, int half_base, uint8_t color) {
    if (base_y <= top_y || half_base <= 0) return;
    int h = base_y - top_y;
    for (int row = 0; row <= h; ++row) {
        int half = (half_base * row) / h;
        int w = half * 2 + 1;
        ui_fill_rect_fast((mogo_rect_t){cx - half, top_y + row, w, 1}, color, fb);
    }
}

static void draw_toggle_pill(theme_view_t *fb, mogo_rect_t track, bool on) {
    int radius = track.h / 2;
    ui_fill_round_rect_raw(fb, track, radius, on ? UI_GRAY_BLACK : 0xb0);
    int knob_r = radius - 5;
    if (knob_r < 4) knob_r = 4;
    int kx = on ? (track.x + track.w - radius) : (track.x + radius);
    epd_fill_circle(kx, track.y + radius, knob_r, UI_GRAY_WHITE, fb);
}

static int measure_pill_w(theme_view_t *fb, int px, const char *label, int min_w) {
    const char *tr = translate(fb, label ? label : "");
    int w = ui_text_fixed_width_px(px, tr) + 22;
    return w < min_w ? min_w : w;
}

static void draw_pill_tag(theme_view_t *fb, int x, int cy, int h, int px, const char *label, bool dark, int *out_w) {
    const char *tr = translate(fb, label ? label : "");
    int w = measure_pill_w(fb, px, tr, 48);
    mogo_rect_t r = {x, cy - h / 2, w, h};
    ui_fill_round_rect_raw(fb, r, h / 2, dark ? UI_GRAY_BLACK : 0xe0);
    ui_text_fixed_vc(fb, r.x + r.w / 2, cy, px, tr, ALIGN_CENTER, dark);
    if (out_w) *out_w = w;
}

static void draw_pager_bar(theme_view_t *fb, unsigned page, unsigned total_pages, const char *prefix) {
    if (total_pages <= 1u) return;
    mogo_rect_t prev = pager_prev_rect();
    mogo_rect_t next = pager_next_rect();
    bool has_prev = page > 0u;
    bool has_next = page + 1u < total_pages;
    int cy = prev.y + prev.h / 2;
    draw_stroke_rect(fb, prev, 14, has_prev ? 2 : 1, has_prev ? 0x40 : 0xc0);
    ui_draw_icon(fb, prev.x + prev.w / 2, cy, 24, UI_ICON_CHEVRON_LEFT, has_prev ? UI_GRAY_BLACK : 0xb0);
    draw_stroke_rect(fb, next, 14, has_next ? 2 : 1, has_next ? 0x40 : 0xc0);
    ui_draw_icon(fb, next.x + next.w / 2, cy, 24, UI_ICON_CHEVRON_RIGHT, has_next ? UI_GRAY_BLACK : 0xb0);
    char label[64];
    if (prefix && prefix[0]) {
        snprintf(label, sizeof(label), "%s · %u / %u", translate(fb, prefix), page + 1u, total_pages);
    } else {
        snprintf(label, sizeof(label), "%u / %u", page + 1u, total_pages);
    }
    fitted_align(fb, 342, cy, comp_px_cap(21, 27), label, 360, ALIGN_CENTER, false);
}
static void draw_pack_emblem(theme_view_t *fb, mogo_rect_t box, const theme_bg_pack_summary_t *pack, unsigned index) {
    ui_fill_round_rect_raw(fb, box, 12, 0xe0);
    draw_stroke_rect(fb, box, 12, 1, 0xb0);
    int base_y = box.y + box.h - 20;
    int cx = box.x + box.w / 2;
    if (pack->rotation == THEME_BG_ROTATION_SOLAR_TERM) {
        epd_fill_circle(box.x + box.w - 30, box.y + 30, 11, 0x80, fb);
        fill_iso_triangle(fb, cx - 16, box.y + 44, base_y, 34, 0x50);
        fill_iso_triangle(fb, cx + 18, box.y + 54, base_y, 28, 0x80);
        ui_fill_rect_fast((mogo_rect_t){box.x + 14, base_y + 4, box.w - 28, 2}, 0x90, fb);
        return;
    }
    bool is_city = strstr(pack->code, "city") || strstr(pack->code, "arch") ||
                   strstr(pack->code, "urban") || (index % 2u == 1u);
    if (is_city) {
        static const int tw[] = {16, 22, 18, 16};
        static const int th[] = {46, 70, 54, 36};
        int cur_x = box.x + 20;
        for (unsigned i = 0; i < 4u; ++i) {
            int top = base_y - th[i];
            ui_fill_rect_fast((mogo_rect_t){cur_x, top, tw[i], th[i]}, (i == 1u) ? 0x30 : 0x60, fb);
            for (int wy = top + 6; wy + 4 < base_y; wy += 9) {
                ui_fill_rect_fast((mogo_rect_t){cur_x + 4, wy, tw[i] - 8, 3}, 0xe0, fb);
            }
            cur_x += tw[i] + 4;
        }
        ui_fill_rect_fast((mogo_rect_t){box.x + 14, base_y, box.w - 28, 2}, 0x40, fb);
    } else {
        // 亭台楼阁剪影 / Stylized tiered pavilion & pagoda emblem for landmark/heritage packs.
        fill_iso_triangle(fb, cx, box.y + 24, box.y + 44, 24, 0x30);
        ui_fill_rect_fast((mogo_rect_t){cx - 14, box.y + 44, 28, 14}, 0x60, fb);
        fill_iso_triangle(fb, cx, box.y + 50, box.y + 70, 32, 0x30);
        ui_fill_rect_fast((mogo_rect_t){cx - 18, box.y + 70, 36, base_y - (box.y + 70)}, 0x50, fb);
        ui_fill_rect_fast((mogo_rect_t){cx - 8, base_y - 16, 16, 16}, 0xd0, fb);
        ui_fill_rect_fast((mogo_rect_t){box.x + 16, base_y, box.w - 32, 3}, 0x30, fb);
    }
}

static void draw_gallery_strip(theme_view_t *fb, mogo_rect_t strip, unsigned index, bool installed) {
    ui_fill_round_rect_raw(fb, strip, 10, 0xe0);
    if (!installed) {
        ui_draw_icon(fb, strip.x + strip.w / 2, strip.y + strip.h / 2, 24, UI_ICON_DOWNLOAD, 0x60);
        return;
    }
    int base = strip.y + strip.h - 6;
    int x = strip.x + 16;
    for (unsigned i = 0; i < 11u && x + 16 < strip.x + strip.w - 10; ++i) {
        unsigned seed = (index * 7u + i * 5u + 3u) % 7u;
        int h = 12 + (int)seed * 4;
        uint8_t tone = (seed & 1u) ? 0x60 : 0x90;
        ui_fill_rect_fast((mogo_rect_t){x, base - h, 14, h}, tone, fb);
        x += 22;
    }
    ui_fill_rect_fast((mogo_rect_t){strip.x + 12, base, strip.w - 24, 1}, 0x80, fb);
}
static void system_nav(theme_view_t *fb) {
    ui_fill_rect_fast((mogo_rect_t){0, UI_NAV_TOP, 684, 1216 - UI_NAV_TOP}, UI_GRAY_WHITE, fb);
    ui_fill_rect_fast((mogo_rect_t){36, UI_NAV_TOP, 612, 1}, 0xd0, fb);

    int nav_px = comp_px_cap(23, 30);
    int icon_px = nav_px >= 28 ? 24 : 22;

    mogo_rect_t left = nav_back_button();
    draw_stroke_rect(fb, left, 31, 2, 0x70);
    const char *back_label = translate(fb, "返回上一页");
    int bw = ui_text_fixed_width_px(nav_px, back_label);
    int b_total = icon_px + 8 + bw;
    int b_start = left.x + (left.w - b_total) / 2;
    int cy = left.y + left.h / 2;
    ui_draw_icon(fb, b_start + icon_px / 2, cy, icon_px, UI_ICON_CHEVRON_LEFT, UI_GRAY_BLACK);
    ui_text_fixed_vc(fb, b_start + icon_px + 8, cy, nav_px, back_label, ALIGN_LEFT, false);

    mogo_rect_t right = nav_home_button();
    ui_fill_round_rect_raw(fb, right, 31, 0xe0);
    draw_stroke_rect(fb, right, 31, 2, 0x30);
    const char *home_label = translate(fb, "回到首页");
    int hw = ui_text_fixed_width_px(nav_px, home_label);
    int h_total = icon_px + 10 + hw;
    int h_start = right.x + (right.w - h_total) / 2;
    ui_draw_icon(fb, h_start + icon_px / 2, cy, icon_px, UI_ICON_HOUSE, UI_GRAY_BLACK);
    ui_text_fixed_vc(fb, h_start + icon_px + 10, cy, nav_px, home_label, ALIGN_LEFT, false);
}
static void draw_nav_pack_emblem(theme_view_t *fb, mogo_rect_t box, bool builtin, unsigned index) {
    ui_fill_round_rect_raw(fb, box, 12, 0xe0);
    draw_stroke_rect(fb, box, 12, 1, 0xb0);
    int base_y = box.y + box.h - 20;
    int cx = box.x + box.w / 2;
    if (builtin) {
        epd_fill_circle(box.x + box.w - 30, box.y + 30, 10, 0x80, fb);
        fill_iso_triangle(fb, cx - 16, box.y + 46, base_y, 34, 0x50);
        fill_iso_triangle(fb, cx + 18, box.y + 56, base_y, 28, 0x80);
        ui_fill_rect_fast((mogo_rect_t){box.x + 14, base_y + 4, box.w - 28, 2}, 0x80, fb);
        return;
    }
    if (index % 2u == 1u) {
        // 扁舟远水剪影 / Stylized boat and horizon emblem for ink nav packs.
        fill_iso_triangle(fb, cx + 4, box.y + 36, base_y - 12, 16, 0x60);
        ui_fill_rect_fast((mogo_rect_t){cx - 26, base_y - 10, 52, 8}, 0x30, fb);
        ui_fill_rect_fast((mogo_rect_t){cx - 18, base_y - 2, 36, 4}, 0x30, fb);
        ui_fill_rect_fast((mogo_rect_t){box.x + 14, base_y + 6, box.w - 28, 2}, 0x80, fb);
    } else {
        static const int tw[] = {14, 20, 16, 14};
        static const int th[] = {38, 62, 48, 32};
        int cur_x = box.x + 22;
        for (unsigned i = 0; i < 4u; ++i) {
            ui_fill_rect_fast((mogo_rect_t){cur_x, base_y - th[i], tw[i], th[i]}, (i == 1u) ? 0x30 : 0x60, fb);
            cur_x += tw[i] + 5;
        }
        ui_fill_rect_fast((mogo_rect_t){box.x + 14, base_y + 2, box.w - 28, 2}, 0x40, fb);
    }
}

static void render_nav_list_header(theme_view_t *fb) {
    ui_text_fixed_vc(fb, 36, 114, 50, "菜单栏背景", ALIGN_LEFT, false);
    text(fb, 550, 114, comp_px_cap(21, 28), fb->enabled ? "已开启" : "已关闭", ALIGN_RIGHT);
    draw_toggle_pill(fb, (mogo_rect_t){564, 93, 80, 42}, fb->enabled);
}

static void render_nav_background(theme_view_t *fb) {
    render_nav_list_header(fb);
    bool enabled = fb->enabled;

    // 实时预览主卡（叠加当前背景图与当前菜单栏主题图标） / Hero live preview card (backdrop + active nav theme).
    mogo_rect_t hero = nav_hero_rect();
    draw_stroke_rect(fb, hero, 22, 2, 0x70);
    mogo_rect_t preview = {hero.x + 14, hero.y + 14, 584, 122};
    if (enabled) {
        draw_stroke_rect(fb, preview, 14, 1, 0x90);
        int pill_px = comp_px_cap(15, 19);
        int pill_h = pill_px + 8;
        int pill_cy = preview.y + 17;
        draw_pill_tag(fb, preview.x + 10, pill_cy, pill_h, pill_px, "当前生效", true, NULL);
        const char *tname = nav_theme_name(nav_theme_of(fb->s->style));
        int tw = measure_pill_w(fb, pill_px, tname, 48);
        draw_pill_tag(fb, preview.x + preview.w - 10 - tw, pill_cy, pill_h, pill_px, tname, false, NULL);
        const int bar_w = 568;
        const int bar_h = (bar_w * (1216 - UI_NAV_TOP) + 342) / 684;
        nav_live_preview(fb->p.c,fb->s->style,fb->layer->pixels, preview.x + (preview.w - bar_w) / 2,
                            preview.y + preview.h - bar_h - 1, bar_w, 0);
        draw_stroke_rect(fb, preview, 14, 1, 0x90);
    } else {
        ui_fill_round_rect_raw(fb, preview, 14, 0xe0);
        draw_stroke_rect(fb, preview, 14, 1, 0xa0);
        ui_text_fixed_vc(fb, 342, preview.y + 42, comp_px_cap(24, 30),
                         "菜单栏背景已关闭", ALIGN_CENTER, false);
        fitted_align(fb, 342, preview.y + 82, comp_px_cap(18, 23),
                     "打开右上角开关即可恢复底栏背景", 548, ALIGN_CENTER, false);
    }

    char hero_title[128];
    char hero_sub[128];
    if (!enabled) {
        snprintf(hero_title, sizeof(hero_title), "%s", translate(fb, "当前未启用菜单栏背景"));
        snprintf(hero_sub, sizeof(hero_sub), "%s", translate(fb, "四个主页面底栏保持纯白"));
    } else {
        snprintf(hero_title, sizeof(hero_title), "%s · %s",
                 translate(fb, fb->active_name[0] ? fb->active_name : "内置精选"),
                 translate(fb, fb->item_name));
        snprintf(hero_sub, sizeof(hero_sub), translate(fb, "已装 %u / %u 张 · 四个主页面共用"),
                 (unsigned)fb->installed, (unsigned)fb->total);
    }

    mogo_rect_t manage_btn = nav_hero_manage_button();
    int meta_top = hero.y + 14 + 122;
    int meta_h = hero.h - (14 + 122);
    int text_w = manage_btn.x - (hero.x + 18) - 14;
    fitted(fb, hero.x + 18, meta_top + (meta_h * 33) / 100, comp_px_cap(24, 30), hero_title, text_w);
    fitted(fb, hero.x + 18, meta_top + (meta_h * 74) / 100, comp_px_cap(18, 23), hero_sub, text_w);

    draw_stroke_rect(fb, manage_btn, 14, 2, 0x30);
    int mcy = manage_btn.y + manage_btn.h / 2;
    ui_text_fixed_vc(fb, manage_btn.x + manage_btn.w / 2 - 10, mcy, comp_px_cap(21, 26),
                     "管理", ALIGN_CENTER, false);
    ui_draw_icon(fb, manage_btn.x + manage_btn.w - 22, mcy, 20, UI_ICON_CHEVRON_RIGHT, UI_GRAY_BLACK);

    // 背景系列标题与同步目录按钮 / Pack list heading and catalog sync button.
    int sec_cy = nav_list_sec_cy();
    text(fb, 36, sec_cy, comp_px_cap(23, 29), "背景系列", ALIGN_LEFT);
    mogo_rect_t sync_cat = nav_sync_catalog_button();
    bool cat_busy = fb->busy && !fb->s->detail;
    const char *cat_lbl = translate(fb, cat_busy ? "同步中…" : "同步目录");
    int cat_px = comp_px_cap(20, 26);
    int cw = ui_text_fixed_width_px(cat_px, cat_lbl);
    ui_draw_icon(fb, sync_cat.x + sync_cat.w - cw - 18, sec_cy, 22, UI_ICON_REFRESH_CW, UI_GRAY_BLACK);
    ui_text_fixed_vc(fb, sync_cat.x + sync_cat.w, sec_cy, cat_px, cat_lbl, ALIGN_RIGHT, false);

    const char *notice = fb->notice;
    if (notice[0]) {
        epd_fill_circle(44, 452, 4, fb->busy ? UI_GRAY_BLACK : 0x70, fb);
        fitted(fb, 58, 452, comp_px_cap(18, 23), notice, 590);
    }

    // 当前页菜单栏背景系列卡片（每页最多 3 张；首卡固定为内置精选） / Paginated pack cards (up to 3 per page; Built-in first).
    int p_title_px = comp_px_cap(25, 31);
    int p_pill_px = comp_px_cap(15, 19);
    int p_desc_px = comp_px_cap(18, 23);
    int p_meta_px = comp_px_cap(18, 23);
    unsigned total_packs = (1u+fb->layer->catalog.pack_count);
    unsigned start = fb->s->list * COMP_NAV_LIST_PER_PAGE;
    unsigned end = start + COMP_NAV_LIST_PER_PAGE;
    if (end > total_packs) end = total_packs;

    for (unsigned idx = start; idx < end; ++idx) {
        bool is_builtin = (idx == 0u);
        const theme_bg_pack_summary_t *p = is_builtin ? NULL : &fb->packs[idx - 1u];
        mogo_rect_t card = nav_pack_card_rect(idx - start);
        bool is_active = enabled && (is_builtin ? !fb->cloud
                                                : (fb->cloud && p && strcmp(p->code, fb->layer->choice.code) == 0));
        if (is_active) draw_stroke_rect(fb, card, 20, 3, UI_GRAY_BLACK);
        else draw_stroke_rect(fb, card, 20, 2, 0x80);

        mogo_rect_t thumb = {card.x + 16, card.y + 16, 124, card.h - 32};
        draw_nav_pack_emblem(fb, thumb, is_builtin, idx);

        int tx = card.x + 156;
        int ty = card.y + (card.h * 24) / 100;
        const char *pname = is_builtin ? translate(fb, "内置精选") : (p->name[0] ? translate(fb, p->name) : p->code);
        char shown_name[THEME_BG_NAME_MAX];
        snprintf(shown_name, sizeof(shown_name), "%s", pname);
        int max_title_w = is_active ? 194 : 272;
        while (*shown_name && ui_text_fixed_width_px(p_title_px, shown_name) > max_title_w) {
            size_t n = strlen(shown_name) - 1;
            while (n && ((unsigned char)shown_name[n] & 192u) == 128u) --n;
            shown_name[n] = 0;
        }
        ui_text_fixed_vc(fb, tx, ty, p_title_px, shown_name, ALIGN_LEFT, false);
        int pill_x = tx + ui_text_fixed_width_px(p_title_px, shown_name) + 10;
        int pill_h = p_pill_px + 10;
        if (is_active) {
            int pw = 0;
            draw_pill_tag(fb, pill_x, ty, pill_h, p_pill_px, "使用中", true, &pw);
            pill_x += pw + 8;
        }
        const char *src_lbl = is_builtin ? "内置" : "官网";
        int src_w = measure_pill_w(fb, p_pill_px, src_lbl, 48);
        if (pill_x + src_w < card.x + card.w - 38) {
            draw_pill_tag(fb, pill_x, ty, pill_h, p_pill_px, src_lbl, false, NULL);
        }

        const char *desc = is_builtin ? "远山落日、猫的书房、星际漫游、旷野列车"
            : (p->description[0] ? p->description : "官网底栏系列，支持整套或单张下载");
        fitted(fb, tx, card.y + (card.h * 53) / 100, p_desc_px, desc, 408);

        int bar_cy = card.y + (card.h * 79) / 100;
        unsigned inst = is_builtin ? (APP_NAV_BG_COUNT - 1u) : (unsigned)p->installed_count;
        unsigned tot = is_builtin ? (APP_NAV_BG_COUNT - 1u) : (unsigned)p->total_count;
        if (inst > 0u && tot > 0u) {
            mogo_rect_t track = {tx, bar_cy - 5, 272, 10};
            ui_fill_round_rect_raw(fb, track, 5, 0xd0);
            int fill_w = (track.w * (int)inst) / (int)tot;
            if (fill_w < 10) fill_w = 10;
            if (fill_w > track.w) fill_w = track.w;
            ui_fill_round_rect_raw(fb, (mogo_rect_t){track.x, track.y, fill_w, track.h}, 5, UI_GRAY_BLACK);
            char ratio[32];
            snprintf(ratio, sizeof(ratio), "%u / %u", inst, tot);
            text(fb, tx + 286, bar_cy, p_meta_px, ratio, ALIGN_LEFT);
        } else if (tot > 0u) {
            char uninst[64];
            snprintf(uninst, sizeof(uninst), translate(fb, "未下载 · 共 %u 张，点击进入在线安装"), tot);
            fitted(fb, tx, bar_cy, p_meta_px, uninst, 408);
        } else {
            fitted(fb, tx, bar_cy, p_meta_px, "点此进入查看并同步画面", 408);
        }
        ui_draw_icon(fb, card.x + card.w - 26, card.y + card.h / 2, 26, UI_ICON_CHEVRON_RIGHT, UI_GRAY_BLACK);
    }

    unsigned pages = theme_pages(fb->s);
    if (pages > 1u) {
        draw_pager_bar(fb, fb->s->list, pages, "背景系列");
    } else {
        fitted_align(fb, 342, 1072, comp_px_cap(18, 23),
                     "未来新系列可由官网下发，点「同步目录」即可发现与安装",
                     612, ALIGN_CENTER, false);
    }
}

static void render_nav_pack_header(theme_view_t *fb) {
    ui_draw_icon(fb, 48, 114, 32, UI_ICON_CHEVRON_LEFT, UI_GRAY_BLACK);
    const char *title = fb->s->builtin
        ? "内置精选"
        : (fb->pack->name[0] ? fb->pack->name : fb->pack->code);

    char count_lbl[36];
    if (fb->s->builtin) {
        snprintf(count_lbl, sizeof(count_lbl), "%s %u / %u",
                 translate(fb, "内置"), (unsigned)(APP_NAV_BG_COUNT - 1u), (unsigned)(APP_NAV_BG_COUNT - 1u));
    } else {
        snprintf(count_lbl, sizeof(count_lbl), translate(fb, "已装 %u / %u"),
                 (unsigned)fb->pack->installed_count, (unsigned)fb->pack->total_count);
    }
    int cnt_px = comp_px_cap(19, 25);
    int pill_w = measure_pill_w(fb, cnt_px, count_lbl, 136);
    if (pill_w > 200) pill_w = 200;
    int pill_h = cnt_px + 14;
    mogo_rect_t count_pill = {648 - pill_w, 114 - pill_h / 2, pill_w, pill_h};
    draw_stroke_rect(fb, count_pill, pill_h / 2, 1, 0x90);
    ui_text_fixed_vc(fb, count_pill.x + count_pill.w / 2, 114, cnt_px, count_lbl, ALIGN_CENTER, false);

    fitted(fb, 74, 114, 42, title, count_pill.x - 86);
}

static void render_nav_pack(theme_view_t *fb) {
    render_nav_pack_header(fb);
    int title_px = comp_px_cap(24, 30);
    int pill_px = comp_px_cap(15, 19);
    int pill_h = pill_px + 10;

    if (fb->s->builtin) {
        // 内置精选：免联网说明条 + 4 张完整全景图卡一页排满（零翻页） / Built-in pack: single-page 4 panoramic cards.
        mogo_rect_t info = {36, 160, 612, 62};
        ui_fill_round_rect_raw(fb, info, 18, 0xe0);
        epd_fill_circle(60, 191, 4, UI_GRAY_BLACK, fb);
        const char *tip = fb->notice[0] ? fb->notice : "随固件内置，无需联网与 TF 卡，点选即刻生效";
        fitted(fb, 76, 191, comp_px_cap(18, 23), tip, 554);

        unsigned cur_bg = nav_background_of(fb->s->style);
        bool builtin_active = fb->enabled && !fb->cloud;
        for (unsigned i = 0; i < APP_NAV_BG_COUNT - 1u; ++i) {
            unsigned id = APP_NAV_BG_SUNSET + i;
            mogo_rect_t card = nav_builtin_card_rect(i);
            bool sel = builtin_active && cur_bg == (unsigned)id;
            draw_stroke_rect(fb, card, 20, sel ? 3 : 2, sel ? UI_GRAY_BLACK : 0x80);
            int cy = card.y + 32;
            const char *nm = translate(fb, nav_bg_name(id,fb->english));
            fitted(fb, card.x + 22, cy, title_px, nm, 320);
            int px = card.x + 22 + ui_text_fixed_width_px(title_px, nm) + 10;
            if (sel) {
                int pw = 0;
                draw_pill_tag(fb, px, cy, pill_h, pill_px, "使用中", true, &pw);
                px += pw + 8;
            }
            if (px + 54 < card.x + card.w - 56) {
                draw_pill_tag(fb, px, cy, pill_h, pill_px, "内置", false, NULL);
            }
            int cx = card.x + card.w - 32;
            if (sel) {
                epd_fill_circle(cx, cy, 15, UI_GRAY_BLACK, fb);
                ui_draw_icon(fb, cx, cy, 19, UI_ICON_CHECK, UI_GRAY_WHITE);
            } else {
                epd_draw_circle(cx, cy, 14, 0x80, fb);
                epd_draw_circle(cx, cy, 13, 0x80, fb);
            }
            ui_fill_rect_fast((mogo_rect_t){card.x + 18, card.y + 58, card.w - 36, 1}, 0xe0, fb);
            nav_builtin_preview(fb->p.c, id, card.x + 18, card.y + 70, 576);
        }
        fitted_align(fb, 342, 1068, comp_px_cap(18, 23),
                     "返回上一页可浏览与下载更多官网菜单栏系列",
                     612, ALIGN_CENTER, false);
        return;
    }

    // 官网菜单栏系列详情：顶部控制卡（整套同步 + 清空缓存）+ 每页 4 张全景图卡（支持单张下载）。
    // Official nav pack detail: fixed control card (sync + clear cache) + 4 panoramic cards/page (per-item download).
    mogo_rect_t ctrl = nav_pack_ctrl_rect();
    draw_stroke_rect(fb, ctrl, 22, 2, 0x70);

    mogo_rect_t sync_btn = nav_pack_sync_button();
    bool busy = fb->busy;
    unsigned missing = fb->pack->total_count > fb->pack->installed_count
        ? (unsigned)(fb->pack->total_count - fb->pack->installed_count) : 0u;
    bool need_download = !busy && (fb->pack->installed_count == 0 || missing > 0u);
    if (need_download) ui_fill_round_rect_raw(fb, sync_btn, 14, UI_GRAY_BLACK);
    else draw_stroke_rect(fb, sync_btn, 14, 2, UI_GRAY_BLACK);

    char sync_lbl[64];
    if (busy) snprintf(sync_lbl, sizeof(sync_lbl), "%s", translate(fb, "取消下载"));
    else if (fb->pack->installed_count == 0) snprintf(sync_lbl, sizeof(sync_lbl), "%s", translate(fb, "在线下载全部背景"));
    else if (missing > 0u) snprintf(sync_lbl, sizeof(sync_lbl), translate(fb, "下载剩余 %u 张背景"), missing);
    else snprintf(sync_lbl, sizeof(sync_lbl), "%s", translate(fb, "检查并更新全部背景"));

    int sync_px = comp_px_cap(20, 26);
    int sy_cy = sync_btn.y + sync_btn.h / 2;
    if (!busy) {
        int sw = ui_text_fixed_width_px(sync_px, sync_lbl);
        int max_sw = sync_btn.w - 48;
        if (sw > max_sw) sw = max_sw;
        int start_x = sync_btn.x + (sync_btn.w - (22 + 8 + sw)) / 2;
        ui_draw_icon(fb, start_x + 11, sy_cy, 22, need_download ? UI_ICON_DOWNLOAD : UI_ICON_REFRESH_CW,
                     need_download ? UI_GRAY_WHITE : UI_GRAY_BLACK);
        fitted_align(fb, start_x + 30, sy_cy, sync_px, sync_lbl, max_sw, ALIGN_LEFT, need_download);
    } else {
        ui_text_fixed_vc(fb, sync_btn.x + sync_btn.w / 2, sy_cy, sync_px, sync_lbl,
                         ALIGN_CENTER, false);
    }

    mogo_rect_t clr_btn = nav_pack_clear_button();
    bool clr_enabled = !busy && fb->pack->installed_count > 0;
    draw_stroke_rect(fb, clr_btn, 14, clr_enabled ? 2 : 1, clr_enabled ? 0x50 : 0xb0);
    ui_text_fixed_ink_vc(fb, clr_btn.x + clr_btn.w / 2, clr_btn.y + clr_btn.h / 2,
                         comp_px_cap(19, 25), fb->s->confirm ? "再点确认" : "清空缓存",
                         ALIGN_CENTER, clr_enabled ? UI_GRAY_BLACK : 0x90);

    char status_line[128] = "";
    const char *notice = fb->notice;
    if (notice[0]) snprintf(status_line, sizeof(status_line), "%s", notice);
    else if (fb->s->gallery.count == 0)
        snprintf(status_line, sizeof(status_line), "%s", translate(fb, "尚未下载背景图 · 点上方按钮在线下载"));
    else if (fb->enabled && fb->cloud &&
             strcmp(fb->layer->choice.code, fb->pack->code) == 0 && fb->item_name[0])
        snprintf(status_line, sizeof(status_line), "%s：%s", translate(fb, "当前生效"), translate(fb, fb->item_name));
    else
        snprintf(status_line, sizeof(status_line), "%s", translate(fb, "已下载项点按即启用，未下载项点按可单独下载"));

    int st_cy = ctrl.y + 104;
    epd_fill_circle(64, st_cy, 4, (fb->pack->active || busy) ? UI_GRAY_BLACK : 0x90, fb);
    fitted(fb, 78, st_cy, comp_px_cap(18, 23), status_line, 552);

    if (fb->s->gallery.count == 0) {
        mogo_rect_t empty = {36, 356, 612, 232};
        ui_fill_round_rect_raw(fb, empty, 20, 0xe0);
        draw_stroke_rect(fb, empty, 20, 1, 0xa0);
        ui_draw_icon(fb, 342, empty.y + 72, 36, UI_ICON_DOWNLOAD, UI_GRAY_BLACK);
        ui_text_fixed_vc(fb, 342, empty.y + 132, comp_px_cap(25, 32), "尚未同步此系列清单",
                         ALIGN_CENTER, false);
        fitted_align(fb, 342, empty.y + 176, comp_px_cap(19, 25),
                     "点击上方「在线下载全部背景」即可获取并安装画面",
                     564, ALIGN_CENTER, false);
        return;
    }

    unsigned start = fb->s->page * COMP_NAV_PACK_PER_PAGE;
    unsigned end = start + COMP_NAV_PACK_PER_PAGE;
    if (end > fb->s->gallery.count) end = fb->s->gallery.count;

    for (unsigned idx = start; idx < end; ++idx) {
        unsigned slot = idx - start;
        const theme_bg_item_view_t *item = &fb->s->gallery.items[idx];
        mogo_rect_t card = nav_cloud_card_rect(slot);
        bool installed = item->installed;
        bool downloading = fb->busy && fb->s->nav &&
                           fb->current_key[0] &&
                           strcmp(fb->current_key, item->key) == 0 &&
                           (!fb->busy_pack[0] || strcmp(fb->busy_pack, fb->pack->code) == 0);
        bool sel = fb->enabled && fb->cloud &&
                   fb->pack->active && fb->active_index == (int8_t)idx;

        if (sel) draw_stroke_rect(fb, card, 20, 3, UI_GRAY_BLACK);
        else if (installed || downloading) draw_stroke_rect(fb, card, 20, 2, 0x70);
        else draw_stroke_rect(fb, card, 20, 1, 0xb0);

        int cy = card.y + 30;
        const char *nm = item->name[0] ? translate(fb, item->name) : item->key;
        fitted(fb, card.x + 22, cy, title_px, nm, 320);
        int px = card.x + 22 + ui_text_fixed_width_px(title_px, nm) + 10;
        const char *tag = sel ? "使用中" : downloading ? "下载中…" : installed ? "已下载" : "未下载";
        if (px + measure_pill_w(fb, pill_px, tag, 48) < card.x + card.w - 110) {
            draw_pill_tag(fb, px, cy, pill_h, pill_px, tag, sel, NULL);
        }

        if (installed) {
            int cx = card.x + card.w - 32;
            if (sel) {
                epd_fill_circle(cx, cy, 14, UI_GRAY_BLACK, fb);
                ui_draw_icon(fb, cx, cy, 18, UI_ICON_CHECK, UI_GRAY_WHITE);
            } else {
                epd_draw_circle(cx, cy, 13, 0x80, fb);
                epd_draw_circle(cx, cy, 12, 0x80, fb);
            }
            ui_fill_rect_fast((mogo_rect_t){card.x + 18, card.y + 54, card.w - 36, 1}, 0xe0, fb);
            if (!ui_nav_bg_draw(fb, slot + 1u, card.x + 20, card.y + 62, 572)) {
                fitted_align(fb, card.x + card.w / 2, card.y + 108, comp_px_cap(19, 24),
                             "此插图暂无法显示", card.w - 48, ALIGN_CENTER, false);
            }
        } else {
            text(fb, card.x + card.w - 22, cy, comp_px_cap(18, 22),
                 downloading ? "下载中…" : "点此下载", ALIGN_RIGHT);
            mogo_rect_t ph = {card.x + 18, card.y + 56, card.w - 36, 92};
            ui_fill_round_rect_raw(fb, ph, 12, 0xe0);
            ui_draw_icon(fb, ph.x + ph.w / 2, ph.y + 32, 24, UI_ICON_DOWNLOAD, 0x60);
            fitted_align(fb, ph.x + ph.w / 2, ph.y + 68, comp_px_cap(17, 22),
                         downloading ? "正在下载所选背景图…" : "未下载，点击单独获取此背景",
                         ph.w - 24, ALIGN_CENTER, false);
        }
    }

    draw_pager_bar(fb, fb->s->page, theme_pages(fb->s),
                   fb->pack->name[0] ? fb->pack->name : NULL);
}

/* ---- 视图 2A：主题背景总览（顶部固定预览 + 下半区左右翻页） / View 2A: Theme Overview (Paginated) ---- */

static void render_theme_list_header(theme_view_t *fb) {
    bool enabled = (fb->layer->choice.mode != THEME_BG_MODE_OFF);
    ui_text_fixed_vc(fb, 36, 114, 50, "主题背景", ALIGN_LEFT, false);
    text(fb, 550, 114, comp_px_cap(21, 28), enabled ? "已开启" : "已关闭", ALIGN_RIGHT);
    draw_toggle_pill(fb, (mogo_rect_t){564, 93, 80, 42}, enabled);
}

static void render_theme_list(theme_view_t *fb) {
    render_theme_list_header(fb);
    theme_bg_mode_t mode = fb->layer->choice.mode;
    bool enabled = (mode != THEME_BG_MODE_OFF);

    // 实时预览主卡 / Hero live preview card.
    mogo_rect_t hero = theme_hero_rect();
    draw_stroke_rect(fb, hero, 22, 2, 0x70);
    mogo_rect_t preview = {hero.x + 14, hero.y + 14, 584, 164};
    bool has_live = enabled && fb->cloud &&
                    theme_live_preview(fb->p.c,fb->layer->pixels, preview, 14, 68);
    if (has_live) {
        draw_stroke_rect(fb, preview, 14, 1, 0x90);
        int brand_px = comp_px_cap(16, 20);
        int brand_h = brand_px + 10;
        mogo_rect_t brand_pill = {294, preview.y + 10, 96, brand_h};
        ui_fill_round_rect_raw(fb, brand_pill, brand_h / 2, UI_GRAY_WHITE);
        ui_text_fixed_vc(fb, brand_pill.x + brand_pill.w / 2, brand_pill.y + brand_pill.h / 2,
                         brand_px, "mogo", ALIGN_CENTER, false);
        int act_px = comp_px_cap(16, 21);
        draw_pill_tag(fb, preview.x + 12, preview.y + preview.h - 22, act_px + 10, act_px, "当前生效", true, NULL);
    } else {
        ui_fill_round_rect_raw(fb, preview, 14, 0xe0);
        draw_stroke_rect(fb, preview, 14, 1, 0xa0);
        ui_text_fixed_vc(fb, 342, preview.y + 62, comp_px_cap(24, 31),
                         enabled ? "尚未下载主题画面" : "主题背景已关闭", ALIGN_CENTER, false);
        fitted_align(fb, 342, preview.y + 108, comp_px_cap(18, 24),
                     enabled ? "点下方系列进入并在线下载背景图" : "打开右上角开关即可恢复顶部背景",
                     548, ALIGN_CENTER, false);
    }

    const theme_bg_pack_summary_t *active_pack = fb->active;
    char hero_title[128];
    char hero_sub[128];
    if (!enabled) {
        snprintf(hero_title, sizeof(hero_title), "%s", translate(fb, "当前未启用顶部背景"));
        snprintf(hero_sub, sizeof(hero_sub), "%s", translate(fb, "首页与书架顶部将保持纯白"));
    } else {
        if (fb->cloud && fb->active_name[0] && fb->item_name[0]) {
            snprintf(hero_title, sizeof(hero_title), "%s · %s",
                     translate(fb, fb->active_name), translate(fb, fb->item_name));
        } else if (active_pack && active_pack->name[0]) {
            snprintf(hero_title, sizeof(hero_title), "%s", translate(fb, active_pack->name));
        } else {
            snprintf(hero_title, sizeof(hero_title), "%s", translate(fb, "二十四节气"));
        }
        const char *mode_desc = mode == THEME_BG_MODE_FIXED ? translate(fb, "固定单张显示")
            : (active_pack && active_pack->rotation == THEME_BG_ROTATION_DAILY)
                ? translate(fb, "每日自动轮换") : translate(fb, "节气自动轮转");
        unsigned inst = active_pack ? active_pack->installed_count : fb->installed;
        unsigned tot = active_pack ? active_pack->total_count : fb->total;
        snprintf(hero_sub, sizeof(hero_sub), translate(fb, "%s · 已装 %u / %u 张"), mode_desc, inst, tot);
    }

    mogo_rect_t manage_btn = theme_hero_manage_button();
    int meta_top = hero.y + 14 + 164;
    int meta_h = hero.h - (14 + 164);
    int text_w = manage_btn.x - (hero.x + 18) - 14;
    fitted(fb, hero.x + 18, meta_top + (meta_h * 33) / 100, comp_px_cap(24, 30), hero_title, text_w);
    fitted(fb, hero.x + 18, meta_top + (meta_h * 73) / 100, comp_px_cap(18, 23), hero_sub, text_w);

    draw_stroke_rect(fb, manage_btn, 14, 2, 0x30);
    int mcy = manage_btn.y + manage_btn.h / 2;
    ui_text_fixed_vc(fb, manage_btn.x + manage_btn.w / 2 - 10, mcy, comp_px_cap(21, 26),
                     "管理", ALIGN_CENTER, false);
    ui_draw_icon(fb, manage_btn.x + manage_btn.w - 22, mcy, 20, UI_ICON_CHEVRON_RIGHT, UI_GRAY_BLACK);

    // 主题系列栏与同步目录按钮 / Theme packs header and catalog sync action.
    int sec_cy = theme_list_sec_cy();
    text(fb, 36, sec_cy, comp_px_cap(23, 29), "主题系列", ALIGN_LEFT);
    mogo_rect_t sync_cat = theme_sync_catalog_button();
    bool cat_busy = fb->busy && !fb->s->detail;
    const char *cat_lbl = translate(fb, cat_busy ? "同步中…" : "同步目录");
    int cat_px = comp_px_cap(20, 26);
    int cw = ui_text_fixed_width_px(cat_px, cat_lbl);
    ui_draw_icon(fb, sync_cat.x + sync_cat.w - cw - 18, sec_cy, 22, UI_ICON_REFRESH_CW, UI_GRAY_BLACK);
    ui_text_fixed_vc(fb, sync_cat.x + sync_cat.w, sec_cy, cat_px, cat_lbl, ALIGN_RIGHT, false);

    // 同步状态条固定在系列标题下方 / Fixed sync status line below section heading.
    const char *list_notice = fb->notice;
    if (list_notice[0]) {
        epd_fill_circle(44, 490, 4, fb->busy ? UI_GRAY_BLACK : 0x70, fb);
        fitted(fb, 58, 490, comp_px_cap(18, 23), list_notice, 590);
    }

    // 当前页主题系列卡片（每页最多 3 张） / Current page of theme pack cards (up to 3 per page).
    int p_title_px = comp_px_cap(25, 31);
    int p_pill_px = comp_px_cap(15, 19);
    int p_desc_px = comp_px_cap(18, 23);
    int p_meta_px = comp_px_cap(18, 23);
    unsigned start = fb->s->list * COMP_THEME_LIST_PER_PAGE;
    unsigned end = start + COMP_THEME_LIST_PER_PAGE;
    if (end > fb->layer->catalog.pack_count) end = fb->layer->catalog.pack_count;
    for (unsigned idx = start; idx < end; ++idx) {
        const theme_bg_pack_summary_t *p = &fb->packs[idx];
        mogo_rect_t card = theme_pack_card_rect(idx - start);
        bool is_active = enabled && p->active;
        if (is_active) draw_stroke_rect(fb, card, 20, 3, UI_GRAY_BLACK);
        else draw_stroke_rect(fb, card, 20, 2, 0x80);

        mogo_rect_t thumb = {card.x + 16, card.y + 16, 124, card.h - 32};
        if (is_active && enabled && fb->cloud &&
            theme_live_preview(fb->p.c,fb->layer->pixels, thumb, 12, 24)) {
            draw_stroke_rect(fb, thumb, 12, 1, 0x80);
        } else {
            draw_pack_emblem(fb, thumb, p, idx);
        }

        int tx = card.x + 156;
        int ty = card.y + (card.h * 24) / 100;
        const char *pname = p->name[0] ? translate(fb, p->name) : p->code;
        char shown_name[THEME_BG_NAME_MAX];
        snprintf(shown_name, sizeof(shown_name), "%s", pname);
        int max_title_w = is_active ? 194 : 272;
        while (*shown_name && ui_text_fixed_width_px(p_title_px, shown_name) > max_title_w) {
            size_t n = strlen(shown_name) - 1;
            while (n && ((unsigned char)shown_name[n] & 192u) == 128u) --n;
            shown_name[n] = 0;
        }
        ui_text_fixed_vc(fb, tx, ty, p_title_px, shown_name, ALIGN_LEFT, false);
        int pill_x = tx + ui_text_fixed_width_px(p_title_px, shown_name) + 10;
        int pill_h = p_pill_px + 10;
        if (is_active) {
            int pw = 0;
            draw_pill_tag(fb, pill_x, ty, pill_h, p_pill_px, "使用中", true, &pw);
            pill_x += pw + 8;
        }
        const char *rot_lbl = p->rotation == THEME_BG_ROTATION_SOLAR_TERM ? "节气轮转" : "每日轮换";
        int rot_w = measure_pill_w(fb, p_pill_px, rot_lbl, 64);
        if (pill_x + rot_w < card.x + card.w - 38) {
            draw_pill_tag(fb, pill_x, ty, pill_h, p_pill_px, rot_lbl, false, NULL);
        }

        const char *desc = p->description[0] ? p->description
            : (p->rotation == THEME_BG_ROTATION_SOLAR_TERM
                ? "传统水墨风，随节气日历自动切换" : "云端主题系列，按日自动轮换");
        fitted(fb, tx, card.y + (card.h * 53) / 100, p_desc_px, desc, 408);

        int bar_cy = card.y + (card.h * 79) / 100;
        if (p->installed_count > 0 && p->total_count > 0) {
            mogo_rect_t track = {tx, bar_cy - 5, 272, 10};
            ui_fill_round_rect_raw(fb, track, 5, 0xd0);
            int fill_w = (track.w * (int)p->installed_count) / (int)p->total_count;
            if (fill_w < 10) fill_w = 10;
            if (fill_w > track.w) fill_w = track.w;
            ui_fill_round_rect_raw(fb, (mogo_rect_t){track.x, track.y, fill_w, track.h}, 5, UI_GRAY_BLACK);
            char ratio[32];
            snprintf(ratio, sizeof(ratio), "%u / %u", (unsigned)p->installed_count, (unsigned)p->total_count);
            text(fb, tx + 286, bar_cy, p_meta_px, ratio, ALIGN_LEFT);
        } else if (p->total_count > 0) {
            char uninst[64];
            snprintf(uninst, sizeof(uninst), translate(fb, "未下载 · 共 %u 张，点击进入在线安装"), (unsigned)p->total_count);
            fitted(fb, tx, bar_cy, p_meta_px, uninst, 408);
        } else {
            fitted(fb, tx, bar_cy, p_meta_px, "点此进入查看并同步画面", 408);
        }

        ui_draw_icon(fb, card.x + card.w - 26, card.y + card.h / 2, 26, UI_ICON_CHEVRON_RIGHT, UI_GRAY_BLACK);
    }

    unsigned total_pages = theme_pages(fb->s);
    if (total_pages > 1u) {
        draw_pager_bar(fb, fb->s->list, total_pages, NULL);
    } else {
        fitted_align(fb, 342, 1072, comp_px_cap(18, 23),
                     "未来新主题可由平台下发，点「同步目录」即可发现与安装",
                     612, ALIGN_CENTER, false);
    }
}

/* ---- 视图 2B：主题系列详情页（顶部固定控制 + 下半区左右翻页） / View 2B: Theme Pack Detail (Paginated) ---- */

static void render_theme_pack_header(theme_view_t *fb) {
    ui_draw_icon(fb, 48, 114, 32, UI_ICON_CHEVRON_LEFT, UI_GRAY_BLACK);
    const char *title = fb->pack->name[0] ? fb->pack->name : fb->pack->code;

    char count_lbl[36];
    snprintf(count_lbl, sizeof(count_lbl), translate(fb, "已装 %u / %u"),
             (unsigned)fb->pack->installed_count, (unsigned)fb->pack->total_count);
    int cnt_px = comp_px_cap(19, 25);
    int pill_w = measure_pill_w(fb, cnt_px, count_lbl, 136);
    if (pill_w > 200) pill_w = 200;
    int pill_h = cnt_px + 14;
    mogo_rect_t count_pill = {648 - pill_w, 114 - pill_h / 2, pill_w, pill_h};
    draw_stroke_rect(fb, count_pill, pill_h / 2, 1, 0x90);
    ui_text_fixed_vc(fb, count_pill.x + count_pill.w / 2, 114, cnt_px, count_lbl, ALIGN_CENTER, false);

    fitted(fb, 74, 114, 42, title, count_pill.x - 86);
}

static void render_theme_pack(theme_view_t *fb) {
    render_theme_pack_header(fb);
    theme_bg_mode_t mode = fb->layer->choice.mode;
    bool is_solar = (fb->pack->rotation==THEME_BG_ROTATION_SOLAR_TERM);

    // 统一控制卡 / Unified fixed control card.
    mogo_rect_t ctrl = theme_pack_ctrl_rect();
    draw_stroke_rect(fb, ctrl, 22, 2, 0x70);

    mogo_rect_t seg_bg = {54, ctrl.y + 14, 576, 52};
    ui_fill_round_rect_raw(fb, seg_bg, 15, 0xe0);
    const char *auto_lbl = fb->pack->rotation == THEME_BG_ROTATION_SOLAR_TERM ? "节气自动轮转" : "每日自动轮换";
    const char *tab_labels[2] = {auto_lbl, "固定单张显示"};
    int tab_px = comp_px_cap(21, 26);
    for (unsigned i = 0; i < 2u; ++i) {
        mogo_rect_t tab = theme_pack_mode_tab(i);
        bool active = fb->pack->active &&
                      ((i == 0u && mode == THEME_BG_MODE_AUTO) || (i == 1u && mode == THEME_BG_MODE_FIXED));
        if (active) ui_fill_round_rect_raw(fb, tab, 12, UI_GRAY_BLACK);
        fitted_align(fb, tab.x + tab.w / 2, tab.y + tab.h / 2, tab_px,
                     tab_labels[i], tab.w - 16, ALIGN_CENTER, active);
    }

    mogo_rect_t sync_btn = theme_pack_sync_button();
    bool busy = fb->busy;
    unsigned missing = fb->pack->total_count > fb->pack->installed_count
        ? (unsigned)(fb->pack->total_count - fb->pack->installed_count) : 0u;
    bool need_download = !busy && (fb->pack->installed_count == 0 || missing > 0u);
    if (need_download) ui_fill_round_rect_raw(fb, sync_btn, 14, UI_GRAY_BLACK);
    else draw_stroke_rect(fb, sync_btn, 14, 2, UI_GRAY_BLACK);

    char sync_lbl[64];
    if (busy) snprintf(sync_lbl, sizeof(sync_lbl), "%s", translate(fb, "取消下载"));
    else if (fb->pack->installed_count == 0) snprintf(sync_lbl, sizeof(sync_lbl), "%s", translate(fb, "在线下载全部背景"));
    else if (missing > 0u) snprintf(sync_lbl, sizeof(sync_lbl), translate(fb, "下载剩余 %u 张背景"), missing);
    else snprintf(sync_lbl, sizeof(sync_lbl), "%s", translate(fb, "检查并更新全部背景"));

    int sync_px = comp_px_cap(20, 26);
    int sy_cy = sync_btn.y + sync_btn.h / 2;
    if (!busy) {
        int sw = ui_text_fixed_width_px(sync_px, sync_lbl);
        int max_sw = sync_btn.w - 48;
        if (sw > max_sw) sw = max_sw;
        int start_x = sync_btn.x + (sync_btn.w - (22 + 8 + sw)) / 2;
        ui_draw_icon(fb, start_x + 11, sy_cy, 22, need_download ? UI_ICON_DOWNLOAD : UI_ICON_REFRESH_CW,
                     need_download ? UI_GRAY_WHITE : UI_GRAY_BLACK);
        fitted_align(fb, start_x + 30, sy_cy, sync_px, sync_lbl, max_sw, ALIGN_LEFT, need_download);
    } else {
        ui_text_fixed_vc(fb, sync_btn.x + sync_btn.w / 2, sy_cy, sync_px, sync_lbl,
                         ALIGN_CENTER, false);
    }

    mogo_rect_t clr_btn = theme_pack_clear_button();
    bool clr_enabled = !busy && fb->pack->installed_count > 0;
    draw_stroke_rect(fb, clr_btn, 14, clr_enabled ? 2 : 1, clr_enabled ? 0x50 : 0xb0);
    ui_text_fixed_ink_vc(fb, clr_btn.x + clr_btn.w / 2, clr_btn.y + clr_btn.h / 2,
                         comp_px_cap(19, 25), fb->s->confirm ? "再点确认" : "清空缓存",
                         ALIGN_CENTER, clr_enabled ? UI_GRAY_BLACK : 0x90);

    char status_line[128] = "";
    if (fb->notice[0]) snprintf(status_line, sizeof(status_line), "%s", fb->notice);
    else if (!fb->pack->active || mode == THEME_BG_MODE_OFF)
        snprintf(status_line, sizeof(status_line), "%s", translate(fb, "未启用此系列 · 点上方模式或任意已下载画面立即启用"));
    else if (!fb->pack->installed_count)
        snprintf(status_line, sizeof(status_line), "%s", translate(fb, "尚未下载背景图 · 点上方按钮在线下载"));
    else if (mode == THEME_BG_MODE_FIXED && fb->active_index >= 0 &&
             (unsigned)fb->active_index < fb->s->gallery.count) {
        snprintf(status_line, sizeof(status_line), translate(fb, "当前固定显示：%s（不参与自动轮换）"),
                 translate(fb, fb->s->gallery.items[fb->active_index].name));
    } else if (fb->active_index >= 0 && (unsigned)fb->active_index < fb->s->gallery.count) {
        snprintf(status_line, sizeof(status_line), translate(fb, "当前自动轮换：%s · 点击任意画面即可固定"),
                 translate(fb, fb->s->gallery.items[fb->active_index].name));
    } else {
        snprintf(status_line, sizeof(status_line), "%s", translate(fb, "请先校准时间或点选下方画面固定显示"));
    }
    int st_cy = ctrl.y + 168;
    epd_fill_circle(64, st_cy, 4, (fb->pack->active || busy) ? UI_GRAY_BLACK : 0x90, fb);
    fitted(fb, 78, st_cy, comp_px_cap(18, 23), status_line, 552);

    // 自适应分页画廊区：节气 4×3（春夏 12 / 秋冬 12）vs 通用 2×3（每页 6 张）
    // Adaptive paginated grid: 4x3 solar (Spring-Summer 12 / Autumn-Winter 12) vs 2x3 custom gallery (6/page).
    if (is_solar) {
        static const char *const seasons[4] = {"春", "夏", "秋", "冬"};
        int s_px = comp_px_cap(16, 21);
        int p_px = comp_px_cap(14, 18);
        int name_px = comp_px_cap(27, 34);
        int sub_px = comp_px_cap(16, 21);
        unsigned start = fb->s->page * COMP_THEME_SOLAR_PER_PAGE;
        unsigned end = start + COMP_THEME_SOLAR_PER_PAGE;
        if (end > THEME_BG_TERM_COUNT) end = THEME_BG_TERM_COUNT;

        for (unsigned i = start; i < end; ++i) {
            const theme_bg_item_view_t *item = &fb->s->gallery.items[i];
            mogo_rect_t cell = theme_bg_term_cell(i - start);
            bool installed = item->installed;
            bool downloading = fb->busy &&
                (theme_bg_term_find_key(fb->current_key) == (int8_t)i ||
                 (fb->current_key[0] && strcmp(fb->current_key, item->key) == 0));
            bool is_pinned = fb->pack->active && mode == THEME_BG_MODE_FIXED && fb->active_index == (int8_t)i;
            bool is_auto = fb->pack->active && mode == THEME_BG_MODE_AUTO && fb->active_index == (int8_t)i;

            if (is_pinned || is_auto) draw_stroke_rect(fb, cell, 16, 3, UI_GRAY_BLACK);
            else if (installed || downloading) draw_stroke_rect(fb, cell, 16, 2, 0x80);
            else draw_stroke_rect(fb, cell, 16, 1, 0xb0);

            int top_cy = cell.y + (cell.h * 19) / 100;
            static const char *const short_seasons[] = {"Sp", "Su", "Au", "Wi"};
            const char *season = fb->english && (is_pinned || is_auto) ? short_seasons[i / 6u] : seasons[i / 6u];
            text(fb, cell.x + 14, top_cy, s_px, season, ALIGN_LEFT);
            if (is_pinned || is_auto) {
                const char *tag = is_pinned ? "固定" : "当前";
                int pw = measure_pill_w(fb, p_px, tag, 46);
                int ph = p_px + 8;
                mogo_rect_t pill = {cell.x + cell.w - 8 - pw, top_cy - ph / 2, pw, ph};
                ui_fill_round_rect_raw(fb, pill, ph / 2, UI_GRAY_BLACK);
                ui_text_fixed_vc(fb, pill.x + pill.w / 2, top_cy, p_px, tag, ALIGN_CENTER, true);
            } else if (installed) {
                epd_fill_circle(cell.x + cell.w - 18, top_cy, 4, UI_GRAY_BLACK, fb);
            } else {
                epd_draw_circle(cell.x + cell.w - 18, top_cy, 4, 0xa0, fb);
            }

            ui_text_fixed_vc(fb, cell.x + cell.w / 2, cell.y + (cell.h * 52) / 100,
                             name_px, item->name, ALIGN_CENTER, false);
            const char *sub = downloading ? "下载中…" : is_pinned ? "已固定"
                : is_auto ? "节气轮转" : installed ? "已下载" : "未下载";
            fitted_align(fb, cell.x + cell.w / 2, cell.y + (cell.h * 82) / 100,
                         sub_px, sub, cell.w - 12, ALIGN_CENTER, false);
        }
        fitted_align(fb, 342, 956, comp_px_cap(18, 23),
                     "已下载节气点按即固定展示，未下载节气点按可单独下载",
                     612, ALIGN_CENTER, false);
        draw_pager_bar(fb, fb->s->page, 2u, fb->s->page == 0u ? "春夏节气" : "秋冬节气");
    } else if (fb->s->gallery.count == 0) {
        mogo_rect_t empty = {36, theme_pack_grid_top() + 40, 612, 232};
        ui_fill_round_rect_raw(fb, empty, 20, 0xe0);
        draw_stroke_rect(fb, empty, 20, 1, 0xa0);
        ui_draw_icon(fb, 342, empty.y + 72, 36, UI_ICON_DOWNLOAD, UI_GRAY_BLACK);
        ui_text_fixed_vc(fb, 342, empty.y + 132, comp_px_cap(25, 32), "尚未同步此系列清单",
                         ALIGN_CENTER, false);
        fitted_align(fb, 342, empty.y + 176, comp_px_cap(19, 25),
                     "点击上方「在线下载全部背景」即可获取并安装画面",
                     564, ALIGN_CENTER, false);
    } else {
        int g_title_px = comp_px_cap(22, 28);
        int g_sub_px = comp_px_cap(16, 21);
        int g_pill_px = comp_px_cap(14, 19);
        unsigned start = fb->s->page * COMP_THEME_GALLERY_PER_PAGE;
        unsigned end = start + COMP_THEME_GALLERY_PER_PAGE;
        if (end > fb->s->gallery.count) end = fb->s->gallery.count;
        for (unsigned idx = start; idx < end; ++idx) {
            const theme_bg_item_view_t *item = &fb->s->gallery.items[idx];
            mogo_rect_t cell = theme_pack_gallery_cell(idx - start);
            bool installed = item->installed;
            bool downloading = fb->busy && fb->current_key[0] &&
                               strcmp(fb->current_key, item->key) == 0 &&
                               (!fb->busy_pack[0] || strcmp(fb->busy_pack, fb->pack->code) == 0);
            bool is_pinned = fb->pack->active && mode == THEME_BG_MODE_FIXED && fb->active_index == (int8_t)idx;
            bool is_auto = fb->pack->active && mode == THEME_BG_MODE_AUTO && fb->active_index == (int8_t)idx;

            if (is_pinned || is_auto) draw_stroke_rect(fb, cell, 18, 3, UI_GRAY_BLACK);
            else if (installed || downloading) draw_stroke_rect(fb, cell, 18, 2, 0x70);
            else draw_stroke_rect(fb, cell, 18, 1, 0xb0);

            draw_gallery_strip(fb, (mogo_rect_t){cell.x + 14, cell.y + 12, cell.w - 28, 46}, idx, installed);
            fitted(fb, cell.x + 16, cell.y + 58 + (cell.h - 58) * 32 / 100,
                   g_title_px, item->name[0] ? item->name : item->key, cell.w - 32);

            int bot_cy = cell.y + 58 + (cell.h - 58) * 74 / 100;
            const char *sub_txt = item->subtitle[0] ? item->subtitle : item->key;
            if (is_pinned || is_auto) {
                const char *tag = is_pinned ? "已固定" : "当前";
                int pw = measure_pill_w(fb, g_pill_px, tag, 62);
                int ph = g_pill_px + 8;
                fitted(fb, cell.x + 16, bot_cy, g_sub_px, sub_txt, cell.w - 36 - pw);
                mogo_rect_t pill = {cell.x + cell.w - 12 - pw, bot_cy - ph / 2, pw, ph};
                ui_fill_round_rect_raw(fb, pill, ph / 2, UI_GRAY_BLACK);
                ui_text_fixed_vc(fb, pill.x + pill.w / 2, bot_cy, g_pill_px, tag, ALIGN_CENTER, true);
            } else {
                const char *st_lbl = downloading ? "下载中…" : installed ? "已下载" : "点此下载";
                int sw = ui_text_fixed_width_px(g_sub_px, translate(fb, st_lbl));
                fitted(fb, cell.x + 16, bot_cy, g_sub_px, sub_txt, cell.w - 40 - sw);
                text(fb, cell.x + cell.w - 14, bot_cy, g_sub_px, st_lbl, ALIGN_RIGHT);
            }
        }
        draw_pager_bar(fb, fb->s->page, theme_pages(fb->s), NULL);
    }
}

#define T(zh,en) (english?(en):(zh))
static const char *issue(theme_failure_t error,bool english) {
    switch (error) {
    case THEME_NETWORK: return T("清单下载失败，请重试","List download failed. Retry.");
    case THEME_INDEX: return T("签名目录验证失败","Signed index rejected");
    case THEME_METADATA: return T("清单内容不匹配","Invalid theme list");
    case THEME_MEMORY: return T("内存不足，请稍后重试","Not enough memory");
    case THEME_ART: return T("图片下载失败，请重试","Image download failed. Retry.");
    case THEME_HASH: return T("图片校验失败","Image verification failed");
    case THEME_DECODE: return T("图片解码失败","Image decoding failed");
    default: return T("同步失败，已保留原内容","Sync failed. Kept old art");
    }
}
static const char *status(const theme_service_t *s,bool english) {
    weather_status_t state=s->status;
    switch (state) {
    case APP_WEATHER_LOADING: return T("正在同步，返回可取消","Syncing. Back to cancel");
    case WX_STORAGE: return T("保存失败","Save failed");
    case WX_READY: return T("已保存","Saved");
    case WX_SYNCED: return T("同步完成","Synced");
    case WX_CLEARED: return T("已清除","Cleared");
    case WX_NO_CHANNEL: return T("服务未配置","Service unavailable");
    case WX_CLOCK: return T("请校准时间","Set the clock");
    case WX_OFFLINE: return T("请连接 Wi-Fi","Connect Wi-Fi");
    case WX_NO_CARD: return T("请检查 TF 卡","Check TF card");
    case WX_DISABLED: return T("系列已停用","Disabled");
    case WX_EMPTY: return T("暂无资源","No images");
    case WX_IDLE: return "";
    default: return issue(s->failure,english);
    }
}
void theme_draw(painter_t p,const theme_screen_t *s,bool english) {
    const theme_service_t *service=&s->service;
    const theme_layer_t *l=s->nav?&service->menu:&service->header;
    theme_view_t view={.p=p,.s=s,.layer=l,.english=english,.busy=s->pending || service->job,
        .active_index=-1,.cloud=l->pixels!=NULL,.item_name=l->name,.active_name="",
        .notice=status(service,english),.current_key="",.busy_pack=""};
    for (unsigned i=0;i<l->catalog.pack_count;i++) {
        const theme_bg_catalog_pack_t *e=&l->catalog.packs[i];
        bool active=!strcmp(e->code,l->choice.code);
        view.packs[i]=(theme_bg_pack_summary_t){e->code,e->name,e->description,l->installed[i],
            e->total_count,e->rotation,active};
        if (active) {
            view.active=&view.packs[i];
            view.active_name=e->name;
            view.installed=l->installed[i];
            view.total=e->total_count;
        }
    }
    view.pack=&view.packs[s->pack<l->catalog.pack_count?s->pack:0];
    unsigned bg=nav_background_of(s->style);
    view.enabled=s->nav?(view.cloud || bg):l->choice.mode!=THEME_BG_MODE_OFF;
    if (s->nav && !view.cloud) {
        view.active_name="内置精选";
        view.item_name=nav_bg_name(bg,english);
        view.installed=view.total=4;
    }
    for (unsigned i=0;i<s->gallery.count;i++)
        if (*l->active_key && !strcmp(l->active_key,s->gallery.items[i].key)) view.active_index=i;
    char message[128];
    if (view.busy) {
        view.busy_pack=s->detail?view.pack->code:"";
        view.current_key=s->item;
        if (s->request==THEME_INSTALL && service->position && service->position<=s->gallery.count)
            view.current_key=s->gallery.items[service->position-1].key;
        view.notice=T("正在同步…","Syncing…");
        if (!s->pending && service->total) {
            snprintf(message,sizeof message,T("正在下载 %u / %u","Downloading %u / %u"),service->position,service->total);
            view.notice=message;
        }
    } else if (service->failed && (service->status==WX_READY || service->status==WX_FAILED)) {
        snprintf(message,sizeof message,T("有 %u 项下载失败，请重试","%u failed. Tap to retry"),service->failed);
        view.notice=message;
    } else if (service->status==WX_SYNCED && s->request==THEME_INSTALL && !service->downloaded)
        view.notice=T("本地背景已是最新","Already up to date");
    else if (service->status==WX_SYNCED && s->request==THEME_ITEM)
        view.notice=T("已下载并应用","Downloaded and applied");
    box(p,0,0,684,1216,15);
    if (s->nav) {
        if (s->detail) render_nav_pack(&view); else render_nav_background(&view);
    } else if (s->detail) render_theme_pack(&view);
    else render_theme_list(&view);
    system_nav(&view);
}
