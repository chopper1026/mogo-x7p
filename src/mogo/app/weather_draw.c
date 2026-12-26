// SPDX-License-Identifier: GPL-3.0-only
/* E4P weather layout and hit geometry, rendered into the X7pro GRAY4 canvas. */
#include "weather_draw.h"
#include "chart_paint.h"
#include "dashboard.h"
#include "file_hub.h"
#include "ui_text.h"
#include "mogo_memory.h"
#include "miniz.h"
#include "../../../assets/mogo/weather.inc"
#include <math.h>
#include <stdio.h>

#define T(zh,en) (english?(en):(zh))
enum { ICON_RADIO_TOWER=3, ICON_REFRESH=4, ICON_ARROW=5 };

static const char *message_for(weather_status_t s,bool english) {
    switch (s) {
    case APP_WEATHER_LOADING: return T("正在获取…","Loading…");
    case WX_STORAGE: return T("保存失败，请检查存储空间","Save failed. Check storage");
    case WX_DISABLED: return T("天气服务未开放","Service unavailable");
    case WX_FAILED: return T("更新失败，请重试","Update failed. Retry");
    case WX_SELECT_CITY: return T("无法自动定位，请手动选择城市","Choose a city manually");
    case WX_OFFLINE: return T("请先连接无线网络","Connect to Wi-Fi first");
    case WX_NO_CHANNEL: return T("天气服务未配置","Service unavailable");
    case WX_NO_CARD: return T("请插入可用的 TF 卡","Insert a TF card");
    case WX_CLOCK: return T("请先校准时间","Set the clock first");
    case WX_EMPTY: return T("没有可用的结果","No results");
    case WX_QUERY: return T("请输入 2 到 64 个字符","Enter 2 to 64 characters");
    case WX_SYNCED: return T("背景已同步","Backgrounds synced");
    case WX_CLEARED: return T("已恢复内置背景","Built-in scenes restored");
    default: return "";
    }
}
static int fixed_width(int px,const char *s) {
    int w=0;
    while (*s) {
        uint32_t cp;
        size_t n=book_txt_utf8_one((const uint8_t *)s,strlen(s),&cp);
        if (!n) break;
        w+=dashboard_glyph(NULL,0,0,cp,px,0,15);
        s+=n;
    }
    return w;
}
static int fit_px(int px,int w,int h,const char *s) {
    while (px>12 && (px>h || fixed_width(px,s)>w)) --px;
    return px;
}
static void text(mogo_canvas_t *f,int x,int y,int px,const char *s,int align,int ink,int bg) {
    if (align!=ALIGN_LEFT) x-=fixed_width(px,s)/(align==ALIGN_CENTER?2:1);
    while (*s) {
        uint32_t cp;
        size_t n=book_txt_utf8_one((const uint8_t *)s,strlen(s),&cp);
        if (!n) break;
        x+=dashboard_glyph(f,x,y-px*2/3,cp,px,ink,bg);
        s+=n;
    }
}
static void circle(mogo_canvas_t *f,int cx,int cy,int r,int gray,bool fill) {
    for (int y=-r;y<=r;y++) for (int x=-r;x<=r;x++) {
        int d=y*y+x*x;
        if (d<=r*r && (fill || d>(r-1)*(r-1))) mogo_pixel(f,cx+x,cy+y,gray>>4);
    }
}
static void disk(int x,int y,int r,int gray,mogo_canvas_t *f) { circle(f,x,y,r,gray,true); }
static void ring(int x,int y,int r,int gray,mogo_canvas_t *f) { circle(f,x,y,r,gray,false); }
static void rect(mogo_rect_t r,int gray,mogo_canvas_t *f) { mogo_fill(f,r,gray>>4); }
static void fill_round(mogo_canvas_t *f,mogo_rect_t r,int radius,int gray) {
    rounded((painter_t){f,NULL},r.x,r.y,r.w,r.h,radius,gray>>4);
}
static void outline(mogo_canvas_t *f,mogo_rect_t r,int radius,int gray) {
    fill_round(f,r,radius,gray);
    fill_round(f,(mogo_rect_t){r.x+1,r.y+1,r.w-2,r.h-2},radius-1,255);
}
static void symbol(mogo_canvas_t *f,int cx,int cy,int size,unsigned icon,int ink) {
    for (int y=0;y<size;y++) for (int x=0;x<size;x++) {
        unsigned gray=dashboard_icon_pixel(icon,x*32/size,y*32/size);
        if (gray<15) mogo_pixel(f,cx+x-size/2,cy+y-size/2,ink+gray);
    }
}
/* For a fully damaged portrait card, freeze each vertical foreground
 * span before writing any scenery. In the transposed stencil, two columns on
 * each side span five rows and the middle three span seven. */
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("O2")))
#endif
static bool scenery_portrait(mogo_canvas_t *f,mogo_rect_t r,const uint8_t *packed,
                             const uint8_t *mask,int radius) {
    if (!f || !f->bits || f->rotation || r.x<0 || r.y<0 ||
        r.x>MOGO_WIDTH-r.w || r.y>MOGO_HEIGHT-r.h ||
        r.x<f->dirty.x || r.y<f->dirty.y || r.x+r.w>f->dirty.x+f->dirty.w ||
        r.y+r.h>f->dirty.y+f->dirty.h) return false;
    int stride=(r.h+7)/8+1;
    uint8_t *keep=mogo_calloc(r.w,stride);
    if (!keep) return false;
    for (int x=0;x<r.w;x++) {
        const uint8_t *col=f->bits+(r.x+x)*(MOGO_HEIGHT/2);
        for (int y=0;y<r.h;y++) {
            int row=r.y+y;
            if (((col[row/2]>>((row&1)*4))&15)==15) continue;
            for (int dx=-3;dx<=3;dx++) {
                if ((unsigned)(x+dx)>=(unsigned)r.w) continue;
                int pad=dx>=-1 && dx<=1?3:2;
                int lo=y>pad?y-pad:0;
                unsigned span=((1u<<(y+pad-lo+1))-1u)<<(lo&7);
                uint8_t *k=keep+(x+dx)*stride+lo/8;
                k[0]|=(uint8_t)span;
                k[1]|=(uint8_t)(span>>8);
            }
        }
    }
    for (int x=0;x<r.w;x++) {
        int inset=0;
        while (inset<r.h/2 && !ui_home_card_in_round_rect(x,inset,r.w,r.h,radius)) ++inset;
        int gx=(684-r.w)/2+x,sx=gx*612/684;
        uint8_t *col=f->bits+(r.x+x)*(MOGO_HEIGHT/2);
        const uint8_t *k=keep+x*stride;
        for (int y=inset;y<r.h-inset;y++) {
            if (k[y/8]&(1u<<(y&7))) continue;
            int gy=(472-r.h)/2+y,gray;
            if (packed) {
                unsigned b=packed[gy*342+gx/2];
                gray=gx&1?b&15:b>>4;
            } else {
                if (!(mask[(gy*448/472)*77+sx/8]&(1u<<(sx&7)))) continue;
                gray=5;
            }
            if (gray==15) continue;
            int row=r.y+y,shift=(row&1)*4;
            col[row/2]=(col[row/2]&~(15u<<shift))|(gray<<shift);
        }
    }
    mogo_free(keep);
    return true;
}

static void scenery(mogo_canvas_t *f,mogo_rect_t r,weather_scene_t scene,const uint8_t *packed,int radius) {
    if (scene<=WEATHER_SCENE_NEUTRAL || scene>=WEATHER_SCENE_COUNT ||
        r.w<=0 || r.h<=0 || r.w>684 || r.h>472) return;
    uint8_t *mask=NULL;
    if (!packed) {
        unsigned index=scene-WEATHER_SCENE_SUN,offset=0;
        for (unsigned i=0;i<index;i++) offset+=mask_sizes[i];
        size_t len=34496,input=mask_sizes[index];
        tinfl_decompressor *decoder=mogo_alloc(sizeof(*decoder));
        if (!decoder) return;
        tinfl_init(decoder);
        mask=mogo_alloc(len);
        bool ok=mask && tinfl_decompress(decoder,mogo_weather_masks+offset,&input,mask,mask,&len,
                    TINFL_FLAG_PARSE_ZLIB_HEADER|TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF)==TINFL_STATUS_DONE;
        mogo_free(decoder);
        if (!ok || len!=34496 || input!=mask_sizes[index]) { mogo_free(mask); return; }
    }
    if (scenery_portrait(f,r,packed,mask,radius)) { mogo_free(mask); return; }
    /* Freeze the foreground before filling white pixels around letters. */
    int stride=(r.w+7)/8;
    uint8_t *keep=mogo_calloc(stride,r.h);
    if (keep) {
        for (int y=0;y<r.h;y++) for (int x=0;x<r.w;x++) {
            if (mogo_gray(f,r.x+x,r.y+y)==15) continue;
            for (int dy=-3;dy<=3;dy++) {
                int pad=dy==3 || dy==-3?1:3;
                if ((unsigned)(y+dy)>=(unsigned)r.h) continue;
                for (int i=x-pad;i<=x+pad;i++) if ((unsigned)i<(unsigned)r.w)
                    keep[(y+dy)*stride+i/8]|=1u<<(i%8);
            }
        }
        for (int y=0;y<r.h;y++) for (int x=0;x<r.w;x++) {
            if ((keep[y*stride+x/8]&(1u<<(x%8))) || !ui_home_card_in_round_rect(x,y,r.w,r.h,radius)) continue;
            int gx=(684-r.w)/2+x,gy=(472-r.h)/2+y,gray;
            if (packed) {
                int b=packed[(gy*684+gx)/2];
                gray=gx&1?b&15:b>>4;
            } else {
                int sx=gx*612/684,sy=gy*448/472;
                gray=mask[sy*77+sx/8]&(1u<<(sx%8))?5:15;
            }
            if (gray<15) mogo_pixel(f,r.x+x,r.y+y,gray);
        }
        mogo_free(keep);
    }
    mogo_free(mask);
}
static void tx(mogo_canvas_t *f,int x,int y,int px,const char *s){text(f,x,y,px,s,ALIGN_LEFT,0,15);}
static void tc(mogo_canvas_t *f,int x,int y,int px,const char *s){text(f,x,y,px,s,ALIGN_CENTER,0,15);}
static void stroke(mogo_canvas_t *f,double ax,double ay,double bx,double by,int width,int gray) {
    int n=(int)ceil(hypot(bx-ax,by-ay)*2);
    for(int i=0;i<=n;i++){
        double t=n?(double)i/n:0;
        disk((int)round(ax+(bx-ax)*t),(int)round(ay+(by-ay)*t),width/2,gray,f);
    }
}
static void solar_event(mogo_canvas_t *f,int cx,int cy,bool rising){
    // 日出仅半轮太阳露出地平线；日落用半空的完整太阳与向地面落下的箭头。
    // Sunrise is a half sun at the horizon; sunset is a full airborne sun and a downward ground arrow.
    const double pi=3.141592653589793;
    stroke(f,cx-24,cy+10,cx+24,cy+10,2,0);
    if(rising){
        for(int i=0;i<64;i++){
            double a=pi+i*pi/64,b=pi+(i+1)*pi/64;
            stroke(f,cx+cos(a)*17,cy+10+sin(a)*17,cx+cos(b)*17,cy+10+sin(b)*17,2,0);
        }
    }else{
        for(int i=0;i<96;i++){
            double a=i*2*pi/96,b=(i+1)*2*pi/96;
            stroke(f,cx+cos(a)*8,cy-17+sin(a)*8,cx+cos(b)*8,cy-17+sin(b)*8,2,0);
        }
        stroke(f,cx-13,cy-17,cx-17,cy-17,2,0);
        stroke(f,cx+13,cy-17,cx+17,cy-17,2,0);
        stroke(f,cx,cy-30,cx,cy-34,2,0);
        stroke(f,cx-10,cy-27,cx-13,cy-30,2,0);
        stroke(f,cx+10,cy-27,cx+13,cy-30,2,0);
        stroke(f,cx,cy-3,cx,cy+6,2,0);
        stroke(f,cx,cy+6,cx-4,cy+2,2,0);
        stroke(f,cx,cy+6,cx+4,cy+2,2,0);
    }
}

static void fit_label(char *text_value, int px, int width) {
    while (*text_value && fixed_width(px, text_value) > width) {
        size_t n = strlen(text_value) - 1;
        while (n && ((unsigned char)text_value[n] & 192) == 128) --n;
        text_value[n] = 0;
    }
}
static void draw_weather_emblem(mogo_canvas_t *f, int cx, int cy, weather_scene_t scene) {
    switch (scene) {
    case WEATHER_SCENE_SUN:
        ring(cx, cy, 13, 0, f);
        ring(cx, cy, 12, 0, f);
        for (int i = 0; i < 8; ++i) {
            static const int dx[8] = {0, 14, 20, 14, 0, -14, -20, -14};
            static const int dy[8] = {-20, -14, 0, 14, 20, 14, 0, -14};
            static const int ix[8] = {0, 10, 15, 10, 0, -10, -15, -10};
            static const int iy[8] = {-15, -10, 0, 10, 15, 10, 0, -10};
            stroke(f, cx + ix[i], cy + iy[i], cx + dx[i], cy + dy[i], 2, 0);
        }
        break;
    case WEATHER_SCENE_RAIN:
    case WEATHER_SCENE_STORM:
        disk(cx - 10, cy - 2, 11, 0, f);
        disk(cx + 2, cy - 9, 14, 0, f);
        disk(cx + 15, cy - 1, 10, 0, f);
        rect((mogo_rect_t){cx - 10, cy - 3, 25, 12}, 0, f);
        disk(cx - 10, cy - 2, 8, 255, f);
        disk(cx + 2, cy - 9, 11, 255, f);
        disk(cx + 15, cy - 1, 7, 255, f);
        rect((mogo_rect_t){cx - 10, cy - 3, 25, 9}, 255, f);
        if (scene == WEATHER_SCENE_STORM) {
            stroke(f, cx + 2, cy + 9, cx - 5, cy + 19, 3, 0);
            stroke(f, cx - 5, cy + 19, cx + 3, cy + 19, 3, 0);
            stroke(f, cx + 3, cy + 19, cx - 3, cy + 29, 3, 0);
        } else {
            stroke(f, cx - 10, cy + 13, cx - 14, cy + 23, 2, 0);
            stroke(f, cx, cy + 13, cx - 4, cy + 25, 2, 0);
            stroke(f, cx + 10, cy + 13, cx + 6, cy + 23, 2, 0);
        }
        break;
    case WEATHER_SCENE_SNOW:
        stroke(f, cx - 16, cy, cx + 16, cy, 2, 0);
        stroke(f, cx, cy - 16, cx, cy + 16, 2, 0);
        stroke(f, cx - 11, cy - 11, cx + 11, cy + 11, 2, 0);
        stroke(f, cx - 11, cy + 11, cx + 11, cy - 11, 2, 0);
        disk(cx, cy, 4, 0, f);
        break;
    case WEATHER_SCENE_FOG:
        for (int r = -1; r <= 1; ++r) {
            int y = cy + r * 11;
            int w = r == 0 ? 34 : 26;
            fill_round(f, (mogo_rect_t){cx - w / 2, y - 2, w, 4}, 2, r == 0 ? 0 : 0x50);
        }
        break;
    case WEATHER_SCENE_CLOUD:
    default:
        disk(cx - 11, cy + 2, 11, 0, f);
        disk(cx + 2, cy - 6, 14, 0, f);
        disk(cx + 15, cy + 3, 10, 0, f);
        rect((mogo_rect_t){cx - 11, cy + 1, 26, 12}, 0, f);
        disk(cx - 11, cy + 2, 8, 255, f);
        disk(cx + 2, cy - 6, 11, 255, f);
        disk(cx + 15, cy + 3, 7, 255, f);
        rect((mogo_rect_t){cx - 11, cy + 1, 26, 9}, 255, f);
        break;
    }
}

static mogo_rect_t bento_refresh_button(mogo_rect_t region) {
    ui_home_card_size_t sz = ui_home_card_size_for_rect(region);
    if (sz == UI_HOME_SIZE_1X1) return (mogo_rect_t){region.x + region.w - 54, region.y + 10, 44, 44};
    if (sz == UI_HOME_SIZE_2X1) return (mogo_rect_t){region.x + region.w - 62, region.y + region.h - 58, 48, 48};
    if (sz == UI_HOME_SIZE_1X2) return (mogo_rect_t){region.x + region.w - 60, region.y + region.h - 58, 48, 48};
    return (mogo_rect_t){region.x + region.w - 68, region.y + region.h - 64, 52, 52};
}

static mogo_rect_t bento_tabs_rect(mogo_rect_t region) {
    ui_home_card_size_t sz = ui_home_card_size_for_rect(region);
    if (sz == UI_HOME_SIZE_2X2) return (mogo_rect_t){region.x + region.w - 212, region.y + 16, 192, 42};
    if (sz == UI_HOME_SIZE_2X1) return (mogo_rect_t){region.x + region.w - 196, region.y + 14, 176, 38};
    if (sz == UI_HOME_SIZE_1X2) return (mogo_rect_t){region.x + 20, region.y + 62, region.w - 40, 38};
    return (mogo_rect_t){0};
}

static void draw_bento_tabs(mogo_canvas_t *f, mogo_rect_t tabs, bool tomorrow, bool english) {
    if (tabs.w <= 0 || tabs.h <= 0) return;
    int half = (tabs.w - 4) / 2;
    fill_round(f, tabs, 10, 255);
    outline(f, tabs, 10, 0x50);
    mogo_rect_t active = {tabs.x + 2 + (tomorrow ? half : 0), tabs.y + 2, half, tabs.h - 4};
    fill_round(f, active, 8, 0);
    int tab_px = fit_px(fit_px(22, half - 8, tabs.h - 8, T("今日","Today")),
                                half - 8, tabs.h - 8, T("明日","Tomorrow"));
    int cy = tabs.y + tabs.h / 2;
    text(f, tabs.x + 2 + half / 2, cy, tab_px, T("今日","Today"), ALIGN_CENTER, tomorrow ? 0 : 15, tomorrow ? 15 : 0);
    text(f, tabs.x + 2 + half + half / 2, cy, tab_px, T("明日","Tomorrow"), ALIGN_CENTER, tomorrow ? 15 : 0, tomorrow ? 0 : 15);
}

void weather_card(mogo_canvas_t *f,mogo_rect_t region,const app_weather_view_t *view,int64_t now,bool english,int radius) {
    static const app_weather_view_t empty={0};
    if (!view) view=&empty;
    bool tomorrow=view->tomorrow;
    const char *notice=message_for(view->state,english);
    const mogo_rect_t face = region;
    const int left = face.x, top = face.y, w = face.w, h = face.h;
    const weather_day_t *day = view->record.has_forecast ? weather_day_for(&view->record.forecast, now, tomorrow) : NULL;
    char value[128];

    if (w == 684 && h == 472) {
        /* Full-width preview inside Weather Settings aligned with x=36..648. */
        const mogo_rect_t tabs = {left + 448, top + 20, 200, 44};
        const mogo_rect_t refresh = {left + 600, top + h - 80, 64, 64};
        snprintf(value, sizeof(value), "%s", view->record.has_city ? view->record.city.name : T("选择城市","Choose city"));
        fit_label(value, 30, 360);
        tx(f, left + 36, top + 42, 30, value);
        int arrow = left + 46 + fixed_width(30, value);
        symbol(f, arrow, top + 42, 24, ICON_ARROW, 0);
        draw_bento_tabs(f, tabs, tomorrow, english);

        if (weather_clock_valid(now)) weather_date_text(weather_local_day(now) + tomorrow, value, sizeof(value), english);
        else snprintf(value, sizeof(value), "%s", T("请先校准日期与时间","Set date and time"));
        tx(f, left + 36, top + 101, 24, value);

        if (day) {
            snprintf(value, sizeof(value), "%.0f / %.0f°", day->min_c, day->max_c);
            int px = 84;
            while (px > 58 && fixed_width(px, value) > 612) --px;
            tx(f, left + 32, top + 178, px, value);
            snprintf(value, sizeof(value), "%s", day->condition);
            fit_label(value, 28, 612);
            tx(f, left + 36, top + 243, 28, value);
        } else {
            tx(f, left + 32, top + 178, 84, "--°");
            const char *message = view->state == APP_WEATHER_LOADING ? T("正在获取天气…","Loading…") :
                notice[0] ? notice : !view->record.has_city ? T("自动识别或手动选择城市","Locate or select a city") :
                T("暂无这一天的有效预报","No forecast for this day");
            snprintf(value, sizeof(value), "%s", message);
            fit_label(value, 24, 612);
            tx(f, left + 36, top + 243, 24, value);
        }
        tx(f, left + 36, top + 282, 21, T("最低 / 最高 · °C","Low / High · °C"));
        tc(f, left + 126, top + 326, 22, T("白天湿度","Humidity"));
        solar_event(f, left + 342, top + 329, true);
        solar_event(f, left + 558, top + 329, false);
        if (day) snprintf(value, sizeof(value), "%d%%", day->humidity);
        else snprintf(value, sizeof(value), "--%%");
        tc(f, left + 126, top + 369, 34, value);
        weather_time_text(day ? day->sunrise : 0, value, sizeof(value));
        tc(f, left + 342, top + 369, 34, value);
        weather_time_text(day ? day->sunset : 0, value, sizeof(value));
        tc(f, left + 558, top + 369, 34, value);

        if (view->state == APP_WEATHER_LOADING) snprintf(value, sizeof(value), "%s", T("正在更新…","Updating…"));
        else if (notice[0]) {
            const bool cached = day && (view->record.forecast.stale || now >= view->record.forecast.fresh);
            snprintf(value, sizeof(value), "%s%s", cached ? T("缓存 · ","Cached · ") : "", notice);
        } else if (day) {
            char updated[16];
            weather_time_text(view->record.forecast.fetched, updated, sizeof(updated));
            snprintf(value, sizeof(value), T("%s 更新%s","Updated %s%s"), updated,
                     view->record.forecast.stale || now >= view->record.forecast.fresh ? T(" · 缓存"," · Cached") : "");
        } else {
            snprintf(value, sizeof(value), "%s", T("点城市名称设置，或重试刷新","Tap the city or refresh"));
        }
        const int footer = refresh.y + refresh.h / 2;
        fit_label(value, 21, 400);
        tx(f, left + 36, footer, 21, value);
        symbol(f, refresh.x + refresh.w / 2, footer, 36, ICON_REFRESH, 0);
        if (day) {
            weather_scene_t scene = weather_scene(day->code);
            scenery(f, face, scene, view->scene==scene?view->packed:NULL, radius);
            draw_bento_tabs(f, tabs, tomorrow, english);
        }
        return;
    }

    const ui_home_card_size_t sz = ui_home_card_size_for_rect(face);
    const mogo_rect_t tabs = bento_tabs_rect(face);
    const mogo_rect_t refresh = bento_refresh_button(face);

    if (sz == UI_HOME_SIZE_1X1) {
        // 1×1 纯白高对比极简天气卡，不叠加风景底图。/ 1x1 pure-white high-contrast weather card without scenery bg.
        snprintf(value, sizeof(value), "%s", view->record.has_city ? view->record.city.name : T("选择城市","Choose city"));
        fit_label(value, 24, w - 74);
        tx(f, left + 20, top + 32, 24, value);
        symbol(f, refresh.x + refresh.w / 2, refresh.y + refresh.h / 2, 24, ICON_REFRESH, 0);

        weather_scene_t scene = day ? weather_scene(day->code) : WEATHER_SCENE_CLOUD;
        draw_weather_emblem(f, left + 56, top + 108, scene);
        if (day) {
            snprintf(value, sizeof(value), "%.0f°", day->max_c);
            tx(f, left + 112, top + 96, 46, value);
            snprintf(value, sizeof(value), "%.0f° / %.0f°", day->min_c, day->max_c);
            fit_label(value, 20, w - 128);
            tx(f, left + 112, top + 136, 20, value);
            snprintf(value, sizeof(value), "%s · %d%%", day->condition, day->humidity);
            fit_label(value, 20, w - 40);
            tx(f, left + 20, top + h - 32, 20, value);
        } else {
            tx(f, left + 112, top + 104, 42, "--°");
            const char *msg = view->state == APP_WEATHER_LOADING ? T("正在获取…","Loading…") :
                !view->record.has_city ? T("点击选城","Choose city") : T("点击刷新","Tap to refresh");
            snprintf(value, sizeof(value), "%s", msg);
            fit_label(value, 20, w - 40);
            tx(f, left + 20, top + h - 32, 20, value);
        }
        return;
    }

    if (sz == UI_HOME_SIZE_2X1) {
        snprintf(value, sizeof(value), "%s", view->record.has_city ? view->record.city.name : T("选择城市","Choose city"));
        fit_label(value, 26, w - 252);
        tx(f, left + 24, top + 34, 26, value);
        int arrow = left + 34 + fixed_width(26, value);
        symbol(f, arrow, top + 34, 20, ICON_ARROW, 0);
        draw_bento_tabs(f, tabs, tomorrow, english);

        if (day) {
            snprintf(value, sizeof(value), "%.0f / %.0f°", day->min_c, day->max_c);
            int px = 56;
            while (px > 40 && fixed_width(px, value) > 320) --px;
            tx(f, left + 22, top + 110, px, value);
            snprintf(value, sizeof(value), "%s · %s %d%%", day->condition, T("湿度","Humidity"), day->humidity);
            fit_label(value, 22, 350);
            tx(f, left + 24, top + h - 34, 22, value);
        } else {
            tx(f, left + 22, top + 110, 56, "--°");
            const char *msg = view->state == APP_WEATHER_LOADING ? T("正在获取天气…","Loading…") :
                notice[0] ? notice : !view->record.has_city ? T("自动识别或手动选择城市","Locate or select a city") : T("暂无预报","No forecast");
            snprintf(value, sizeof(value), "%s", msg);
            fit_label(value, 22, 350);
            tx(f, left + 24, top + h - 34, 22, value);
        }

        if (weather_clock_valid(now)) weather_date_text(weather_local_day(now) + tomorrow, value, sizeof(value),english);
        else snprintf(value, sizeof(value), "%s", T("待校准时间","Set the clock"));
        fit_label(value, 20, 210);
        text(f, left + w - 24, top + 88, 20, value, ALIGN_RIGHT, 0, 15);
        if (day) {
            char sr[16], ss[16];
            weather_time_text(day->sunrise, sr, sizeof(sr));
            weather_time_text(day->sunset, ss, sizeof(ss));
            snprintf(value, sizeof(value), "%s / %s", sr, ss);
            text(f, left + w - 24, top + 124, 21, value, ALIGN_RIGHT, 0, 15);
        }
        symbol(f, refresh.x + refresh.w / 2, refresh.y + refresh.h / 2, 28, ICON_REFRESH, 0);
    } else if (sz == UI_HOME_SIZE_1X2) {
        snprintf(value, sizeof(value), "%s", view->record.has_city ? view->record.city.name : T("选择城市","Choose city"));
        fit_label(value, 26, w - 62);
        tx(f, left + 20, top + 34, 26, value);
        int arrow = left + 28 + fixed_width(26, value);
        symbol(f, arrow, top + 34, 20, ICON_ARROW, 0);
        draw_bento_tabs(f, tabs, tomorrow, english);

        if (weather_clock_valid(now)) weather_date_text(weather_local_day(now) + tomorrow, value, sizeof(value),english);
        else snprintf(value, sizeof(value), "%s", T("请先校准时间","Set the clock"));
        fit_label(value, 20, w - 40);
        tx(f, left + 20, top + 124, 20, value);

        if (day) {
            snprintf(value, sizeof(value), "%.0f / %.0f°", day->min_c, day->max_c);
            int px = 54;
            while (px > 36 && fixed_width(px, value) > w - 36) --px;
            tx(f, left + 18, top + 190, px, value);
            snprintf(value, sizeof(value), "%s", day->condition);
            fit_label(value, 24, w - 40);
            tx(f, left + 20, top + 244, 24, value);
        } else {
            tx(f, left + 18, top + 190, 54, "--°");
            const char *msg = view->state == APP_WEATHER_LOADING ? T("正在获取…","Loading…") :
                notice[0] ? notice : !view->record.has_city ? T("点击选城","Choose city") : T("暂无预报","No forecast");
            snprintf(value, sizeof(value), "%s", msg);
            fit_label(value, 22, w - 40);
            tx(f, left + 20, top + 244, 22, value);
        }

        rect((mogo_rect_t){left + 20, top + 280, w - 40, 1}, 0x90, f);
        tc(f, left + w / 4 + 8, top + 312, 20, T("湿度","Humidity"));
        tc(f, left + (w * 3) / 4 - 8, top + 312, 20, T("日出/日落","Sun"));
        if (day) snprintf(value, sizeof(value), "%d%%", day->humidity);
        else snprintf(value, sizeof(value), "--%%");
        tc(f, left + w / 4 + 8, top + 350, 28, value);
        if (day) {
            char sr[16], ss[16];
            weather_time_text(day->sunrise, sr, sizeof(sr));
            weather_time_text(day->sunset, ss, sizeof(ss));
            snprintf(value, sizeof(value), "%s", sr);
            tc(f, left + (w * 3) / 4 - 8, top + 342, 22, value);
            snprintf(value, sizeof(value), "%s", ss);
            tc(f, left + (w * 3) / 4 - 8, top + 368, 22, value);
        } else {
            tc(f, left + (w * 3) / 4 - 8, top + 350, 24, "--:--");
        }
        if (view->state == APP_WEATHER_LOADING) snprintf(value, sizeof(value), "%s", T("正在更新…","Updating…"));
        else if (day) {
            char upd[16];
            weather_time_text(view->record.forecast.fetched, upd, sizeof(upd));
            snprintf(value, sizeof(value), T("%s 更新","Updated %s"), upd);
        } else snprintf(value, sizeof(value), "%s", T("点击刷新","Tap to refresh"));
        fit_label(value, 19, w - 84);
        tx(f, left + 20, refresh.y + refresh.h / 2, 19, value);
        symbol(f, refresh.x + refresh.w / 2, refresh.y + refresh.h / 2, 28, ICON_REFRESH, 0);
    } else {
        // UI_HOME_SIZE_2X2 (628x452 Bento card)
        snprintf(value, sizeof(value), "%s", view->record.has_city ? view->record.city.name : T("选择城市","Choose city"));
        fit_label(value, 28, w - 268);
        tx(f, left + 24, top + 36, 28, value);
        int arrow = left + 34 + fixed_width(28, value);
        symbol(f, arrow, top + 36, 22, ICON_ARROW, 0);
        draw_bento_tabs(f, tabs, tomorrow, english);

        if (weather_clock_valid(now)) weather_date_text(weather_local_day(now) + tomorrow, value, sizeof(value),english);
        else snprintf(value, sizeof(value), "%s", T("请先校准日期与时间","Set date and time"));
        tx(f, left + 24, top + 90, 22, value);

        if (day) {
            snprintf(value, sizeof(value), "%.0f / %.0f°", day->min_c, day->max_c);
            int px = 78;
            while (px > 54 && fixed_width(px, value) > w - 48) --px;
            tx(f, left + 22, top + 164, px, value);
            snprintf(value, sizeof(value), "%s", day->condition);
            fit_label(value, 26, w - 48);
            tx(f, left + 24, top + 226, 26, value);
        } else {
            tx(f, left + 22, top + 164, 78, "--°");
            const char *message = view->state == APP_WEATHER_LOADING ? T("正在获取天气…","Loading…") :
                notice[0] ? notice : !view->record.has_city ? T("自动识别或手动选择城市","Locate or select a city") : T("暂无这一天的有效预报","No forecast for this day");
            snprintf(value, sizeof(value), "%s", message);
            fit_label(value, 23, w - 48);
            tx(f, left + 24, top + 226, 23, value);
        }
        tx(f, left + 24, top + 264, 20, T("最低 / 最高 · °C","Low / High · °C"));
        int c0 = left + w / 6, c1 = left + w / 2, c2 = left + (w * 5) / 6;
        tc(f, c0, top + 308, 21, T("白天湿度","Humidity"));
        solar_event(f, c1, top + 310, true);
        solar_event(f, c2, top + 310, false);
        if (day) snprintf(value, sizeof(value), "%d%%", day->humidity);
        else snprintf(value, sizeof(value), "--%%");
        tc(f, c0, top + 350, 32, value);
        weather_time_text(day ? day->sunrise : 0, value, sizeof(value));
        tc(f, c1, top + 350, 32, value);
        weather_time_text(day ? day->sunset : 0, value, sizeof(value));
        tc(f, c2, top + 350, 32, value);

        if (view->state == APP_WEATHER_LOADING) snprintf(value, sizeof(value), "%s", T("正在更新…","Updating…"));
        else if (notice[0]) {
            const bool cached = day && (view->record.forecast.stale || now >= view->record.forecast.fresh);
            snprintf(value, sizeof(value), "%s%s", cached ? T("缓存 · ","Cached · ") : "", notice);
        } else if (day) {
            char updated[16];
            weather_time_text(view->record.forecast.fetched, updated, sizeof(updated));
            snprintf(value, sizeof(value), T("%s 更新%s","Updated %s%s"), updated,
                     view->record.forecast.stale || now >= view->record.forecast.fresh ? T(" · 缓存"," · Cached") : "");
        } else {
            snprintf(value, sizeof(value), "%s", T("点城市名称设置，或重试刷新","Tap the city or refresh"));
        }
        const int footer = refresh.y + refresh.h / 2;
        fit_label(value, 20, w - 104);
        tx(f, left + 24, footer, 20, value);
        symbol(f, refresh.x + refresh.w / 2, footer, 32, ICON_REFRESH, 0);
    }

    if (day) {
        weather_scene_t scene = weather_scene(day->code);
        scenery(f, face, scene, view->scene==scene?view->packed:NULL, radius);
        draw_bento_tabs(f, tabs, tomorrow, english);
    }
}


weather_action_t weather_hit(mogo_rect_t face,int x,int y) {
    if (face.w == 684 && face.h == 472) {
        mogo_rect_t refresh = {face.x + 600, face.y + face.h - 80, 64, 64};
        if (x >= refresh.x && x < refresh.x + refresh.w &&
            y >= refresh.y && y < refresh.y + refresh.h)
            return WX_REFRESH;
        int lx = x - face.x, ly = y - face.y;
        if (ly >= 16 && ly < 70) {
            if (lx >= 448 && lx < 648) return lx < 548 ? WX_TODAY : WX_TOMORROW;
            if (lx >= 24 && lx < 432) return WX_CITY;
        }
        return WX_SETTINGS;
    }
    mogo_rect_t refresh = bento_refresh_button(face);
    if (x >= refresh.x - 6 && x < refresh.x + refresh.w + 6 &&
        y >= refresh.y - 6 && y < refresh.y + refresh.h + 6)
        return WX_REFRESH;
    mogo_rect_t tabs = bento_tabs_rect(face);
    if (tabs.w > 0 && x >= tabs.x && x < tabs.x + tabs.w &&
        y >= tabs.y - 6 && y < tabs.y + tabs.h + 6) {
        return x < tabs.x + tabs.w / 2 ? WX_TODAY : WX_TOMORROW;
    }
    int lx = x - face.x, ly = y - face.y;
    ui_home_card_size_t sz = ui_home_card_size_for_rect(face);
    if (sz == UI_HOME_SIZE_1X1) {
        return ly < 64 ? WX_CITY : WX_SETTINGS;
    }
    if (ly >= 8 && ly < 62 && lx >= 12 && lx < face.w - (sz == UI_HOME_SIZE_1X2 ? 20 : 216)) {
        return WX_CITY;
    }
    return WX_SETTINGS;
}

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
static void stroke_round(painter_t p,mogo_rect_t r,int radius,int n,int ink) {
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
static void iso_triangle(painter_t p,int cx,int top_y,int base_y,int half_base,int ink) {
    if (base_y<=top_y || half_base<=0) return;
    int h=base_y-top_y;
    for (int row=0;row<=h;row++) {
        int half=half_base*row/h;
        box(p,cx-half,top_y+row,half*2+1,1,ink);
    }
}
static void draw_landscape_icon(painter_t p,int cx,int cy) {
    stroke_round(p,(mogo_rect_t){cx-15,cy-12,30,24},5,2,0);
    disk(cx+5,cy-4,2,0,p.c);
    iso_triangle(p,cx-3,cy-1,cy+8,8,0);
    iso_triangle(p,cx+6,cy+2,cy+8,5,6);
}
static void draw_toggle_pill(painter_t p,mogo_rect_t track,bool on) {
    int rad=track.h/2;
    rounded(p,track.x,track.y,track.w,track.h,rad,on?0:11);
    int kr=rad>9?rad-5:4;
    int kx=on?(track.x+track.w-rad):(track.x+rad);
    disk(kx,track.y+rad,kr,255,p.c);
}
static void draw_system_nav(painter_t p,bool english) {
    box(p,0,UI_NAV_TOP,MOGO_WIDTH,MOGO_HEIGHT-UI_NAV_TOP,15);
    box(p,36,UI_NAV_TOP,612,1,13);
    int nav_px=comp_px_cap(23,30),icon_px=nav_px>=28?24:22;

    mogo_rect_t left={36,1130,294,62};
    stroke_round(p,left,31,2,7);
    const char *back_lbl=T("返回上一页","Back");
    int bw=ui_fixed_run(NULL,0,0,nav_px,back_lbl,0,15,false);
    int b_start=left.x+(left.w-(icon_px+8+bw))/2;
    int cy=left.y+left.h/2;
    ui_draw_icon(p.c,b_start+icon_px/2,cy,icon_px,UI_ICON_CHEVRON_LEFT,0);
    ui_line_px(p.c,b_start+icon_px+8,cy,left.w-icon_px-16,40,nav_px,back_lbl,ALIGN_LEFT,0,15,UI_FIT);

    mogo_rect_t right={354,1130,294,62};
    rounded(p,right.x,right.y,right.w,right.h,31,14);
    stroke_round(p,right,31,2,3);
    const char *home_lbl=T("回到首页","Home");
    int hw=ui_fixed_run(NULL,0,0,nav_px,home_lbl,0,14,false);
    int h_start=right.x+(right.w-(icon_px+10+hw))/2;
    ui_draw_icon(p.c,h_start+icon_px/2,cy,icon_px,UI_ICON_HOUSE,0);
    ui_line_px(p.c,h_start+icon_px+10,cy,right.w-icon_px-18,40,nav_px,home_lbl,ALIGN_LEFT,0,14,UI_FIT);
}
static void fitted(mogo_canvas_t *f,int x,int cy,int w,int px,const char *s) {
    char copy[320];
    snprintf(copy,sizeof(copy),"%s",s);
    fit_label(copy,px,w);
    tx(f,x,cy,px,copy);
}
static void format_region(const weather_location_t *item,char *out,size_t len) {
    if (item->admin2[0] && item->admin1[0])
        snprintf(out,len,"%s · %s",item->admin2,item->admin1);
    else if (item->admin2[0]) snprintf(out,len,"%s",item->admin2);
    else if (item->admin1[0]) snprintf(out,len,"%s",item->admin1);
    else snprintf(out,len,"%s",item->country);
}
void weather_screen_draw(painter_t p,const weather_screen_t *s,home_status_t status,int64_t now,bool english,int top) {
    const app_weather_view_t *v=&s->service.view;
    const char *notice=message_for(v->state,english);
    mogo_canvas_t *f=p.c;
    box(p,0,0,MOGO_WIDTH,MOGO_HEIGHT,15);
    home_status_draw(f,status);
    if (!s->cities) {
        ui_line_px(f,36,110,380,58,48,T("天气设置","Weather settings"),ALIGN_LEFT,0,15,UI_FIT);
        ui_line_px(f,648,114,260,34,comp_px_cap(19,26),T("首页预报与背景","Forecast & scenes"),ALIGN_RIGHT,0,15,UI_FIT);

        box(p,0,167,684,1,13);
        weather_card(f,(mogo_rect_t){0,168,684,472},v,now,english,0);
        box(p,0,640,684,1,13);

        ui_line_px(f,36,674,580,34,comp_px_cap(22,28),T("偏好与素材","Preferences & scenes"),ALIGN_LEFT,0,15,UI_FIT);
        stroke_round(p,(mogo_rect_t){36,704,612,336},22,2,7);

        int row_lbl_px=comp_px_cap(26,34);
        int row_val_px=comp_px_cap(21,28);
        int row_sub_px=comp_px_cap(17,22);
        int btn_px=comp_px_cap(21,27);

        /* Row 1: City selection. */
        int city_cy=752;
        symbol(f,70,city_cy,28,ICON_RADIO_TOWER,0);
        ui_line_px(f,106,city_cy,210,44,row_lbl_px,T("所在城市","City"),ALIGN_LEFT,0,15,UI_FIT);
        ui_line_px(f,600,city_cy,286,38,row_val_px,
                   v->record.has_city?v->record.city.name:T("去设置","Set up"),
                   ALIGN_RIGHT,0,15,UI_VALUE);
        ui_draw_icon(f,624,city_cy,26,UI_ICON_CHEVRON_RIGHT,0);
        box(p,96,800,530,1,13);

        /* Row 2: Auto refresh toggle. */
        int auto_cy=848;
        symbol(f,70,auto_cy,28,ICON_REFRESH,0);
        ui_line_px(f,106,auto_cy-14,420,38,row_lbl_px,T("自动刷新","Auto refresh"),ALIGN_LEFT,0,15,UI_FIT);
        ui_line_px(f,106,auto_cy+19,430,28,row_sub_px,T("每 6 小时自动更新预报","Update forecast every 6 hours"),
                   ALIGN_LEFT,0,15,UI_VALUE);
        draw_toggle_pill(p,(mogo_rect_t){554,auto_cy-21,78,42},v->record.auto_refresh!=0);
        box(p,96,896,530,1,13);

        /* Row 3: Weather backgrounds (two-tier). */
        bool bg_busy=v->bg_busy;
        bool show_clear=!bg_busy && v->bg_installed>0;
        draw_landscape_icon(p,70,934);
        ui_line_px(f,106,934,240,42,row_lbl_px,T("天气背景","Weather scenes"),ALIGN_LEFT,0,15,UI_FIT);
        char bg_meta[48];
        if (bg_busy) snprintf(bg_meta,sizeof bg_meta,"%s",T("正在同步…","Syncing…"));
        else if (v->bg_installed>0)
            snprintf(bg_meta,sizeof bg_meta,T("已下载 %u/%u","Downloaded %u/%u"),
                     (unsigned)v->bg_installed,(unsigned)WEATHER_BG_SCENE_COUNT);
        else snprintf(bg_meta,sizeof bg_meta,"%s",T("内置底图","Built-in"));
        ui_line_px(f,632,934,280,38,row_val_px,bg_meta,ALIGN_RIGHT,0,15,UI_VALUE);

        if (show_clear) {
            mogo_rect_t clear_btn={106,974,252,48};
            int ccy=clear_btn.y+clear_btn.h/2;
            if (s->confirm_clear) {
                rounded(p,clear_btn.x,clear_btn.y,clear_btn.w,clear_btn.h,14,0);
                ui_line_px(f,clear_btn.x+clear_btn.w/2,ccy,clear_btn.w-16,38,btn_px,
                           T("确认清空","Confirm clear"),ALIGN_CENTER,15,0,UI_FIT);
            } else {
                stroke_round(p,clear_btn,14,2,8);
                ui_line_px(f,clear_btn.x+clear_btn.w/2,ccy,clear_btn.w-16,38,btn_px,
                           T("清空背景","Clear scenes"),ALIGN_CENTER,0,15,UI_FIT);
            }
        }
        mogo_rect_t sync_btn=show_clear?(mogo_rect_t){374,974,258,48}:(mogo_rect_t){106,974,526,48};
        int scy=sync_btn.y+sync_btn.h/2;
        if (bg_busy) {
            stroke_round(p,sync_btn,14,2,7);
            ui_line_px(f,sync_btn.x+sync_btn.w/2,scy,sync_btn.w-24,38,btn_px,
                       T("取消下载","Cancel download"),ALIGN_CENTER,0,15,UI_FIT);
        } else if (show_clear) {
            rounded(p,sync_btn.x,sync_btn.y,sync_btn.w,sync_btn.h,14,14);
            stroke_round(p,sync_btn,14,2,3);
            const char *sync_lbl=v->bg_installed>=WEATHER_BG_SCENE_COUNT?
                T("更新背景","Update scenes"):T("下载背景","Download");
            ui_line_px(f,sync_btn.x+sync_btn.w/2,scy,sync_btn.w-16,38,btn_px,
                       sync_lbl,ALIGN_CENTER,0,14,UI_FIT);
        } else {
            rounded(p,sync_btn.x,sync_btn.y,sync_btn.w,sync_btn.h,14,14);
            stroke_round(p,sync_btn,14,2,3);
            const char *dl_lbl=T("下载天气背景","Download weather scenes");
            int dw=ui_fixed_run(NULL,0,0,btn_px,dl_lbl,0,14,false);
            int start_x=sync_btn.x+(sync_btn.w-(22+8+dw))/2;
            file_icon_draw(f,FILE_IC_DOWNLOAD,start_x+11,scy,22,0);
            ui_line_px(f,start_x+30,scy,sync_btn.w-44,38,btn_px,dl_lbl,ALIGN_LEFT,0,14,UI_FIT);
        }

        const char *hint=s->confirm_clear?T("再次点击确认清空天气背景","Tap again to clear weather scenes"):
            bg_busy?T("正在同步天气背景…","Syncing weather scenes…"):notice;
        if (hint && hint[0])
            ui_line_px(f,342,1074,612,34,comp_px_cap(19,24),hint,ALIGN_CENTER,0,15,UI_VALUE);

        draw_system_nav(p,english);
        return;
    }

    const char *city=v->record.has_city?v->record.city.name:T("尚未选择城市","No city selected");
    ui_line_px(f,36,110,480,58,48,T("所在城市","City"),ALIGN_LEFT,0,15,UI_FIT);
    fitted(f,36,193,380,24,city);
    mogo_rect_t loc_btn={440,165,208,56};
    stroke_round(p,loc_btn,8,2,0);
    symbol(f,468,193,24,ICON_RADIO_TOWER,0);
    ui_line_px(f,560,193,144,40,24,T("自动定位","Auto locate"),ALIGN_CENTER,0,15,UI_FIT);
    fitted(f,36,235,612,20,*notice?notice:T("输入中文或拼音，点搜索后选择匹配城市","Search by name or Pinyin, then select a city"));
    stroke_round(p,(mogo_rect_t){36,270,480,68},14,2,0);
    const char *start=s->input;
    while (*start && fixed_width(28,start)>434) {
        do { ++start; } while (((unsigned char)*start&192)==128);
    }
    tx(f,52,304,28,start);
    if (s->editing) box(p,54+fixed_width(28,start),285,2,38,0);
    mogo_rect_t search_btn={540,270,108,68};
    stroke_round(p,search_btn,16,2,0);
    ui_line_px(f,594,304,96,46,26,T("搜索","Search"),ALIGN_CENTER,0,15,UI_FIT);
    if (s->editing) {
        ui_keyboard_draw(&p,top);
        draw_system_nav(p,english);
        return;
    }
    char buf[256];
    for (unsigned i=0;i<v->result_count;i++) {
        const weather_location_t *item=&v->results[i];
        int y=350+i*84;
        fitted(f,48,y+26,550,36,item->name);
        format_region(item,buf,sizeof buf);
        fitted(f,48,y+62,550,24,buf);
        ui_draw_icon(f,634,y+42,28,UI_ICON_CHEVRON_RIGHT,0);
        box(p,36,y+83,612,1,9);
    }
    if (v->result_total) {
        snprintf(buf,sizeof buf,T("%u / %u   共%u个地点","%u / %u · %u results"),
                 v->result_page+1,(v->result_total+WEATHER_CITY_LIMIT-1)/WEATHER_CITY_LIMIT,v->result_total);
        ui_line_px(f,342,1068,420,40,24,buf,ALIGN_CENTER,0,15,UI_FIT);
        if (v->result_page) ui_draw_icon(f,72,1068,32,UI_ICON_CHEVRON_LEFT,0);
        if ((v->result_page+1)*WEATHER_CITY_LIMIT<v->result_total)
            ui_draw_icon(f,612,1068,32,UI_ICON_CHEVRON_RIGHT,0);
    }
    draw_system_nav(p,english);
}
