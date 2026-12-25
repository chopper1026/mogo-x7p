// SPDX-License-Identifier: GPL-3.0-only
/* Wallpaper settings UI aligned with E4P ui_lock_style.c: hero preview, full 7/6 style list
 * (including Reading Ticket, Bookshelf Collage and Transparent Book Cover), packed setting rows,
 * 3-up Ticket Style Gallery and Auto-rotation view. */
#include "wallpaper_picker.h"
#include "book_ticket.h"
#include "chart_paint.h"
#include "ui_text.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../assets/mogo/wallpaper.inc"
#define T(zh,en) (english?(en):(zh))

enum {
    WIC_MOON = 0,
    WIC_POWER = 1,
    WIC_BOOK = 2,
    WIC_CHECK = 3,
    WIC_CLOCK = 4,
    WIC_RIGHT = 5,
    WIC_FOLDER = 6,
    WIC_POWER_LG = 7,
};

/* Style kinds matching E4P ui_lock_style.c */
enum {
    SK_PHOTO = 0,
    SK_TICKET = 1,
    SK_COLLAGE = 2,
    SK_BOOKMARK = 3,
    SK_CALENDAR = 4,
    SK_CLOCK = 5,
    SK_BOOK = 6,
    SK_DEFAULT = 7,
};

enum {
    WROW_IMAGE = 0,
    WROW_ROTATION,
    WROW_TICKET_STYLE,
    WROW_FIT,
    WROW_VARIANT,
    WROW_HINT,
};

static const int k_standby_kinds[7] = {
    SK_PHOTO, SK_TICKET, SK_COLLAGE, SK_BOOKMARK, SK_CALENDAR, SK_CLOCK, SK_BOOK
};
static const int k_off_kinds[6] = {
    SK_PHOTO, SK_TICKET, SK_COLLAGE, SK_CALENDAR, SK_BOOK, SK_DEFAULT
};

static void icon(painter_t p,int id,int cx,int cy,bool inverse) {
    int side=id==WIC_POWER_LG?58:34;
    const uint8_t *mask=mogo_wallpaper_icons+(size_t)id*34u*34u/2u;
    for (int y=0;y<side;y++) for (int x=0;x<side;x++) {
        uint8_t v=mask[(y*side+x)/2];
        int gray=x&1?v&15:v>>4;
        if (gray==15 && !inverse) continue;
        int out=inverse?15-gray:gray;
        if (inverse && out==0) continue;
        mogo_pixel(p.c,cx+x-side/2,cy+y-side/2,(uint8_t)out);
    }
}

static void frame_box(painter_t p,mogo_rect_t r,int radius,int width,int ink) {
    for (int i=0;i<width;i++) {
        mogo_rect_t q={r.x+i,r.y+i,r.w-2*i,r.h-2*i};
        if (q.w<=0 || q.h<=0) break;
        ui_draw_round_rect_raw(p.c,q,radius>i?radius-i:0,(uint8_t)(ink*17));
    }
}

static void draw_line(painter_t p,int x0,int y0,int x1,int y1,int ink) {
    int dx=abs(x1-x0),sx=x0<x1?1:-1;
    int dy=-abs(y1-y0),sy=y0<y1?1:-1;
    int err=dx+dy;
    for (;;) {
        mogo_pixel(p.c,x0,y0,(uint8_t)ink);
        if (x0==x1 && y0==y1) break;
        int e2=2*err;
        if (e2>=dy) { err+=dy; x0+=sx; }
        if (e2<=dx) { err+=dx; y0+=sy; }
    }
}

/* Vector style icons matching E4P ui_lock_style draw_style_icon(). */
static void draw_photo_icon(painter_t p,int x,int y,int ink) {
    frame_box(p,(mogo_rect_t){x-14,y-12,29,26},4,2,ink);
    rounded(p,x-8,y-7,5,5,2,ink);
    for (int dy=0;dy<3;dy++) {
        draw_line(p,x-12,y+7+dy,x-5,y+dy,ink);
        draw_line(p,x-5,y+dy,x,y+5+dy,ink);
        draw_line(p,x,y+5+dy,x+7,y-3+dy,ink);
        draw_line(p,x+7,y-3+dy,x+12,y+2+dy,ink);
    }
}

static void draw_ticket_icon(painter_t p,int x,int y,int ink) {
    frame_box(p,(mogo_rect_t){x-14,y-10,29,20},3,2,ink);
    int bg=ink==15?0:15;
    box(p,x-14,y-3,4,6,bg);
    box(p,x+11,y-3,4,6,bg);
    for (int dy=-6;dy<=6;dy+=4) box(p,x-3,y+dy,2,2,ink);
    box(p,x+2,y-4,7,2,ink);
    box(p,x+2,y+2,5,2,ink);
}

static void draw_collage_icon(painter_t p,int x,int y,int ink) {
    for (int i=0;i<4;i++)
        frame_box(p,(mogo_rect_t){x-14+16*(i%2),y-14+16*(i/2),13,13},3,2,ink);
}

static void draw_bookmark_icon(painter_t p,int x,int y,int ink) {
    frame_box(p,(mogo_rect_t){x-13,y-13,19,21},3,2,ink);
    int bg=ink==15?0:15;
    rounded(p,x-6,y-6,19,21,3,bg);
    frame_box(p,(mogo_rect_t){x-6,y-6,19,21},3,2,ink);
}

static void draw_calendar_icon(painter_t p,int x,int y,int ink) {
    frame_box(p,(mogo_rect_t){x-14,y-12,29,26},4,2,ink);
    box(p,x-13,y-5,27,2,ink);
    for (int i=-1;i<=1;i++) {
        if (i) box(p,x+7*i-1,y-15,3,8,ink);
        for (int j=0;j<2;j++) box(p,x+7*i-1,y+1+j*6,3,3,ink);
    }
}

static void draw_style_icon(painter_t p,int kind,int x,int y,bool active) {
    int ink=active?15:0;
    switch (kind) {
    case SK_PHOTO: draw_photo_icon(p,x,y,ink); break;
    case SK_TICKET: draw_ticket_icon(p,x,y,ink); break;
    case SK_COLLAGE: draw_collage_icon(p,x,y,ink); break;
    case SK_BOOKMARK: draw_bookmark_icon(p,x,y,ink); break;
    case SK_CALENDAR: draw_calendar_icon(p,x,y,ink); break;
    case SK_CLOCK: icon(p,WIC_CLOCK,x,y,active); break;
    case SK_BOOK: icon(p,WIC_BOOK,x,y,active); break;
    default: icon(p,WIC_POWER,x,y,active); break;
    }
}

static const char *style_name(int kind,bool english) {
    switch (kind) {
    case SK_PHOTO: return T("自定义图片","Custom image");
    case SK_TICKET: return T("阅读票根","Reading ticket");
    case SK_COLLAGE: return T("书架拼贴","Shelf collage");
    case SK_BOOKMARK: return T("透明书封","Clear cover");
    case SK_CALENDAR: return T("日历","Calendar");
    case SK_CLOCK: return T("简约时钟","Minimal clock");
    case SK_BOOK: return T("书籍封面","Book cover");
    default: return T("系统默认","Default");
    }
}

static bool style_matches(int kind,uint8_t mode) {
    switch (kind) {
    case SK_PHOTO: return custom_wall(mode);
    case SK_TICKET: return ticket_wall(mode);
    case SK_COLLAGE: return collage_wall(mode);
    case SK_BOOKMARK: return bookmark_wall(mode);
    case SK_CALENDAR: return calendar_wall(mode);
    case SK_CLOCK: return clock_wall(mode);
    case SK_BOOK: return book_wall(mode);
    default: return mode==WALL_DEFAULT;
    }
}

static mogo_rect_t style_rect(bool off,int i) {
    int n=off?6:7;
    int top=i*512/n;
    return (mogo_rect_t){356,270+top,292,(i+1)*512/n-top};
}

static int wall_rows(bool off,uint8_t mode,int kinds[4],mogo_rect_t rects[4]) {
    int n=0;
    if (custom_wall(mode) || (!off && bookmark_wall(mode))) kinds[n++]=WROW_IMAGE;
    if (!off && custom_wall(mode)) kinds[n++]=WROW_ROTATION;
    if (ticket_wall(mode)) kinds[n++]=WROW_TICKET_STYLE;
    if (custom_wall(mode) || (!off && bookmark_wall(mode)) || book_wall(mode)) kinds[n++]=WROW_FIT;
    if (ticket_wall(mode) || calendar_wall(mode) || (!off && clock_wall(mode))) kinds[n++]=WROW_VARIANT;
    if (off && mode!=WALL_DEFAULT) kinds[n++]=WROW_HINT;
    int step=n==4?68:90;
    for (int i=0;i<n;i++) rects[i]=(mogo_rect_t){36,816+step*i,612,step};
    return n;
}

static mogo_rect_t pair_segment(mogo_rect_t row,int i) {
    int h=row.h<80?54:62;
    return (mogo_rect_t){310+i*169,row.y+(row.h-h)/2,169,h};
}

static void draw_pair(painter_t p,mogo_rect_t r,const char *title,const char *a,const char *b,int active) {
    int cy=r.y+r.h/2;
    ui_line_px(p.c,36,cy,260,r.h-12,ui_px(27),title,ALIGN_LEFT,0,15,UI_FIT);
    mogo_rect_t track=pair_segment(r,0);
    track.w*=2;
    frame_box(p,track,14,2,8);
    int seg_px=ui_fit_px(ui_px(24),154,track.h-10,a);
    seg_px=ui_fit_px(seg_px,154,track.h-10,b);
    for (int i=0;i<2;i++) {
        mogo_rect_t seg=pair_segment(r,i);
        if (i==active) rounded(p,seg.x,seg.y,seg.w,seg.h,14,0);
        ui_line_px(p.c,seg.x+seg.w/2,seg.y+seg.h/2,seg.w-14,seg.h-10,seg_px,
                   i?b:a,ALIGN_CENTER,i==active?15:0,i==active?0:15,UI_FIT);
    }
}

void wallpaper_shutdown(painter_t p,bool hint_only,bool english) {
    if (hint_only) {
        int width=english?534:372;
        box(p,342-width/2,1172,width,44,15);
        label(p,342,1192,width-8,T("已关机 · 长按电源键开机","Off · Hold power to start"),0);
        return;
    }
    box(p,0,0,684,1216,15);
    for (int y=-56;y<=56;y++) for (int x=-56;x<=56;x++) {
        int d=x*x+y*y;
        if (d>=54*54 && d<=56*56) mogo_pixel(p.c,342+x,480+y,0);
    }
    icon(p,WIC_POWER_LG,342,480,false);
    label(p,342,600,550,T("mogo 已关机","mogo is off"),0);
    box(p,318,654,48,2,11);
    label(p,342,700,550,T("长按电源键开机","Hold power to start"),0);
}

void wallpaper_picker_v3(painter_t p,wallpaper_settings_t prefs,uint8_t browsed_mode,bool off,
                         bool mounted,bool english,wallpaper_preview_fn preview,
                         const char *custom_path,const char *bookmark_path,
                         uint8_t ticket_style,wall_order_t order) {
    uint8_t saved_mode=off?prefs.shutdown:prefs.standby;
    uint8_t mode=browsed_mode;
    box(p,36,229,612,2,11);
    int tab_px=ui_fit_px(ui_px(29),292,58,T("待机壁纸","Standby"));
    tab_px=ui_fit_px(tab_px,292,58,T("关机壁纸","Shutdown"));
    ui_line_px(p.c,189,189,296,58,tab_px,T("待机壁纸","Standby"),ALIGN_CENTER,0,15,UI_FIT);
    ui_line_px(p.c,495,189,296,58,tab_px,T("关机壁纸","Shutdown"),ALIGN_CENTER,0,15,UI_FIT);
    rounded(p,124+306*off,225,130,7,3,0);

    const mogo_rect_t hero={36,270,288,512};
    box(p,34,268,292,516,10);
    box(p,36,270,288,512,15);
    const char *active_path=(!off && bookmark_wall(mode))?bookmark_path:custom_path;
    bool image_mode=custom_wall(mode) || (!off && bookmark_wall(mode));
    if (off && mode==WALL_DEFAULT) {
        icon(p,WIC_POWER_LG,180,455,false);
        ui_line_px(p.c,180,536,268,50,ui_px(26),T("mogo 已关机","mogo is off"),ALIGN_CENTER,0,15,UI_FIT);
        ui_line_px(p.c,180,596,268,44,ui_px(20),T("长按电源键开机","Hold power to start"),ALIGN_CENTER,0,15,UI_FIT);
    } else if (image_mode && !mounted) {
        ui_line_px(p.c,180,526,268,44,ui_px(24),T("请插入 TF 卡","Insert TF card"),ALIGN_CENTER,6,15,UI_FIT);
    } else if (image_mode && (!active_path || !*active_path)) {
        ui_line_px(p.c,180,526,268,44,ui_px(24),T("未设置","Not set"),ALIGN_CENTER,6,15,UI_FIT);
    } else if (!preview || !preview(p.c,hero,mode)) {
        box(p,36,270,288,512,15);
        const char *empty=image_mode?T("无法加载","Unavailable")
            : book_wall(mode)?T("暂无封面","No cover")
            : ticket_wall(mode)?T("暂无阅读","No history")
            : T("暂无预览","No preview");
        ui_line_px(p.c,180,526,268,44,ui_px(24),empty,ALIGN_CENTER,6,15,UI_FIT);
    }

    int count=off?6:7;
    const int *kinds_list=off?k_off_kinds:k_standby_kinds;
    int style_px=ui_px(27);
    for (int i=0;i<count;i++)
        style_px=ui_fit_px(style_px,176,52,style_name(kinds_list[i],english));
    for (int i=0;i<count;i++) {
        mogo_rect_t r=style_rect(off,i);
        int cy=r.y+r.h/2;
        int kind=kinds_list[i];
        bool selected=style_matches(kind,mode);
        bool checked=style_matches(kind,saved_mode);
        int ink=selected?15:0;
        if (selected) rounded(p,r.x,cy-32,r.w,64,12,0);
        draw_style_icon(p,kind,390,cy,selected);
        ui_line_px(p.c,423,cy,176,52,style_px,style_name(kind,english),
                   ALIGN_LEFT,ink,selected?0:15,UI_FIT);
        if (checked) icon(p,WIC_CHECK,618,cy,selected);
    }

    int kinds[4];
    mogo_rect_t rects[4];
    int rows=wall_rows(off,mode,kinds,rects);
    for (int i=0;i<rows;i++) {
        mogo_rect_t r=rects[i];
        int cy=r.y+r.h/2;
        box(p,36,r.y,612,2,12);
        switch (kinds[i]) {
        case WROW_IMAGE: {
            const char *file=(active_path && *active_path)?strrchr(active_path,'/'):NULL;
            const char *shown=file?file+1:(active_path && *active_path)?active_path:T("未设置","Not set");
            ui_line_px(p.c,36,cy,245,52,ui_px(27),T("更换图片","Change image"),ALIGN_LEFT,0,15,UI_FIT);
            ui_line_px(p.c,604,cy,310,48,ui_px(23),shown,ALIGN_RIGHT,4,15,UI_VALUE);
            icon(p,WIC_RIGHT,634,cy,false);
            break;
        }
        case WROW_ROTATION: {
            char summary[64];
            if (!order.interval) snprintf(summary,sizeof summary,"%s",T("关闭","Off"));
            else snprintf(summary,sizeof summary,T("每锁屏 %u 次","Every %u locks"),wall_locks(order.interval));
            ui_line_px(p.c,36,cy,245,52,ui_px(27),T("自动轮换","Auto rotation"),ALIGN_LEFT,0,15,UI_FIT);
            ui_line_px(p.c,604,cy,310,48,ui_px(23),summary,ALIGN_RIGHT,4,15,UI_FIT);
            icon(p,WIC_RIGHT,634,cy,false);
            break;
        }
        case WROW_TICKET_STYLE:
            ui_line_px(p.c,36,cy,245,52,ui_px(27),T("票根样式","Ticket style"),ALIGN_LEFT,0,15,UI_FIT);
            ui_line_px(p.c,604,cy,310,48,ui_px(23),book_ticket_style_name(ticket_style,english),
                       ALIGN_RIGHT,4,15,UI_FIT);
            icon(p,WIC_RIGHT,634,cy,false);
            break;
        case WROW_FIT:
            draw_pair(p,r,T("显示方式","Display"),T("裁剪填满","Fill"),T("完整显示","Fit"),fit_wall(mode)?1:0);
            break;
        case WROW_VARIANT:
            if (ticket_wall(mode))
                draw_pair(p,r,T("票根背景","Background"),
                          off?T("纯白背景","White"):T("透明背景","Transparent"),
                          T("封面背景","Book cover"),mode==WALL_TICKET_COVER?1:0);
            else if (clock_wall(mode))
                draw_pair(p,r,T("时钟方向","Orientation"),T("竖屏","Portrait"),T("横屏","Landscape"),mode==WALL_CLOCK_WIDE?1:0);
            else
                draw_pair(p,r,T("日历版式","Calendar style"),T("老黄历","Almanac"),T("万年历","Month"),mode==WALL_MONTH?1:0);
            break;
        case WROW_HINT:
            ui_line_px(p.c,36,cy,494,52,ui_px(27),T("显示关机提示","Power hint"),ALIGN_LEFT,0,15,UI_FIT);
            rounded(p,558,cy-25,90,50,25,0);
            if (!prefs.hint) rounded(p,560,cy-23,86,46,23,15);
            rounded(p,prefs.hint?603:563,cy-20,40,40,20,prefs.hint?15:0);
            break;
        }
    }
    if (rows<3 && !custom_wall(mode) && !bookmark_wall(mode) && mode!=WALL_DEFAULT) {
        const char *hint=book_wall(mode)?T("最近阅读的封面","Most recently read book"):
                         ticket_wall(mode)?(off?T("关机时使用最新阅读记录","Uses latest reading record on shutdown")
                                               :T("保留票面、书摘与阅读统计","Shows ticket, excerpt and stats")):
                         collage_wall(mode)?T("按书架最近书籍生成拼贴","Collage of your recent books"):
                         calendar_wall(mode)?T("按待机时的日期生成","Generated from standby date"):
                         clock_wall(mode)?T("每分钟更新","Updates every minute"):NULL;
        if (hint) ui_line_px(p.c,36,836+90*rows+22,612,48,ui_px(23),hint,ALIGN_LEFT,6,15,UI_FIT);
    }
}

void wallpaper_picker_v2(painter_t p,wallpaper_settings_t prefs,bool off,bool english,
                         wallpaper_preview_fn preview,const char *custom_path,
                         const char *bookmark_path,uint8_t ticket_style,wall_order_t order) {
    wallpaper_picker_v3(p,prefs,off?prefs.shutdown:prefs.standby,off,true,english,
                        preview,custom_path,bookmark_path,ticket_style,order);
}

void wallpaper_picker_ex(painter_t p,wallpaper_settings_t prefs,bool off,bool english,
                         wallpaper_preview_fn preview,const char *custom_path,wall_order_t order) {
    wallpaper_picker_v2(p,prefs,off,english,preview,custom_path,NULL,0,order);
}

void wallpaper_picker(painter_t p,wallpaper_settings_t prefs,bool off,bool english,
                      wallpaper_preview_fn preview) {
    wallpaper_picker_v2(p,prefs,off,english,preview,NULL,NULL,0,(wall_order_t){0});
}

/* ---- 票根样式画廊 / Reading ticket style gallery (aligned with E4P ui_lock_style.c) ---- */
static int ticket_scope_range(int scope,int *first) {
    static const int starts[5]={0,0,3,4,7};
    static const int counts[5]={TICKET_STYLE_COUNT,3,1,3,3};
    if (scope<0 || scope>=5) scope=0;
    if (first) *first=starts[scope];
    return counts[scope];
}
static int ticket_style_at(int scope,int page,int slot) {
    int first=0,count=ticket_scope_range(scope,&first);
    int idx=page*3+slot;
    return idx>=0 && idx<count?first+idx:-1;
}
static void draw_badge_check(painter_t p,int cx,int cy) {
    rounded(p,cx-20,cy-20,40,40,20,15);
    rounded(p,cx-17,cy-17,34,34,17,0);
    icon(p,WIC_CHECK,cx,cy,true);
}

static void draw_down_chevron(painter_t p,int cx,int cy,int ink) {
    for (int i=0;i<=6;i++) {
        draw_line(p,cx-6+i,cy-3+i,cx-6+i,cy-2+i,ink);
        draw_line(p,cx+6-i,cy-3+i,cx+6-i,cy-2+i,ink);
    }
}

/* ---- 三图相册与长按预览 / Three-up album & hold preview (aligned with E4P ui_lock_style.c) ---- */
void wallpaper_album_draw(painter_t p,wallpaper_settings_t prefs,bool off,bool bookmark,
                          bool show_all,bool mounted,int page,int total_count,
                          const char *names[3],int active_slot,const char *notice,
                          bool english,wallpaper_album_thumb_fn thumb) {
    uint8_t mode=off?prefs.shutdown:prefs.standby;
    box(p,36,229,612,2,11);
    int tab_px=ui_fit_px(ui_px(29),292,58,T("待机壁纸","Standby"));
    tab_px=ui_fit_px(tab_px,292,58,T("关机壁纸","Shutdown"));
    ui_line_px(p.c,189,189,296,58,tab_px,T("待机壁纸","Standby"),ALIGN_CENTER,0,15,UI_FIT);
    ui_line_px(p.c,495,189,296,58,tab_px,T("关机壁纸","Shutdown"),ALIGN_CENTER,0,15,UI_FIT);
    rounded(p,124+306*off,225,130,7,3,0);

    draw_style_icon(p,bookmark?SK_BOOKMARK:SK_PHOTO,54,295,false);
    ui_line_px(p.c,92,295,296,56,ui_px(32),bookmark?T("透明书封","Clear cover"):T("自定义图片","Custom image"),
               ALIGN_LEFT,0,15,UI_FIT);
    ui_line_px(p.c,606,295,206,50,ui_px(25),T("切换样式","Styles"),ALIGN_RIGHT,0,15,UI_FIT);
    icon(p,WIC_RIGHT,634,295,false);

    if (mounted) {
        icon(p,WIC_FOLDER,52,382,false);
        const char *scope=show_all?T("全部图片","All images")
            :bookmark?T("书封目录","Covers folder"):T("壁纸目录","Wallpapers");
        int scope_px=ui_fit_px(ui_px(25),215,48,scope);
        int w=ui_line_px(p.c,84,382,215,52,scope_px,scope,ALIGN_LEFT,0,15,UI_FIT);
        draw_down_chevron(p,102+(w<215?w:215),382,0);
    }

    int pages=(total_count+2)/3;
    ui_draw_icon(p.c,480,382,30,UI_ICON_CHEVRON_LEFT,pages>1?0:0xb0);
    ui_draw_icon(p.c,630,382,30,UI_ICON_CHEVRON_RIGHT,pages>1?0:0xb0);
    char pos[28];
    snprintf(pos,sizeof pos,"%d / %d",(pages?page+1:1),pages?pages:1);
    ui_line_px(p.c,555,382,86,46,ui_px(23),pos,ALIGN_CENTER,0,15,UI_FIT);

    if (!pages) {
        const char *empty=show_all
            ?(bookmark?T("将 PNG / JPG 书封放入 pictures 文件夹","Put PNG/JPG covers in pictures")
                      :T("将 JPG / PNG 放入 pictures 文件夹","Put JPG/PNG images in pictures"))
            :(bookmark?T("将书封放入 pictures/covers，或切全部图片","Put covers in pictures/covers or switch to All")
                      :T("将壁纸放入 pictures/wallpapers，或切全部图片","Put wallpapers in pictures/wallpapers or switch to All"));
        ui_line_px(p.c,342,582,612,60,ui_px(28),
                   !mounted?T("请插入 TF 卡","Insert TF card"):T("暂无可选图片","No images available"),
                   ALIGN_CENTER,0,15,UI_FIT);
        if (mounted)
            ui_line_px(p.c,342,647,612,50,ui_px(22),empty,ALIGN_CENTER,6,15,UI_FIT);
    } else {
        for (int i=0;i<3;i++) {
            if (!names || !names[i]) break;
            mogo_rect_t r={36+i*210,431,192,390};
            mogo_rect_t pic={r.x+6,r.y+6,180,320};
            box(p,pic.x,pic.y,pic.w,pic.h,15);
            if (!thumb || !thumb(p.c,pic,i))
                ui_line_px(p.c,pic.x+pic.w/2,pic.y+pic.h/2,pic.w-12,40,ui_px(20),
                           T("无法加载","Unavailable"),ALIGN_CENTER,6,15,UI_FIT);
            frame_box(p,pic,0,1,10);
            if (active_slot==i) {
                frame_box(p,(mogo_rect_t){r.x,r.y,192,332},10,4,0);
                draw_badge_check(p,r.x+166,r.y+28);
            }
            ui_line_px(p.c,r.x+r.w/2,796,r.w,46,ui_px(23),names[i],ALIGN_CENTER,0,15,UI_VALUE);
        }
        ui_line_px(p.c,342,854,612,44,ui_px(23),
                   (notice && *notice)?notice:T("点选即用 · 长按图片预览","Tap to apply · Hold to preview"),
                   ALIGN_CENTER,5,15,UI_FIT);
    }

    mogo_rect_t fit_row={36,896,612,98};
    box(p,36,fit_row.y,612,2,12);
    draw_pair(p,fit_row,T("显示方式","Display"),T("裁剪填满","Fill"),T("完整显示","Fit"),fit_wall(mode)?1:0);
    if (off) {
        mogo_rect_t hint_row={36,994,612,98};
        int cy=hint_row.y+hint_row.h/2;
        box(p,36,hint_row.y,612,2,12);
        ui_line_px(p.c,36,cy,494,52,ui_px(27),T("显示关机提示","Power hint"),ALIGN_LEFT,0,15,UI_FIT);
        rounded(p,558,cy-25,90,50,25,0);
        if (!prefs.hint) rounded(p,560,cy-23,86,46,23,15);
        rounded(p,prefs.hint?603:563,cy-20,40,40,20,prefs.hint?15:0);
    }
}

int wallpaper_album_hit_card(int x,int y) {
    if (y<431 || y>=821) return -1;
    for (int i=0;i<3;i++) {
        int rx=36+i*210;
        if (x>=rx && x<rx+192) return i;
    }
    return -1;
}

wall_album_action_t wallpaper_album_tap(wallpaper_settings_t *prefs,bool *off,bool bookmark,
                                        int *page,int total_count,int *slot_out,int x,int y) {
    if (!prefs || !off || !page || x<24 || x>=660) return WALL_ALBUM_NONE;
    if (y>=148 && y<230) {
        bool want=x>=342;
        if (want==*off) return WALL_ALBUM_NONE;
        *off=want;
        return WALL_ALBUM_TAB;
    }
    if (x>=400 && x<648 && y>=249 && y<337) return WALL_ALBUM_EXIT;
    if (x>=36 && x<358 && y>=348 && y<416) return WALL_ALBUM_SCOPE;
    int pages=(total_count+2)/3;
    if (y>=348 && y<416) {
        if (pages>1 && x>=440 && x<520) { *page=(*page-1+pages)%pages; return WALL_ALBUM_PAGE; }
        if (pages>1 && x>=590 && x<660) { *page=(*page+1)%pages; return WALL_ALBUM_PAGE; }
        return WALL_ALBUM_NONE;
    }
    int card=wallpaper_album_hit_card(x,y);
    if (card>=0) {
        int idx=(*page)*3+card;
        if (idx>=0 && idx<total_count) {
            if (slot_out) *slot_out=card;
            return WALL_ALBUM_SELECT;
        }
        return WALL_ALBUM_NONE;
    }
    if (y>=896 && y<994 && x>=310 && x<648) {
        uint8_t *mode=*off?&prefs->shutdown:&prefs->standby;
        uint8_t next=bookmark?(x<479?WALL_BOOKMARK_CROP:WALL_BOOKMARK_FIT)
            :*off?(x<479?WALL_OFF_CROP:WALL_OFF_FIT)
                 :(x<479?WALL_ART_CROP:WALL_ART_FIT);
        if (*mode==next) return WALL_ALBUM_NONE;
        *mode=next;
        return WALL_ALBUM_FIT;
    }
    if (*off && y>=994 && y<1092) {
        prefs->hint=!prefs->hint;
        return WALL_ALBUM_HINT;
    }
    return WALL_ALBUM_NONE;
}

void wallpaper_album_preview_draw(painter_t p,const char *name,bool english,
                                  wallpaper_album_thumb_fn draw_large) {
    if (name && *name)
        ui_line_px(p.c,342,160,612,36,ui_px(21),name,ALIGN_CENTER,4,15,UI_VALUE);
    mogo_rect_t box_r={90,184,504,896};
    box(p,box_r.x,box_r.y,box_r.w,box_r.h,15);
    if (!draw_large || !draw_large(p.c,box_r,0))
        ui_line_px(p.c,342,632,480,48,ui_px(25),T("无法加载","Unavailable"),ALIGN_CENTER,6,15,UI_FIT);
    frame_box(p,box_r,0,1,10);
}

void wallpaper_ticket_gallery_draw(painter_t p,wallpaper_settings_t prefs,bool off,
                                   uint8_t active_style,int scope,int page,bool english,
                                   wallpaper_ticket_preview_fn preview) {
    if (scope<0 || scope>=5) scope=0;
    int pages=(ticket_scope_range(scope,NULL)+2)/3;
    if (pages<1) pages=1;
    if (page<0) page=0;
    if (page>=pages) page=pages-1;
    uint8_t mode=off?prefs.shutdown:prefs.standby;
    if (!ticket_wall(mode)) mode=WALL_TICKET_TRANS;

    box(p,36,229,612,2,11);
    int tab_px=ui_fit_px(ui_px(29),292,58,T("待机壁纸","Standby"));
    tab_px=ui_fit_px(tab_px,292,58,T("关机壁纸","Shutdown"));
    ui_line_px(p.c,189,189,296,58,tab_px,T("待机壁纸","Standby"),ALIGN_CENTER,0,15,UI_FIT);
    ui_line_px(p.c,495,189,296,58,tab_px,T("关机壁纸","Shutdown"),ALIGN_CENTER,0,15,UI_FIT);
    rounded(p,124+306*off,225,130,7,3,0);

    static const char *const zh_scopes[5]={"全部样式","邮票","信封","横腰封","竖腰封"};
    static const char *const en_scopes[5]={"All styles","Stamps","Envelope","Horiz. obi","Vert. obi"};
    draw_ticket_icon(p,52,294,0);
    const char *sc=english?en_scopes[scope]:zh_scopes[scope];
    ui_line_px(p.c,84,294,250,48,ui_px(26),sc,ALIGN_LEFT,0,15,UI_FIT);

    ui_draw_icon(p.c,480,294,30,UI_ICON_CHEVRON_LEFT,pages>1?0:0xb0);
    ui_draw_icon(p.c,630,294,30,UI_ICON_CHEVRON_RIGHT,pages>1?0:0xb0);
    char pos[24];
    snprintf(pos,sizeof pos,"%d / %d",page+1,pages);
    ui_line_px(p.c,555,294,90,44,ui_px(23),pos,ALIGN_CENTER,0,15,UI_FIT);

    for (int i=0;i<3;i++) {
        int id=ticket_style_at(scope,page,i);
        if (id<0) break;
        mogo_rect_t card={36+i*210,346,192,390};
        mogo_rect_t pic={card.x+6,card.y+6,180,320};
        box(p,pic.x,pic.y,pic.w,pic.h,15);
        if (!preview || !preview(p.c,pic,mode,(uint8_t)id))
            ui_line_px(p.c,pic.x+pic.w/2,pic.y+pic.h/2,pic.w-12,40,ui_px(21),T("暂无阅读","No history"),ALIGN_CENTER,6,15,UI_FIT);
        frame_box(p,pic,0,1,10);
        if ((int)active_style==id) {
            frame_box(p,(mogo_rect_t){card.x,card.y,192,332},10,4,0);
            draw_badge_check(p,card.x+166,card.y+28);
        }
        ui_line_px(p.c,card.x+card.w/2,711,card.w,46,ui_px(23),
                   book_ticket_style_name((uint8_t)id,english),ALIGN_CENTER,0,15,UI_FIT);
    }
    ui_line_px(p.c,342,774,612,42,ui_px(22),T("点选即用 · 点上方分类筛选样式","Tap to apply · Tap scope to filter"),ALIGN_CENTER,6,15,UI_FIT);

    mogo_rect_t bg_row={36,836,612,98};
    box(p,36,bg_row.y,612,2,12);
    draw_pair(p,bg_row,T("票根背景","Background"),
              off?T("纯白背景","White"):T("透明背景","Transparent"),
              T("封面背景","Book cover"),mode==WALL_TICKET_COVER?1:0);
}

/* Return codes: 0=none, 1=UI-only change (scope/page), 2=style selected, 3=background changed */
int wallpaper_ticket_gallery_tap(wallpaper_settings_t *prefs,bool off,uint8_t *active_style,
                                 int *scope,int *page,int x,int y) {
    if (!prefs || !active_style || !scope || !page || x<24 || x>=660) return 0;
    int pages=(ticket_scope_range(*scope,NULL)+2)/3;
    if (pages<1) pages=1;
    if (y>=256 && y<332) {
        if (x<360) {
            *scope=(*scope+1)%5;
            *page=0;
            return 1;
        }
        if (pages>1 && x>=440 && x<520) {
            *page=(*page-1+pages)%pages;
            return 1;
        }
        if (pages>1 && x>=590 && x<660) {
            *page=(*page+1)%pages;
            return 1;
        }
        return 0;
    }
    if (y>=346 && y<740) {
        for (int i=0;i<3;i++) {
            int cx=36+i*210;
            if (x<cx || x>=cx+192) continue;
            int id=ticket_style_at(*scope,*page,i);
            if (id<0) return 0;
            *active_style=(uint8_t)id;
            uint8_t *mode=off?&prefs->shutdown:&prefs->standby;
            if (!ticket_wall(*mode)) *mode=WALL_TICKET_TRANS;
            return 2;
        }
        return 0;
    }
    if (y>=836 && y<934 && x>=310 && x<648) {
        uint8_t *mode=off?&prefs->shutdown:&prefs->standby;
        uint8_t next=x<479?WALL_TICKET_TRANS:WALL_TICKET_COVER;
        if (*mode==next) return 0;
        *mode=next;
        return 3;
    }
    return 0;
}

void wallpaper_rotation_draw(painter_t p,wall_order_t order,unsigned folder_count,bool mounted,bool english) {
    mogo_rect_t bar={36,184,612,72};
    frame_box(p,bar,14,2,8);
    const char *modes[2]={T("关闭","Off"),T("按锁屏次数","By lock count")};
    int mode_px=ui_fit_px(ui_px(28),286,56,modes[0]);
    mode_px=ui_fit_px(mode_px,286,56,modes[1]);
    int active_mode=order.interval?1:0;
    for (int i=0;i<2;i++) {
        mogo_rect_t r={36+i*306,184,306,72};
        if (i==active_mode) rounded(p,r.x,r.y,r.w,r.h,14,0);
        ui_line_px(p.c,r.x+r.w/2,r.y+r.h/2,r.w-16,56,mode_px,modes[i],
                   ALIGN_CENTER,i==active_mode?15:0,i==active_mode?0:15,UI_FIT);
    }
    icon(p,WIC_FOLDER,52,304,false);
    ui_line_px(p.c,84,304,280,48,ui_px(26),T("壁纸目录","Wallpaper folder"),ALIGN_LEFT,0,15,UI_FIT);
    char info[64];
    if (!mounted) snprintf(info,sizeof info,"%s",T("请插入 TF 卡","Insert TF card"));
    else snprintf(info,sizeof info,T("共 %u 张 · wallpapers","%u imgs · wallpapers"),folder_count);
    ui_line_px(p.c,648,304,280,48,ui_px(23),info,ALIGN_RIGHT,5,15,UI_FIT);
    box(p,36,344,612,2,12);
    if (!order.interval) {
        ui_line_px(p.c,342,438,612,56,ui_px(26),T("选择轮换方式后自动更换待机壁纸","Select a mode to rotate standby wallpapers"),
                   ALIGN_CENTER,0,15,UI_FIT);
        ui_line_px(p.c,342,498,612,48,ui_px(22),T("将壁纸放入 pictures/wallpapers","Put wallpapers in pictures/wallpapers"),
                   ALIGN_CENTER,6,15,UI_FIT);
        return;
    }
    ui_line_px(p.c,36,398,612,52,ui_px(28),T("轮换间隔","Rotation interval"),ALIGN_LEFT,0,15,UI_FIT);
    for (int i=0;i<5;i++) {
        mogo_rect_t r={36+i*125,444,112,66};
        bool on=order.interval==(uint8_t)(i+1);
        if (on) rounded(p,r.x,r.y,r.w,r.h,13,0);
        else frame_box(p,r,13,2,8);
        snprintf(info,sizeof info,T("%u 次","%u"),wall_locks((unsigned)(i+1)));
        ui_line_px(p.c,r.x+r.w/2,r.y+r.h/2,r.w-12,50,ui_px(25),info,ALIGN_CENTER,on?15:0,on?0:15,UI_FIT);
    }
    box(p,36,550,612,2,12);
    mogo_rect_t order_row={36,552,612,98};
    draw_pair(p,order_row,T("轮换顺序","Order"),T("按文件名","By name"),T("随机","Random"),order.shuffle?1:0);
    unsigned locks=wall_locks(order.interval);
    if (mounted && folder_count==1)
        snprintf(info,sizeof info,"%s",T("仅一张壁纸，保持固定显示","Only one image; stays fixed"));
    else if (locks==1)
        snprintf(info,sizeof info,"%s",T("每次锁屏更换壁纸","Change wallpaper on every lock"));
    else
        snprintf(info,sizeof info,T("同一张壁纸显示 %u 次，第 %u 次锁屏时换图。","Show each for %u locks, then rotate."),locks,locks+1);
    ui_line_px(p.c,36,698,612,52,ui_px(24),info,ALIGN_LEFT,5,15,UI_FIT);
}

bool wallpaper_rotation_tap(wall_order_t *order,int x,int y) {
    if (!order || x<36 || x>=648) return false;
    if (y>=184 && y<256) {
        if (x<342) {
            if (!order->interval) return false;
            order->interval=0;
            order->shuffle=0;
            return true;
        }
        if (order->interval) return false;
        order->interval=1;
        return true;
    }
    if (!order->interval) return false;
    if (y>=444 && y<510) {
        for (int i=0;i<5;i++) {
            int lx=36+i*125;
            if (x>=lx && x<lx+112) {
                if (order->interval==(uint8_t)(i+1)) return false;
                order->interval=(uint8_t)(i+1);
                return true;
            }
        }
    }
    if (y>=552 && y<650 && x>=310 && x<648) {
        uint8_t want=x>=479?1:0;
        if (order->shuffle==want) return false;
        order->shuffle=want;
        return true;
    }
    return false;
}

void wallpaper_rotation_controls(painter_t p,wall_order_t order,bool english) {
    wallpaper_rotation_draw(p,order,0,true,english);
}

wall_ui_action_t wallpaper_tap_v3(wallpaper_settings_t *prefs,uint8_t *browsed,bool *off,
                                  bool has_custom,bool has_bookmark,
                                  bool custom_fit,bool bookmark_fit,int x,int y) {
    if (!prefs || !browsed || !off || x<36 || x>=648) return WALL_UI_NONE;
    if (y>=148 && y<230) {
        bool want=x>=342;
        if (want==*off) return WALL_UI_NONE;
        *off=want;
        return WALL_UI_TAB;
    }
    uint8_t *saved_mode=*off?&prefs->shutdown:&prefs->standby;
    if (x>=356 && y>=270 && y<782) {
        int count=*off?6:7;
        const int *kinds_list=*off?k_off_kinds:k_standby_kinds;
        for (int i=0;i<count;i++) {
            mogo_rect_t r=style_rect(*off,i);
            if (y<r.y || y>=r.y+r.h) continue;
            int kind=kinds_list[i];
            if (kind==SK_PHOTO) {
                if (custom_wall(*browsed)) return WALL_UI_NONE;
                uint8_t next=*off?(custom_fit?WALL_OFF_FIT:WALL_OFF_CROP)
                                 :(custom_fit?WALL_ART_FIT:WALL_ART_CROP);
                *browsed=next;
                if (!has_custom) return WALL_UI_BROWSE;
                *saved_mode=next;
                return WALL_UI_CHANGED;
            }
            if (kind==SK_BOOKMARK) {
                if (bookmark_wall(*browsed)) return WALL_UI_NONE;
                uint8_t next=bookmark_fit?WALL_BOOKMARK_FIT:WALL_BOOKMARK_CROP;
                *browsed=next;
                if (!has_bookmark) return WALL_UI_BROWSE;
                *saved_mode=next;
                return WALL_UI_CHANGED;
            }
            uint8_t next=kind==SK_TICKET?WALL_TICKET_TRANS:
                         kind==SK_COLLAGE?WALL_COLLAGE:
                         kind==SK_CALENDAR?WALL_ALMANAC:
                         kind==SK_CLOCK?WALL_CLOCK:
                         kind==SK_BOOK?WALL_FIT:WALL_DEFAULT;
            if (style_matches(kind,*browsed) && style_matches(kind,*saved_mode)) return WALL_UI_NONE;
            if (style_matches(kind,*saved_mode)) {
                *browsed=*saved_mode;
                return WALL_UI_BROWSE;
            }
            *browsed=next;
            *saved_mode=next;
            return WALL_UI_CHANGED;
        }
    }
    int kinds[4];
    mogo_rect_t rects[4];
    int rows=wall_rows(*off,*browsed,kinds,rects);
    for (int i=0;i<rows;i++) {
        mogo_rect_t r=rects[i];
        if (y<r.y || y>=r.y+r.h) continue;
        switch (kinds[i]) {
        case WROW_IMAGE: return (!*off && bookmark_wall(*browsed))?WALL_UI_PICK_BOOKMARK:WALL_UI_PICK_IMAGE;
        case WROW_ROTATION: return WALL_UI_ROTATION;
        case WROW_TICKET_STYLE: return WALL_UI_TICKET_GALLERY;
        case WROW_FIT:
            if (x<310) return WALL_UI_NONE;
            if (!*off && bookmark_wall(*browsed)) {
                uint8_t next=x<479?WALL_BOOKMARK_CROP:WALL_BOOKMARK_FIT;
                if (*browsed==next) return WALL_UI_NONE;
                *browsed=next;
                if (!has_bookmark) return WALL_UI_BROWSE;
                *saved_mode=next;
                return WALL_UI_CHANGED;
            } else if (custom_wall(*browsed)) {
                uint8_t next=*off?(x<479?WALL_OFF_CROP:WALL_OFF_FIT):(x<479?WALL_ART_CROP:WALL_ART_FIT);
                if (*browsed==next) return WALL_UI_NONE;
                *browsed=next;
                if (!has_custom) return WALL_UI_BROWSE;
                *saved_mode=next;
                return WALL_UI_CHANGED;
            } else {
                uint8_t next=x<479?WALL_CROP:WALL_FIT;
                if (*browsed==next && *saved_mode==next) return WALL_UI_NONE;
                *browsed=next;
                *saved_mode=next;
                return WALL_UI_CHANGED;
            }
        case WROW_VARIANT:
            if (x<310) return WALL_UI_NONE;
            if (ticket_wall(*browsed)) {
                uint8_t next=x<479?WALL_TICKET_TRANS:WALL_TICKET_COVER;
                if (*browsed==next && *saved_mode==next) return WALL_UI_NONE;
                *browsed=next;
                *saved_mode=next;
            } else if (calendar_wall(*browsed)) {
                uint8_t next=x<479?WALL_ALMANAC:WALL_MONTH;
                if (*browsed==next && *saved_mode==next) return WALL_UI_NONE;
                *browsed=next;
                *saved_mode=next;
            } else {
                uint8_t next=x<479?WALL_CLOCK:WALL_CLOCK_WIDE;
                if (*browsed==next && *saved_mode==next) return WALL_UI_NONE;
                *browsed=next;
                *saved_mode=next;
            }
            return WALL_UI_CHANGED;
        case WROW_HINT:
            prefs->hint=!prefs->hint;
            return WALL_UI_CHANGED;
        }
    }
    return WALL_UI_NONE;
}

wall_ui_action_t wallpaper_tap_ex(wallpaper_settings_t *prefs,bool *off,bool has_custom,
                                  bool has_bookmark,int x,int y) {
    if (!prefs || !off) return WALL_UI_NONE;
    uint8_t browsed=*off?prefs->shutdown:prefs->standby;
    return wallpaper_tap_v3(prefs,&browsed,off,has_custom,has_bookmark,false,true,x,y);
}

wall_ui_action_t wallpaper_tap(wallpaper_settings_t *prefs,bool *off,bool has_custom,int x,int y) {
    return wallpaper_tap_ex(prefs,off,has_custom,false,x,y);
}

bool wallpaper_choose(wallpaper_settings_t *prefs,bool *off,int x,int y) {
    return wallpaper_tap_ex(prefs,off,true,true,x,y)==WALL_UI_CHANGED;
}
