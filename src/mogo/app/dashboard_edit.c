// SPDX-License-Identifier: GPL-3.0-only
/* E4P inline grid editor & full-screen Home Components appearance page.
 * Hit tests and drawing share the exact same rectangles. */
#include "dashboard.h"
#include "chart_paint.h"
#include "ui_text.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define T(zh,en) (english?(en):(zh))
static const mogo_rect_t preset={316,94,102,52},appearance={428,94,102,52},done={540,94,116,52};
static const mogo_rect_t move={414,1134,114,56},remove_btn={538,1134,118,56},cancel={500,1134,156,56};
static const app_home_widget_t widgets[]={APP_HOME_WIDGET_READING,APP_HOME_WIDGET_MINI_LIBRARY,
                                          APP_HOME_WIDGET_WEATHER,APP_HOME_WIDGET_JOURNAL};
static const char *sizes[]={"1×1","2×1","1×2","2×2"};

static bool hit(mogo_rect_t r,int x,int y) {
    return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}
static mogo_rect_t size_btn(int i) { return (mogo_rect_t){28+i*90,1134,82,56}; }
static mogo_rect_t sheet(dash_panel_t panel) {
    if (panel==DASH_ADD) return (mogo_rect_t){28,636,628,456};
    return (mogo_rect_t){28,520,628,572};
}
static mogo_rect_t choice(dash_panel_t panel,int i) {
    if (panel==DASH_ADD) return (mogo_rect_t){52,718+i*86,580,76};
    return (mogo_rect_t){52,602+i*116,580,104};
}
static bool modal(const dashboard_t *d) {
    return d->panel==DASH_PRESETS || d->panel==DASH_ADD;
}

bool dashboard_init(dashboard_t *d,const dashboard_record_t *r) {
    *d=(dashboard_t){.selected=-1};
    if (r && r->border<APP_HOME_CARD_STYLE_COUNT && r->reading<APP_HOME_READING_STYLE_COUNT &&
        r->chart<3 && r->recent<2 && r->hide_streak<2 &&
        !r->reserved[0] && !r->reserved[1] && !r->reserved[2] &&
        app_home_grid_decode(r->layout,&d->grid)) {
        char normalized[APP_HOME_GRID_STR_CAP];
        if (app_home_grid_encode(&d->grid,normalized) && !memcmp(normalized,r->layout,sizeof normalized)) {
            d->prefs=*r;
            return true;
        }
    }
    app_home_grid_preset(APP_HOME_PRESET_ALL_IN_ONE,&d->grid);
    app_home_grid_encode(&d->grid,d->prefs.layout);
    return false;
}
void dashboard_edit(dashboard_t *d,int x,int y) {
    unsigned c,r;
    d->selected=ui_home_grid_hit_cell(x,y,&c,&r)?app_home_grid_item_at_cell(&d->grid,c,r):-1;
    d->panel=DASH_EDIT;
    d->failed=false;
}
void dashboard_back(dashboard_t *d) {
    if (modal(d) || d->panel==DASH_MOVE) d->panel=DASH_EDIT;
    else { d->panel=DASH_NORMAL; d->selected=-1; }
    d->failed=false;
}

static void pick(dashboard_t *d,int x,int y) {
    mogo_rect_t r=sheet(d->panel);
    if (!hit(r,x,y) || hit((mogo_rect_t){596,r.y+12,48,48},x,y)) {
        dashboard_back(d);
        return;
    }
    int row=0;
    for (int i=0;i<4;i++) {
        bool add=d->panel==DASH_ADD;
        if (add && app_home_grid_find_widget(&d->grid,widgets[i])>=0) continue;
        if (!hit(choice(d->panel,row++),x,y)) continue;
        if (add) {
            if (!app_home_grid_plan_add(&d->grid,widgets[i],d->col,d->row,1,1,&d->grid)) return;
            d->selected=app_home_grid_find_widget(&d->grid,widgets[i]);
        } else {
            app_home_grid_preset((app_home_preset_t)i,&d->grid);
            d->selected=-1;
        }
        d->panel=DASH_EDIT;
        return;
    }
}
static void edit_tap(dashboard_t *d,int x,int y) {
    if (modal(d)) { pick(d,x,y); return; }
    if (hit(done,x,y)) { d->panel=DASH_NORMAL; d->selected=-1; return; }
    if (hit(preset,x,y)) { d->panel=DASH_PRESETS; return; }
    if (hit(appearance,x,y)) { d->panel=DASH_APPEAR; d->selected=-1; return; }
    app_home_grid_t *g=&d->grid;
    if (y>=UI_NAV_TOP) {
        if (d->selected<0) return;
        if (d->panel==DASH_MOVE) {
            if (hit(cancel,x,y)) d->panel=DASH_EDIT;
            return;
        }
        for (int i=0;i<4;i++) if (hit(size_btn(i),x,y)) {
            app_home_grid_plan_resize(g,d->selected,1+(i&1),1+i/2,g);
            return;
        }
        if (hit(move,x,y)) d->panel=DASH_MOVE;
        if (hit(remove_btn,x,y) && app_home_grid_plan_remove(g,d->selected,g)) d->selected=-1;
        return;
    }
    if (!ui_home_grid_hit_cell(x,y,&d->col,&d->row)) return;
    int idx=app_home_grid_item_at_cell(g,d->col,d->row);
    if (d->panel==DASH_MOVE) {
        if (idx==d->selected || app_home_grid_plan_move(g,d->selected,d->col,d->row,g)) d->panel=DASH_EDIT;
    } else {
        d->selected=idx==d->selected?-1:idx;
        if (idx<0) d->panel=DASH_ADD;
    }
}
bool dashboard_change(dashboard_t *d,int x,int y,bool (*save)(const dashboard_record_t *)) {
    dashboard_t next=*d;
    if (next.panel==DASH_NORMAL || next.panel==DASH_STATS) {
        if (x==DASH_MODE && (unsigned)y<2) next.prefs.recent=y;
        else if (x==DASH_CHART && (unsigned)y<3) next.prefs.chart=y;
        else return false;
    } else edit_tap(&next,x,y);
    if (!app_home_grid_encode(&next.grid,next.prefs.layout)) return false;
    bool changed=memcmp(&next.prefs,&d->prefs,sizeof next.prefs)!=0;
    if (changed && !save(&next.prefs)) { d->failed=true; return false; }
    next.failed=false;
    *d=next;
    return changed;
}

/* ---- Shared Stroke & Pill Helpers ---- */

static void outline(painter_t p,mogo_rect_t r,int radius,int n,int ink) {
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
static void pill(painter_t p,mogo_rect_t r,const char *s,bool solid,bool disabled) {
    int rad=r.h/2;
    if (solid) {
        rounded(p,r.x,r.y,r.w,r.h,rad,0);
        ui_line_px(p.c,r.x+r.w/2,r.y+r.h/2,r.w-8,r.h-6,22,s,ALIGN_CENTER,15,0,UI_FIT);
    } else {
        rounded(p,r.x,r.y,r.w,r.h,rad,15);
        outline(p,r,rad,disabled?1:2,disabled?12:3);
        ui_line_px(p.c,r.x+r.w/2,r.y+r.h/2,r.w-8,r.h-6,22,s,ALIGN_CENTER,disabled?9:0,15,UI_FIT);
    }
}
static void circle_fill(mogo_canvas_t *c,int cx,int cy,int r,int ink) {
    for (int dy=-r;dy<=r;dy++) for (int dx=-r;dx<=r;dx++)
        if (dx*dx+dy*dy<=r*r) mogo_pixel(c,cx+dx,cy+dy,ink);
}
static void circle_ring(mogo_canvas_t *c,int cx,int cy,int r,int thick,int ink) {
    int r2=r*r,ir=r>thick?r-thick:0,ir2=ir*ir;
    for (int dy=-r;dy<=r;dy++) for (int dx=-r;dx<=r;dx++) {
        int d2=dx*dx+dy*dy;
        if (d2<=r2 && d2>=ir2) mogo_pixel(c,cx+dx,cy+dy,ink);
    }
}
static void iso_triangle(painter_t p,int cx,int top_y,int base_y,int half_base,int ink) {
    if (base_y<=top_y || half_base<=0) return;
    int h=base_y-top_y;
    for (int row=0;row<=h;row++) {
        int half=half_base*row/h;
        box(p,cx-half,top_y+row,half*2+1,1,ink);
    }
}
static void stroke_seg(mogo_canvas_t *c,int x0,int y0,int x1,int y1,int ink) {
    int dx=abs(x1-x0),dy=abs(y1-y0),n=dx>dy?dx:dy;
    if (!n) { mogo_pixel(c,x0,y0,ink); return; }
    for (int i=0;i<=n;i++) {
        int x=x0+(x1-x0)*i/n,y=y0+(y1-y0)*i/n;
        mogo_fill(c,(mogo_rect_t){x,y,2,2},ink);
    }
}

/* ---- Inline Edit Mode Overlays & Sheets (E4P Aligned) ---- */

static void draw_preset_preview(painter_t p,mogo_rect_t r,app_home_preset_t idx) {
    rounded(p,r.x,r.y,r.w,r.h,10,14);
    outline(p,r,10,1,9);
    app_home_grid_t g;
    app_home_grid_preset(idx,&g);
    const int pad=6,gap=3;
    int cw=(r.w-pad*2-gap)/2,ch=(r.h-pad*2-gap*3)/4;
    for (unsigned j=0;j<g.count;j++) {
        app_home_grid_item_t it=g.items[j];
        mogo_rect_t cell={r.x+pad+(int)it.col*(cw+gap),r.y+pad+(int)it.row*(ch+gap),
                          (int)it.w*cw+((int)it.w-1)*gap,(int)it.h*ch+((int)it.h-1)*gap};
        rounded(p,cell.x,cell.y,cell.w,cell.h,4,it.widget==APP_HOME_WIDGET_READING?3:15);
        outline(p,cell,4,1,3);
    }
}
static void draw_sheet(painter_t p,const dashboard_t *d,bool english) {
    static const char *zh[]={"最近阅读","迷你书库","天气预报","阅读统计"};
    static const char *en[]={"Reading","Mini library","Weather","Reading stats"};
    static const char *zh_desc[]={"当前在读书籍封面、进度与书摘","随机荐书或最近打开书匣",
                                  "所在城市今日与明日天气预报","今日阅读时长、热力图与趋势"};
    static const char *en_desc[]={"Current book cover, progress & quote","Random picks or recent books",
                                  "Today & tomorrow forecast","Reading time, heatmap & trend"};
    static const char *templates[]={"全能四件套","错落四件套","双栏四件套","经典双大卡"};
    static const char *names[]={"All in one","Staggered","Two columns","Classic"};
    static const char *details[]={"2×2 阅读 + 2×1 天气 + 1×1 统计与书库",
                                  "2×2 阅读 + 1×2 天气 + 1×1 统计与书库",
                                  "1×2 阅读与书库 + 2×1 天气与统计",
                                  "2×2 最近阅读 + 2×2 天气预报"};
    static const char *en_details[]={"2×2 Reading + 2×1 Weather + 1×1 Stats & Books",
                                     "2×2 Reading + 1×2 Weather + 1×1 Stats & Books",
                                     "1×2 Reading & Books + 2×1 Weather & Stats",
                                     "2×2 Reading + 2×2 Weather"};
    bool add=d->panel==DASH_ADD;
    mogo_rect_t r=sheet(d->panel);
    rounded(p,r.x-3,r.y-3,r.w+6,r.h+6,24,15);
    rounded(p,r.x,r.y,r.w,r.h,22,15);
    outline(p,r,22,2,0);
    int cx=r.x+r.w-36,cy=r.y+36;
    for (int k=-9;k<=9;k++) {
        mogo_pixel(p.c,cx+k,cy+k,0); mogo_pixel(p.c,cx+k,cy+k+1,0);
        mogo_pixel(p.c,cx+k,cy-k,0); mogo_pixel(p.c,cx+k,cy-k+1,0);
    }
    ui_line_px(p.c,r.x+24,r.y+36,r.w-96,36,26,add?T("添加组件","Add widget"):T("推荐首页模板","Templates"),
               ALIGN_LEFT,0,15,UI_BOLD);
    box(p,r.x+24,r.y+66,r.w-48,1,13);
    int row=0;
    for (int i=0;i<4;i++) {
        if (add && app_home_grid_find_widget(&d->grid,widgets[i])>=0) continue;
        mogo_rect_t item=choice(d->panel,row++);
        if (add) {
            rounded(p,item.x,item.y,item.w,item.h,14,15);
            outline(p,item,14,1,9);
            ui_line_px(p.c,item.x+20,item.y+26,item.w-64,30,24,T(zh[i],en[i]),ALIGN_LEFT,0,15,UI_BOLD);
            ui_line_px(p.c,item.x+20,item.y+54,item.w-64,26,19,T(zh_desc[i],en_desc[i]),ALIGN_LEFT,4,15,UI_FIT);
            ui_draw_icon(p.c,item.x+item.w-28,item.y+item.h/2,22,UI_ICON_CHEVRON_RIGHT,0);
            continue;
        }
        rounded(p,item.x,item.y,item.w,item.h,16,15);
        outline(p,item,16,1,8);
        draw_preset_preview(p,(mogo_rect_t){item.x+14,item.y+10,56,84},(app_home_preset_t)i);
        ui_line_px(p.c,item.x+88,item.y+36,item.w-104,32,25,T(templates[i],names[i]),ALIGN_LEFT,0,15,UI_BOLD);
        ui_line_px(p.c,item.x+88,item.y+70,item.w-104,28,20,T(details[i],en_details[i]),ALIGN_LEFT,5,15,UI_FIT);
    }
    if (!row) ui_line_px(p.c,r.x+r.w/2,r.y+220,r.w-48,34,23,
                         T("全部 4 个组件均已在首页，可点击已有组件调整尺寸","All 4 widgets are already on Home"),
                         ALIGN_CENTER,0,15,UI_FIT);
}

void dashboard_overlay(painter_t p,const dashboard_t *d,bool english) {
    const app_home_grid_t *g=&d->grid;
    box(p,0,72,MOGO_WIDTH,UI_HOME_GRID_TOP-72,15);
    ui_line_px(p.c,28,120,276,42,32,T("编辑首页","Edit home"),ALIGN_LEFT,0,15,UI_BOLD);
    pill(p,preset,T("模板","Layout"),false,false);
    pill(p,appearance,T("外观","Look"),false,false);
    pill(p,done,T("完成","Done"),true,false);
    box(p,28,UI_HOME_GRID_TOP-2,628,1,13);
    int radius=ui_home_card_radius_for(d->prefs.border);
    unsigned mask=app_home_grid_mask_except(g,-1);
    for (int i=0;i<8;i++) if (!(mask&(1u<<i))) {
        mogo_rect_t r=ui_home_card_face_rect_for(ui_home_grid_rect(i%2,i/2,1,1),d->prefs.border);
        bool can=d->panel==DASH_MOVE && app_home_grid_plan_move(g,d->selected,i%2,i/2,NULL);
        rounded(p,r.x,r.y,r.w,r.h,radius,can?14:15);
        outline(p,r,radius,can?2:1,can?0:10);
        if (can) {
            ui_line_px(p.c,r.x+r.w/2,r.y+r.h/2,r.w-24,34,24,T("移至此","Move here"),ALIGN_CENTER,0,14,UI_FIT);
        } else {
            int cx=r.x+r.w/2,cy=r.y+r.h/2;
            box(p,cx-14,cy-2,28,4,7);
            box(p,cx-2,cy-14,4,28,7);
        }
    }
    box(p,0,UI_NAV_TOP,MOGO_WIDTH,MOGO_HEIGHT-UI_NAV_TOP,15);
    box(p,28,UI_NAV_TOP,628,1,12);
    if (d->selected>=0 && d->selected<g->count) {
        const app_home_grid_item_t *it=&g->items[d->selected];
        for (unsigned i=0;i<g->count;i++) {
            const app_home_grid_item_t *o=&g->items[i];
            mogo_rect_t r=ui_home_card_face_rect_for(ui_home_grid_rect(o->col,o->row,o->w,o->h),d->prefs.border);
            if (o==it) outline(p,r,radius,5,0);
            else if (d->panel==DASH_MOVE && o->w==it->w && o->h==it->h) {
                outline(p,r,radius,4,4);
                mogo_rect_t badge={r.x+r.w-96,r.y+12,82,34};
                rounded(p,badge.x,badge.y,badge.w,badge.h,17,0);
                ui_line_px(p.c,badge.x+badge.w/2,badge.y+badge.h/2,badge.w-8,28,20,T("互换","Swap"),ALIGN_CENTER,15,0,UI_FIT);
            }
        }
        if (d->panel==DASH_MOVE) {
            ui_line_px(p.c,28,1162,462,32,22,T("点击高亮位置落位，或点同尺寸组件互换","Tap a space or swap same-size card"),
                       ALIGN_LEFT,0,15,UI_FIT);
            pill(p,cancel,T("取消移动","Cancel"),false,false);
        } else {
            for (int i=0;i<4;i++) {
                unsigned w=1+(i&1),h=1+i/2;
                bool cur=it->w==w && it->h==h;
                bool can=cur || app_home_grid_plan_resize(g,d->selected,w,h,NULL);
                pill(p,size_btn(i),sizes[i],cur,!can);
            }
            pill(p,move,T("移动","Move"),false,false);
            pill(p,remove_btn,T("移除","Remove"),false,false);
        }
    } else ui_line_px(p.c,342,1162,630,32,22,T("点选组件改尺寸或移动 · 点击 + 添加组件","Tap a widget to edit or + to add"),
                      ALIGN_CENTER,0,15,UI_FIT);
    if (modal(d)) draw_sheet(p,d,english);
}

/* ---- Full-Screen Home Components Page (E4P app_components.c View 1) ---- */

static int comp_scale_pct(void) {
    int pct=(int)ui_zoom();
    if (pct<100) pct=100;
    if (pct>130) pct=130;
    return pct;
}
static int comp_px_cap(int base_px,int max_px) {
    int px=((base_px+2)*comp_scale_pct()+50)/100;
    return px>max_px?max_px:px;
}

static mogo_rect_t appear_edit_row(void)   { return (mogo_rect_t){36,150,612,82}; }
static mogo_rect_t appear_border_row(void) { return (mogo_rect_t){36,284,612,84}; }
static mogo_rect_t appear_read_row(void)   { return (mogo_rect_t){36,368,612,84}; }
static mogo_rect_t appear_chart_row(void)  { return (mogo_rect_t){36,452,612,84}; }
static mogo_rect_t appear_weather_row(void){ return (mogo_rect_t){36,536,612,84}; }
static mogo_rect_t appear_streak_row(void) { return (mogo_rect_t){36,678,612,84}; }
static mogo_rect_t appear_theme_row(void)  { return (mogo_rect_t){36,762,612,84}; }
static mogo_rect_t appear_nav_row(void)    { return (mogo_rect_t){36,846,612,84}; }
static mogo_rect_t appear_navbg_row(void)  { return (mogo_rect_t){36,930,612,84}; }
static mogo_rect_t appear_border_track(void) { return (mogo_rect_t){285,284+42-22,345,44}; }
static mogo_rect_t appear_read_track(void)   { return (mogo_rect_t){372,368+42-22,258,44}; }
static mogo_rect_t appear_chart_track(void)  { return (mogo_rect_t){372,452+42-22,258,44}; }
static mogo_rect_t appear_nav_track(void)    { return (mogo_rect_t){285,846+42-25,342,50}; }
static mogo_rect_t appear_back_btn(void)     { return (mogo_rect_t){36,1130,294,62}; }
static mogo_rect_t appear_home_btn(void)     { return (mogo_rect_t){354,1130,294,62}; }

static unsigned seg_target(mogo_rect_t track,unsigned count,unsigned cur,int x) {
    if (x<track.x || x>=track.x+track.w) return (cur+1u)%count;
    int seg_w=(track.w-6)/(int)count;
    int idx=(x-(track.x+3))/seg_w;
    if (idx<0) idx=0;
    if ((unsigned)idx>=count) idx=(int)count-1;
    return (unsigned)idx;
}

static void draw_bento_icon(painter_t p,int cx,int cy) {
    rounded(p,cx-14,cy-13,15,14,3,0);
    outline(p,(mogo_rect_t){cx+4,cy-13,10,10},3,2,0);
    outline(p,(mogo_rect_t){cx-14,cy+4,15,9},3,2,0);
    outline(p,(mogo_rect_t){cx+4,cy,10,13},3,2,0);
}
static void draw_card_frame_icon(painter_t p,int cx,int cy) {
    rounded(p,cx-9,cy-6,22,18,4,9);
    rounded(p,cx-13,cy-10,22,18,4,15);
    outline(p,(mogo_rect_t){cx-13,cy-10,22,18},4,2,0);
}
static void draw_sun_icon(mogo_canvas_t *c,int cx,int cy) {
    circle_ring(c,cx,cy,7,2,0);
    static const int ix[8]={0,7,10,7,0,-7,-10,-7},iy[8]={-10,-7,0,7,10,7,0,-7};
    static const int ox[8]={0,10,14,10,0,-10,-14,-10},oy[8]={-14,-10,0,10,14,10,0,-10};
    for (int i=0;i<8;i++) stroke_seg(c,cx+ix[i],cy+iy[i],cx+ox[i],cy+oy[i],0);
}
static void draw_streak_icon(painter_t p,int cx,int cy) {
    outline(p,(mogo_rect_t){cx-12,cy-2,7,14},2,2,0);
    outline(p,(mogo_rect_t){cx-3,cy-7,7,19},2,2,0);
    rounded(p,cx+6,cy-12,7,24,2,0);
}
static void draw_landscape_icon(painter_t p,int cx,int cy) {
    outline(p,(mogo_rect_t){cx-15,cy-12,30,24},5,2,0);
    circle_fill(p.c,cx+5,cy-4,2,0);
    iso_triangle(p,cx-3,cy-1,cy+8,8,0);
    iso_triangle(p,cx+6,cy+2,cy+8,5,6);
}
static void draw_nav_backdrop_icon(painter_t p,int cx,int cy) {
    rounded(p,cx-13,cy+1,26,6,2,10);
    outline(p,(mogo_rect_t){cx-15,cy-9,30,18},5,2,0);
    circle_fill(p.c,cx-7,cy-2,2,0);
    circle_fill(p.c,cx,cy-2,2,0);
    circle_fill(p.c,cx+7,cy-2,2,0);
}
static void draw_toggle_pill(painter_t p,mogo_rect_t track,bool on) {
    int rad=track.h/2;
    rounded(p,track.x,track.y,track.w,track.h,rad,on?0:11);
    int kr=rad>9?rad-5:4;
    int kx=on?(track.x+track.w-rad):(track.x+rad);
    circle_fill(p.c,kx,track.y+rad,kr,15);
}
static void draw_seg_control(painter_t p,mogo_rect_t track,int rad,int px,
                             const char *const opts[],unsigned count,unsigned cur) {
    const int bg=13; /* Soft light gray calibrated for X7P A03 panel. */
    int cy=track.y+track.h/2;
    rounded(p,track.x,track.y,track.w,track.h,rad,bg);
    outline(p,track,rad,1,9);
    int seg_w=(track.w-6)/(int)count;
    for (unsigned i=0;i<count;i++) {
        mogo_rect_t seg={track.x+3+(int)i*seg_w,track.y+3,seg_w,track.h-6};
        bool sel=i==cur;
        if (sel) rounded(p,seg.x,seg.y,seg.w,seg.h,rad-3,0);
        int fpx=ui_fit_px(px,seg.w-8,seg.h-4,opts[i]);
        ui_line_px(p.c,seg.x+seg.w/2,cy,seg.w-6,seg.h,fpx,opts[i],
                   ALIGN_CENTER,sel?15:0,sel?0:bg,UI_FIT);
    }
}

void dashboard_appear_draw(painter_t p,const dashboard_t *d,const dash_appear_view_t *v) {
    bool english=v->english;
    box(p,0,0,MOGO_WIDTH,MOGO_HEIGHT,15);
    home_status_draw(p.c,v->status);

    /* Header */
    ui_line_px(p.c,36,110,380,58,48,T("首页组件","Home widgets"),ALIGN_LEFT,0,15,UI_FIT);
    ui_line_px(p.c,648,114,240,34,comp_px_cap(19,26),T("布局与外观","Layout & style"),ALIGN_RIGHT,0,15,UI_FIT);

    /* Top entry card: Edit Home Layout */
    mogo_rect_t entry=appear_edit_row();
    outline(p,entry,20,2,0);
    int cy=entry.y+entry.h/2;
    draw_bento_icon(p,72,cy);
    ui_line_px(p.c,108,entry.y+27,480,34,comp_px_cap(24,30),T("编辑首页布局","Edit home layout"),ALIGN_LEFT,0,15,UI_FIT);
    char sub[96];
    snprintf(sub,sizeof sub,T("已放 %u 个组件 · 长按首页也可编辑","%u widgets · Hold Home to edit"),
             (unsigned)d->grid.count);
    ui_line_px(p.c,108,entry.y+56,480,28,comp_px_cap(18,23),sub,ALIGN_LEFT,4,15,UI_VALUE);
    ui_draw_icon(p.c,622,cy,26,UI_ICON_CHEVRON_RIGHT,0);

    int sec_px=comp_px_cap(22,27);
    int lbl_px=comp_px_cap(25,31);
    int val_px=comp_px_cap(20,26);
    int seg_px=comp_px_cap(19,24);

    /* Group 1: Cards & Widgets */
    ui_line_px(p.c,36,262,580,32,sec_px,T("卡片与组件","Cards & widgets"),ALIGN_LEFT,0,15,UI_FIT);
    outline(p,(mogo_rect_t){36,284,612,336},20,2,7);

    /* Row 0: Card border */
    mogo_rect_t r=appear_border_row();
    cy=r.y+r.h/2;
    draw_card_frame_icon(p,70,cy);
    ui_line_px(p.c,106,cy,168,44,ui_fit_px(lbl_px,168,44,T("卡片边框","Border")),
               T("卡片边框","Border"),ALIGN_LEFT,0,15,UI_FIT);
    const char *borders[3]={T("细灰圆角","Soft"),T("墨框纸影","Paper"),T("无边框","None")};
    draw_seg_control(p,appear_border_track(),22,seg_px,borders,3,d->prefs.border);
    box(p,96,r.y+r.h,530,1,13);

    /* Row 1: Reading style */
    r=appear_read_row();
    cy=r.y+r.h/2;
    ui_draw_icon(p.c,70,cy,28,UI_ICON_BOOK_OPEN,0);
    ui_line_px(p.c,106,cy,252,44,lbl_px,T("最近阅读","Reading"),ALIGN_LEFT,0,15,UI_FIT);
    const char *reads[3]={T("书刊","Editorial"),T("画廊","Gallery"),T("叠层","Layered")};
    draw_seg_control(p,appear_read_track(),22,seg_px,reads,3,d->prefs.reading);
    box(p,96,r.y+r.h,530,1,13);

    /* Row 2: Reading stats style */
    r=appear_chart_row();
    cy=r.y+r.h/2;
    ui_draw_icon(p.c,70,cy,28,UI_ICON_CHART_COLUMN,0);
    ui_line_px(p.c,106,cy,252,44,lbl_px,T("阅读统计","Stats"),ALIGN_LEFT,0,15,UI_FIT);
    const char *charts[3]={T("热力","Heat"),T("柱状","Bars"),T("趋势","Trend")};
    draw_seg_control(p,appear_chart_track(),22,seg_px,charts,3,d->prefs.chart);
    box(p,96,r.y+r.h,530,1,13);

    /* Row 3: Weather settings */
    r=appear_weather_row();
    cy=r.y+r.h/2;
    draw_sun_icon(p.c,70,cy);
    ui_line_px(p.c,106,cy,220,44,lbl_px,T("天气预报","Weather"),ALIGN_LEFT,0,15,UI_FIT);
    ui_line_px(p.c,600,cy,310,36,val_px,v->weather_summary?v->weather_summary:T("未设置","Not set"),
               ALIGN_RIGHT,4,15,UI_VALUE);
    ui_draw_icon(p.c,624,cy,26,UI_ICON_CHEVRON_RIGHT,0);

    /* Group 2: Header & Navigation Bar */
    ui_line_px(p.c,36,656,580,32,sec_px,T("题头与菜单栏","Header & menu bar"),ALIGN_LEFT,0,15,UI_FIT);
    outline(p,(mogo_rect_t){36,678,612,336},20,2,7);

    /* Row 0: Header streak toggle */
    r=appear_streak_row();
    cy=r.y+r.h/2;
    draw_streak_icon(p,70,cy);
    ui_line_px(p.c,106,cy,420,44,lbl_px,T("题头打卡","Header streak"),ALIGN_LEFT,0,15,UI_FIT);
    draw_toggle_pill(p,(mogo_rect_t){554,cy-20,78,40},!d->prefs.hide_streak);
    box(p,96,r.y+r.h,530,1,13);

    /* Row 1: Header background */
    r=appear_theme_row();
    cy=r.y+r.h/2;
    draw_landscape_icon(p,70,cy);
    ui_line_px(p.c,106,cy,220,44,lbl_px,T("题头背景","Header art"),ALIGN_LEFT,0,15,UI_FIT);
    ui_line_px(p.c,600,cy,310,36,val_px,v->theme_summary?v->theme_summary:T("已关闭","Off"),
               ALIGN_RIGHT,4,15,UI_VALUE);
    ui_draw_icon(p.c,624,cy,26,UI_ICON_CHEVRON_RIGHT,0);
    box(p,96,r.y+r.h,530,1,13);

    /* Row 2: Nav bar style */
    r=appear_nav_row();
    cy=r.y+r.h/2;
    ui_draw_icon(p.c,70,cy,28,UI_ICON_HOUSE,0);
    ui_line_px(p.c,106,cy,170,44,ui_fit_px(lbl_px,170,44,T("菜单栏样式","Menu style")),
               T("菜单栏样式","Menu style"),ALIGN_LEFT,0,15,UI_FIT);
    const char *navs[3]={T("经典","Classic"),T("索引页签","Tabs"),T("墨色圆章","Seals")};
    draw_seg_control(p,appear_nav_track(),25,seg_px,navs,3,v->nav_theme<3?v->nav_theme:0);
    box(p,96,r.y+r.h,530,1,13);

    /* Row 3: Nav bar background */
    r=appear_navbg_row();
    cy=r.y+r.h/2;
    draw_nav_backdrop_icon(p,70,cy);
    ui_line_px(p.c,106,cy,220,44,lbl_px,T("菜单栏背景","Menu art"),ALIGN_LEFT,0,15,UI_FIT);
    ui_line_px(p.c,600,cy,310,36,val_px,v->nav_bg_summary?v->nav_bg_summary:T("无背景","None"),
               ALIGN_RIGHT,4,15,UI_VALUE);
    ui_draw_icon(p.c,624,cy,26,UI_ICON_CHEVRON_RIGHT,0);

    /* Notice */
    const char *msg=v->notice && v->notice[0]?v->notice:
                    d->failed?T("设置保存失败，请稍后重试","Save failed. Retry."):NULL;
    if (msg) ui_line_px(p.c,342,1062,612,32,comp_px_cap(19,24),msg,ALIGN_CENTER,0,15,UI_FIT);

    /* Option-1 Dual-Capsule Bottom Navigation */
    box(p,0,UI_NAV_TOP,MOGO_WIDTH,MOGO_HEIGHT-UI_NAV_TOP,15);
    box(p,36,UI_NAV_TOP,612,1,13);
    int nav_px=comp_px_cap(23,30),icon_px=nav_px>=28?24:22;

    mogo_rect_t left=appear_back_btn();
    outline(p,left,31,2,7);
    const char *back_lbl=T("返回上一页","Back");
    int bw=ui_text_fixed_width_px(nav_px,back_lbl);
    int b_start=left.x+(left.w-(icon_px+8+bw))/2;
    cy=left.y+left.h/2;
    ui_draw_icon(p.c,b_start+icon_px/2,cy,icon_px,UI_ICON_CHEVRON_LEFT,0);
    ui_line_px(p.c,b_start+icon_px+8,cy,left.w-icon_px-16,40,nav_px,back_lbl,ALIGN_LEFT,0,15,UI_FIT);

    mogo_rect_t right=appear_home_btn();
    rounded(p,right.x,right.y,right.w,right.h,31,14);
    outline(p,right,31,2,3);
    const char *home_lbl=T("回到首页","Home");
    int hw=ui_text_fixed_width_px(nav_px,home_lbl);
    int h_start=right.x+(right.w-(icon_px+10+hw))/2;
    ui_draw_icon(p.c,h_start+icon_px/2,cy,icon_px,UI_ICON_HOUSE,0);
    ui_line_px(p.c,h_start+icon_px+10,cy,right.w-icon_px-18,40,nav_px,home_lbl,ALIGN_LEFT,0,14,UI_FIT);
}

dash_appear_hit_t dashboard_appear_hit(const dashboard_t *d,unsigned nav_theme,int x,int y,unsigned *value) {
    if (value) *value=0;
    if (y>=UI_NAV_TOP) {
        if (x>=36 && x<330) return APPEAR_BACK;
        if (x>=354 && x<648) return APPEAR_HOME;
        return APPEAR_NONE;
    }
    if (hit(appear_edit_row(),x,y)) return APPEAR_EDIT_LAYOUT;
    if (hit(appear_border_row(),x,y)) {
        if (value) *value=seg_target(appear_border_track(),APP_HOME_CARD_STYLE_COUNT,d->prefs.border,x);
        return APPEAR_BORDER;
    }
    if (hit(appear_read_row(),x,y)) {
        if (value) *value=seg_target(appear_read_track(),APP_HOME_READING_STYLE_COUNT,d->prefs.reading,x);
        return APPEAR_READING;
    }
    if (hit(appear_chart_row(),x,y)) {
        if (value) *value=seg_target(appear_chart_track(),3,d->prefs.chart,x);
        return APPEAR_CHART;
    }
    if (hit(appear_weather_row(),x,y)) return APPEAR_WEATHER;
    if (hit(appear_streak_row(),x,y)) return APPEAR_STREAK;
    if (hit(appear_theme_row(),x,y)) return APPEAR_THEME;
    if (hit(appear_nav_row(),x,y)) {
        if (value) *value=seg_target(appear_nav_track(),3,nav_theme<3?nav_theme:0,x);
        return APPEAR_NAV_THEME;
    }
    if (hit(appear_navbg_row(),x,y)) return APPEAR_NAV_BG;
    return APPEAR_NONE;
}
