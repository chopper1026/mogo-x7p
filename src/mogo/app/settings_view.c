// SPDX-License-Identifier: GPL-3.0-only
/* Native X7pro settings with the E4P grayscale palette. */
#include "settings_view.h"
#include "chart_paint.h"
#include "reader_input.h"
#include "reader_pattern.h"
#include "../../../assets/mogo/settings.inc"
#include "../../../assets/mogo/tts_key.inc"
#include "../../../assets/mogo/setup_font_samples.inc"
#include <stdlib.h>
#include <stdio.h>

#define T(zh,en) (english?(en):(zh))
typedef struct { int icon; const char *zh,*en; } item_t;
static const item_t items[PREF_COUNT]={
    [PREF_WIFI]={0,"WiFi","Wi-Fi"}, [PREF_BT]={1,"蓝牙翻页器","Bluetooth page turner"},
    [PREF_TTS]={17,"小米听书密钥","小米听书密钥"},
    [PREF_TIME]={2,"日期与时间","Date & time"},
    [PREF_FONT]={3,"系统字体","System font"}, [PREF_FULL]={4,"首页强刷","Full refresh on Home"},
    [PREF_RIPPLE]={4,"主页刷新","Main refresh"},
    [PREF_LOCK_WAIT]={5,"自动锁屏","Auto-lock"}, [PREF_SLEEP]={6,"待机方式","Standby mode"},
    [PREF_SHELF]={7,"书架样式","Shelf style"}, [PREF_WALL]={8,"壁纸","Wallpaper"},
    [PREF_SIGNATURE]={10,"状态栏签名","Status signature"},
    [PREF_GESTURES]={16,"手势操作","Gesture controls"},
    [PREF_PAPER]={11,"阅读背景","Reading background"}, [PREF_GRID]={7,"组件库","Widgets"},
    [PREF_QUICK]={9,"快捷栏管理","Quick bar"},
    [PREF_LANGUAGE]={3,"系统语言","Language"}, [PREF_GUIDE]={12,"开机引导","Startup guide"},
    [PREF_UPGRADE]={13,"系统升级","System update"},
    [PREF_USAGE]={14,"电源使用情况","Battery usage"}, [PREF_LOG]={15,"日志调试","Diagnostics"}
};
/* Keep badge backgrounds, dividers and arrows stationary across tab changes. */
enum { PREF_ROW_H=78 };
static const int group_top[2]={286,588};
typedef struct {
    pref_action_t first,last;
    const char *zh,*en;
} group_t;
static const group_t groups[PREF_TABS][2]={
    {{PREF_WIFI,PREF_TTS,"连接与时间","Connections & time"},
     {PREF_PROFILE,PREF_PROFILE,"设备名称与头像","Device name & avatar"}},
    {{PREF_FONT,PREF_RIPPLE,"画面与刷新","Screen & refresh"},
     {PREF_LOCK_WAIT,PREF_SLEEP,"休眠与锁屏","Sleep & lock"}},
    {{PREF_SHELF,PREF_SIGNATURE,"外观与锁屏","Appearance & lock screen"},
     {PREF_GESTURES,PREF_QUICK,"交互与布局","Interaction & layout"}},
    {{PREF_LANGUAGE,PREF_UPGRADE,"通用与维护","General & maintenance"},
     {PREF_USAGE,PREF_LOG,"电源管理","Power management"}}
};

static int group_row_height(const group_t *g) {
    return g->first==PREF_PROFILE?2*PREF_ROW_H:PREF_ROW_H;
}

const char *pref_label(pref_action_t a,bool english) { return T(items[a].zh,items[a].en); }
pref_action_t pref_hit(unsigned tab,int x,int y) {
    if (tab>=PREF_TABS || x<36 || x>=648 || y<PREF_TOP || y>=UI_NAV_TOUCH_TOP) return PREF_NONE;
    if (y>=164 && y<228) return PREF_TAB+(x-36)*4/612;
    if (y>=1052 && x>=240 && x<444) {
        /* Split each 12 px gap at its midpoint. The active marker is wider. */
        int edge=292;
        for (unsigned i=0;i<PREF_TABS;i++) {
            edge+=i==tab?34:10;
            if (x<edge+6 || i==PREF_TABS-1) return PREF_TAB+i;
            edge+=12;
        }
    }
    for (int j=0;j<2;j++) {
        const group_t *g=&groups[tab][j];
        if (y<(tab==0 && j?666:group_top[j])) continue;
        int row=(y-(tab==0 && j?666:group_top[j]))/group_row_height(g);
        if (row<=(int)g->last-(int)g->first) return g->first+row;
    }
    return PREF_NONE;
}
int pref_swipe(unsigned tab,int x,int y,int end_x,int end_y) {
    int dx=end_x-x;
    if (tab>=PREF_TABS || y>=UI_NAV_TOUCH_TOP || abs(dx)<=65 || abs(dx)<=abs(end_y-y)) return -1;
    return (tab+(dx<0?1:PREF_TABS-1))%PREF_TABS;
}

static void pill(mogo_canvas_t *c,int x,int y,int w,int h,int r,int ink) {
    rounded((painter_t){.c=c},x,y,w,h,r,ink);
}
static void panel(mogo_canvas_t *c,int x,int y,int w,int h,int r,int outer,int inner) {
    pill(c,x,y,w,h,r,outer);
    pill(c,x+1,y+1,w-2,h-2,r-1,inner);
    pill(c,x+2,y+2,w-4,h-4,r-2,15);
}
void pref_button(mogo_canvas_t *c,int x,int y,int w,int h,const char *title,bool primary) {
    if (primary) pill(c,x,y,w,h,18,0);
    else panel(c,x,y,w,h,18,0,0);
    ui_line(c,x+w/2,y+h/2,w-12,h-8,24,title,ALIGN_CENTER,primary?15:0,primary?0:15);
}
void pref_card(mogo_canvas_t *c,int top,int h) { panel(c,36,top,612,h,26,8,11); }

/* Ordinary captions have a 40 px line box. Main rows, previews and
 * compact controls pass their own height and already resolved pixels. */
static int line(mogo_canvas_t *c,int x,int cy,int w,int base,const char *s,enum chart_align align,int bg) {
    return ui_line(c,x,cy,w,40,base,s,align,bg?0:15,bg);
}
static void arrow(mogo_canvas_t *c,int cy) { ui_draw_icon(c,618,cy,24,UI_ICON_CHEVRON_RIGHT,0x70); }
static void badge(mogo_canvas_t *c,int cy,unsigned index) {
    pill(c,58,cy-23,46,46,13,12);
    const uint8_t *mask=index==17?mogo_tts_key:mogo_settings_icons+index*338;
    for (int i=0;i<676;i++) {
        int a=(mask[i/2]>>(i%2?0:4))&15;
        if (a<15) mogo_pixel(c,68+i%26,cy-13+i/26,1+(11*a+7)/15);
    }
}
void pref_toggle(mogo_canvas_t *c,int left,int cy,bool on) {
    pill(c,left,cy-22,76,44,22,on?0:8);
    if (!on) pill(c,left+1,cy-21,74,42,21,12);
    int x=left+(on?54:22);
    if (!on) pill(c,x-18,cy-18,36,36,18,4);
    pill(c,x-17,cy-17,34,34,17,15);
}
static void avatar(mogo_canvas_t *c,int x,int y) {
    if (home_avatar_custom(c,x,y,82)) {
        ui_draw_round_rect_raw(c,(mogo_rect_t){x,y,82,82},41,0x90);
        return;
    }
    for (int i=0;i<82*82;i++)
        mogo_pixel(c,x+i%82,y+i/82,(mogo_settings_avatar[i/2]>>(4*(i%2)))&15);
}
void pref_title(mogo_canvas_t *c,bool english) {
    ui_line_px(c,36,116,612,74,52,T("设置","Settings"),ALIGN_LEFT,0,15,UI_FIT);
}
void pref_draw(mogo_canvas_t *c,const pref_view_t *v) {
    bool english=v->english;
    unsigned tab=v->tab;
    if (tab>=PREF_TABS) return;
    const char *tabs[]={T("连接","Connect"),T("显示","Display"),T("个性","Personal"),T("系统","System")};
    /* A clean portrait canvas here is the preceding settings tab. All four
     * share the same bounds, from the tab strip through the last indicator.
     * Declare that redraw before filling so GRAY4 can clear whole columns. */
    mogo_rect_t body={0,PREF_TOP,MOGO_WIDTH,UI_NAV_TOP-PREF_TOP};
    if (!c->rotation && !c->dirty.w) {
        body=(mogo_rect_t){36,164,612,1086-164};
        c->dirty=body;
    }
    mogo_fill(c,body,15);
    pill(c,36,164,612,64,20,9);
    pill(c,37,165,610,62,19,12);
    int tab_px=ui_px(24);
    for (unsigned i=0;i<PREF_TABS;i++) tab_px=ui_fit_px(tab_px,136,44,tabs[i]);
    int dot=292;
    for (unsigned i=0;i<4;i++) {
        int x=41+151*i,w=i==tab?34:10;
        if (i==tab) panel(c,x,169,149,54,15,2,4);
        ui_line_px(c,x+74,196,136,44,tab_px,tabs[i],ALIGN_CENTER,0,i==tab?15:12,UI_FIT);
        pill(c,dot,1076,w,10,5,i==tab?0:11);
        dot+=w+12;
    }
    int zoom=ui_zoom();
    for (int j=0;j<2;j++) {
        const group_t *g=&groups[tab][j];
        int top=(tab==0 && j?666:group_top[j]),h=group_row_height(g);
        ui_line(c,50,top-21,584,32,18,T(g->zh,g->en),ALIGN_LEFT,0,15);
        pref_card(c,top,(g->last-g->first+1)*h);
        for (pref_action_t a=g->first;a<=g->last;a++) {
            int y=top+(a-g->first)*h,cy=y+h/2;
            if (a==PREF_PROFILE) {
                avatar(c,60,cy-41);
                ui_line_px(c,166,cy,350,48,ui_px(30),v->value[a],ALIGN_LEFT,0,15,UI_VALUE);
                line(c,596,cy,72,20,T("编辑","Edit"),ALIGN_RIGHT,15);
                arrow(c,cy);
                continue;
            }
            if (a!=g->first) mogo_fill(c,(mogo_rect_t){120,y,508,1},9);
            badge(c,cy,items[a].icon);
            if (zoom>=150 && v->value[a] && *v->value[a] && a!=PREF_FULL) {
                ui_line_px(c,120,cy-14,464,36,zoom/5,pref_label(a,english),ALIGN_LEFT,0,15,UI_FIT);
                ui_line_px(c,120,cy+20,464,28,zoom/8,v->value[a],ALIGN_LEFT,0,15,UI_VALUE);
                arrow(c,cy);
                continue;
            }
            int limit=v->value[a] && *v->value[a] && a!=PREF_FULL?303:416;
            int used=ui_line_px(c,120,cy,limit,h-12,zoom/4,pref_label(a,english),ALIGN_LEFT,0,15,UI_FIT);
            if (a==PREF_FULL) pref_toggle(c,550,cy,v->full);
            else {
                ui_line_px(c,594,cy,458-used,52,zoom/5,v->value[a],ALIGN_RIGHT,0,15,UI_VALUE);
                arrow(c,cy);
            }
        }
    }
    if (tab==3) line(c,342,781,600,20,v->version,ALIGN_CENTER,15);
}
void pref_header(mogo_canvas_t *c,bool english,const char *title) {
    (void)english;
    page_back_icon(c);
    ui_line(c,342,114,468,64,34,title,ALIGN_CENTER,0,15);
}
void pref_row(mogo_canvas_t *c,int top,int i,const char *title,const char *value,bool selected) {
    int y=top+86*i;
    if (i) mogo_fill(c,(mogo_rect_t){62,y,560,1},9);
    bool stacked=value && *value && ui_zoom()>=150;
    int used=ui_line_px(c,62,y+(stacked?25:43),stacked?512:value?334:424,stacked?40:66,
                        ui_px(25),title,ALIGN_LEFT,0,15,UI_VALUE);
    if (value) {
        ui_line_px(c,stacked?62:594,y+(stacked?63:43),stacked?512:514-used,stacked?32:58,
                   ui_px(20),value,stacked?ALIGN_LEFT:ALIGN_RIGHT,0,15,UI_VALUE);
        arrow(c,y+43);
    } else if (selected) {
        for (int j=0;j<23;j++) mogo_fill(c,(mogo_rect_t){590+j,y+48-abs(7-j),4,4},0);
    }
}
int pref_row_hit(int top,int count,int x,int y) {
    if (x<36 || x>=648 || y<top || y>=top+86*count) return -1;
    return (y-top)/86;
}
static void font_sample(mogo_canvas_t *c,bool english,int y,unsigned percent) {
    const char *text[]={T("人类，这一诞生于","Humanity, a tiny species"),
        T("太阳系的渺小族群，","born in the solar system,"),
        T("踏上了2500年的流浪之旅。","began a 2,500-year journey.")};
    pref_card(c,y,192);
    if (percent>=150) {
        ui_line_px(c,56,y+49,572,86,39*percent/100,T("人类，诞生于","Humanity"),ALIGN_LEFT,0,15,UI_FIT);
        ui_line_px(c,56,y+140,572,86,39*percent/100,T("太阳系。","Solar system"),ALIGN_LEFT,0,15,UI_FIT);
    } else for (int i=0;i<3;i++)
        ui_line_px(c,56,y+37+59*i,572,56,(english?34:39)*percent/100,text[i],ALIGN_LEFT,0,15,UI_FIT);
}
enum { SIZE_MINUS=330, SIZE_VALUE=454, SIZE_PLUS=578, SIZE_HIT=50 };
int pref_size_hit(int x,int y,int top) {
    if (y<top || y>=top+PREF_SIZE_H) return PF_NONE;
    if (abs(x-SIZE_MINUS)<SIZE_HIT) return PF_SMALLER;
    if (abs(x-SIZE_PLUS)<SIZE_HIT) return PF_LARGER;
    if (abs(x-SIZE_VALUE)<68) return PF_RESET;
    return PF_NONE;
}
static void size_control(mogo_canvas_t *c,bool english,int top,unsigned percent) {
    int cy=top+PREF_SIZE_H/2;
    char value[16];
    snprintf(value,sizeof value,"%u%%",percent);
    pref_card(c,top,PREF_SIZE_H);
    int gap=PREF_SIZE_H/5;
    ui_line(c,62,cy-gap,212,2*gap,25,T("系统字号","Text size"),ALIGN_LEFT,0,15);
    ui_line(c,62,cy+gap,212,2*gap,18,T("点百分比还原","Tap % to reset"),ALIGN_LEFT,5,15);
    ui_line(c,SIZE_VALUE,cy,136,64,28,value,ALIGN_CENTER,0,15);
    for (int plus=0;plus<=1;plus++) {
        int cx=plus?SIZE_PLUS:SIZE_MINUS;
        int ink=(plus?percent>=200:percent<=90)?10:0;
        pill(c,cx-32,cy-32,64,64,32,ink);
        pill(c,cx-30,cy-30,60,60,30,15);
        mogo_fill(c,(mogo_rect_t){cx-14,cy-2,28,4},ink);
        if (plus) mogo_fill(c,(mogo_rect_t){cx-2,cy-14,4,28},ink);
    }
}
int pref_font_hit(int x,int y,unsigned percent,pref_font_modal_t modal) {
    bool large=percent>=150;
    if (x<164 && y<165) return PF_BACK;
    if (modal!=PREF_FACES) {
        if (y<683 || y>=757) return PF_NONE;
        if (modal==PREF_DOWNLOADING) return x>=72 && x<612?PF_BACK:PF_NONE;
        if (x>=72 && x<333) return PF_BACK;
        return x>=351 && x<612?PF_GET:PF_NONE;
    }
    if (x<36 || x>=648) return PF_NONE;
    if (y<PREF_FONT_TOP+PREF_SIZE_H) return pref_size_hit(x,y,PREF_FONT_TOP);
    int start=large?693:649,step=large?186:91;
    if (x>=332 && y>=start-76 && y<start-10) return PF_GET;
    if (y>=(large?1054:1010) && y<1110) return x<240?PF_PREV:x>444?PF_NEXT:PF_NONE;
    y-=start;
    if (y<0 || y/step>=(int)pref_font_rows(percent) || y%step>=step-16) return PF_NONE;
    return y/step;
}
void pref_font(mogo_canvas_t *c,bool english,unsigned percent,const pref_fonts_t *v) {
    char value[32];
    bool large=percent>=150;
    int start=large?693:649,step=large?186:91,footer=large?1080:1050;
    unsigned rows=pref_font_rows(percent);
    size_control(c,english,PREF_FONT_TOP,percent);
    int preview=379;
    line(c,50,preview-40,164,20,T("效果预览","Preview"),ALIGN_LEFT,15);
    line(c,633,preview-40,402,20,v->missing?T("已回退到内建字体","Using built-in font"):v->current,ALIGN_RIGHT,15);
    font_sample(c,english,preview,percent);
    line(c,50,start-42,275,20,v->partial?T("部分字体未列出","Partial list"):T("选择字体","Choose font"),ALIGN_LEFT,15);
    line(c,634,start-42,300,22,T("下载推荐字体","Get recommended"),ALIGN_RIGHT,15);
    for (unsigned i=0;i<rows;i++) {
        unsigned index=v->page*rows+i;
        if (index>=v->count) break;
        int top=start+i*step,cy=top+(step-16)/2;
        pref_card(c,top,step-16);
        ui_line_px(c,62,cy,500,step-30,25*percent/100,index?v->item(index):T("Mogo SC（内建）","Mogo SC (built in)"),ALIGN_LEFT,0,15,UI_VALUE);
        if (v->selected==index)
            for (int j=0;j<23;j++) mogo_fill(c,(mogo_rect_t){590+j,cy+5-abs(7-j),4,4},0);
    }
    if (v->count>rows) {
        snprintf(value,sizeof value,"%u / %u",v->page+1,(v->count+rows-1)/rows);
        line(c,342,footer,200,25,value,ALIGN_CENTER,15);
        line(c,130,footer,180,24,T("上一页","Previous"),ALIGN_CENTER,15);
        line(c,554,footer,180,24,T("下一页","Next"),ALIGN_CENTER,15);
    }
    if (v->modal==PREF_FACES) return;
    bool sync=v->modal==PREF_SYNC,busy=v->modal==PREF_DOWNLOADING;
    panel(c,48,389,588,401,30,0,0);
    line(c,342,448,542,31,sync?T("同步到阅读字体？","Use for reading too?"):
         busy?T("正在下载","Downloading"):T("下载推荐字体？","Get recommended font?"),ALIGN_CENTER,15);
    line(c,342,516,530,28,sync?v->current:T("霞鹜新晰黑","LXGW Neo XiHei Screen"),ALIGN_CENTER,15);
    if (busy) {
        line(c,342,592,520,25,v->download_status,ALIGN_CENTER,15);
        panel(c,72,683,540,74,24,0,0);
        line(c,342,720,508,25,T("取消下载","Cancel download"),ALIGN_CENTER,15);
        return;
    }
    line(c,342,570,535,23,sync?T("系统字体已切换","System font updated"):
         T("约 7.3 MB，已有文件将直接使用","About 7.3 MB. Reuse if present."),ALIGN_CENTER,15);
    line(c,342,614,535,23,sync?T("阅读字体也可以在书内单独设置","You can change it in the reader."):
         T("同时设为系统字体和阅读字体","Apply to system and reading"),ALIGN_CENTER,15);
    panel(c,72,683,261,74,24,0,0);
    pill(c,351,683,261,74,24,0);
    line(c,202,720,236,25,sync?T("仅系统字体","System only"):T("取消","Cancel"),ALIGN_CENTER,15);
    line(c,481,720,236,25,sync?T("同步阅读字体","Use for both"):T("下载并使用","Get and apply"),ALIGN_CENTER,0);
}
void pref_timeout(mogo_canvas_t *c,bool english,int count) {
    line(c,50,229,584,20,T("无操作自动锁屏","Lock when idle"),ALIGN_LEFT,15);
    pref_card(c,PREF_WAIT_TOP,count*86);
}

enum { STANDBY_ROW_H=112, STANDBY_TRACK_Y=PREF_WAIT_TOP+3*STANDBY_ROW_H-4,
       STANDBY_SEG_X=64, STANDBY_SEG_W=186 };

int pref_standby_hit(int x,int y,unsigned mode) {
    if (x<36 || x>=648 || y<PREF_WAIT_TOP) return -1;
    bool timed=standby_minutes(mode)!=0;
    if (timed && y>=STANDBY_TRACK_Y) {
        int offset=x-STANDBY_SEG_X;
        if (y<STANDBY_TRACK_Y+4 || y>=STANDBY_TRACK_Y+56 || offset<0 ||
            offset>=3*STANDBY_SEG_W || offset%STANDBY_SEG_W>=184) return -1;
        return STANDBY_10+offset/STANDBY_SEG_W;
    }
    int row=(y-PREF_WAIT_TOP)/STANDBY_ROW_H;
    if (row>=3) return -1;
    return row==2 && timed?(int)mode:row;
}

void pref_standby(mogo_canvas_t *c,bool english,unsigned mode) {
    bool timed=standby_minutes(mode)!=0;
    const char *names[]={standby_label(STANDBY_OFF,english),standby_label(STANDBY_SLEEP,english),
                         T("休眠后关机","Sleep then power off")};
    const char *hints[]={T("锁屏即关机，长按电源键开机","Power off on lock. Hold Power to start."),
                         T("低功耗待机，短按电源键唤醒","Press Power to wake from sleep."),
                         T("休眠到时关机，提前唤醒取消计时","Wake before time runs out to cancel.")};
    line(c,50,229,584,20,T("锁屏后电源策略","After locking"),ALIGN_LEFT,15);
    pref_card(c,PREF_WAIT_TOP,3*STANDBY_ROW_H+(timed?84:0));
    for (int i=0;i<3;i++) {
        int y=PREF_WAIT_TOP+i*STANDBY_ROW_H;
        if (i) mogo_fill(c,(mogo_rect_t){62,y,560,1},9);
        ui_line(c,62,y+38,510,44,29,names[i],ALIGN_LEFT,0,15);
        ui_line(c,62,y+81,510,38,20,hints[i],ALIGN_LEFT,4,15);
        if ((unsigned)i==(timed?STANDBY_10:mode)) pref_check(c,606,y+56);
    }
    if (!timed) return;
    pill(c,60,STANDBY_TRACK_Y,564,60,18,9);
    pill(c,61,STANDBY_TRACK_Y+1,562,58,17,12);
    const char *durations[]={T("10 分钟","10 min"),T("30 分钟","30 min"),T("60 分钟","60 min")};
    int px=ui_px(23);
    for (int i=0;i<3;i++) px=ui_fit_px(px,168,42,durations[i]);
    for (int i=0;i<3;i++) {
        int x=STANDBY_SEG_X+i*STANDBY_SEG_W;
        bool active=mode==(unsigned)(STANDBY_10+i);
        if (active) panel(c,x,STANDBY_TRACK_Y+4,184,52,14,2,4);
        ui_line_px(c,x+92,STANDBY_TRACK_Y+30,168,42,px,durations[i],ALIGN_CENTER,0,active?15:12,UI_FIT);
    }
}

static void radio(mogo_canvas_t *c,int y,bool active) {
    pill(c,603,y-13,26,26,13,0);
    pill(c,605,y-11,22,22,11,15);
    if (active) pill(c,609,y-7,14,14,7,0);
}
static void setup_button(mogo_canvas_t *c,int x,int w,const char *title,bool primary) {
    if (primary) pill(c,x,PREF_SETUP_FOOT,w,92,28,0);
    else panel(c,x,PREF_SETUP_FOOT,w,92,28,0,0);
    line(c,x+w/2,PREF_SETUP_FOOT+46,w-20,28,title,ALIGN_CENTER,primary?0:15);
}
static void preset_row(mogo_canvas_t *c,bool english,int i,bool active) {
    const char *names[]={T("全能四件套","All in one"),T("错落四件套","Staggered"),
        T("双栏四件套","Two columns"),T("经典双大卡","Classic")};
    const char *desc[]={T("阅读、天气、统计与书库","Reading, weather, stats and books"),
        T("左侧天气，右侧统计和书库","Weather next to stats and books"),
        T("阅读与书库并排","Reading and books side by side"),
        T("最近阅读与天气预报","Recent reading and weather")};
    int y=PREF_SETUP_TOP+i*138;
    panel(c,40,y,604,122,16,active?0:9,active?0:15);
    app_home_grid_t grid;
    app_home_grid_preset(i,&grid);
    for (unsigned j=0;j<grid.count;j++) {
        const app_home_grid_item_t *a=&grid.items[j];
        int x=62+a->col*26,top=y+21+a->row*21,w=a->w*26-3,h=a->h*21-3;
        pill(c,x,top,w,h,4,3);
        if (a->widget!=APP_HOME_WIDGET_READING) pill(c,x+1,top+1,w-2,h-2,3,15);
    }
    line(c,136,y+38,448,28,names[i],ALIGN_LEFT,15);
    line(c,136,y+84,448,21,desc[i],ALIGN_LEFT,15);
    radio(c,y+61,active);
}
static void setup_specimen(mogo_canvas_t *c,bool english) {
    const uint8_t *data=english?setup_sample_EN:setup_sample_CN;
    enum { PAIRS=SETUP_SAMPLE_WIDTH/2 };
    for (int pos=0;pos<PAIRS*SETUP_SAMPLE_HEIGHT;) {
        unsigned token=*data++,count=(token&127)+1;
        if (!(token&128)) { pos+=count; continue; }
        while (count--) {
            unsigned pair=*data++;
            int x=40+2*(pos%PAIRS),y=526+pos/PAIRS;
            if (pair>>4) mogo_pixel(c,x,y,15-(pair>>4));
            if (pair&15) mogo_pixel(c,x+1,y,15-(pair&15));
            ++pos;
        }
    }
}
void pref_setup_meter(mogo_canvas_t *c,const pref_setup_t *s) {
    mogo_fill(c,(mogo_rect_t){40,790,604,222},15);
    if (s->downloading && s->progress) {
        char pct[12];
        snprintf(pct,sizeof pct,"%u%%",s->progress);
        mogo_fill(c,(mogo_rect_t){40,821,488,2},0);
        mogo_fill(c,(mogo_rect_t){40,816,(int)(488*s->progress/100),12},0);
        ui_line_px(c,644,822,104,64,30,pct,ALIGN_RIGHT,0,15,UI_FIT);
    }
    if (s->notice) ui_line_px(c,40,974,604,76,27,s->notice,ALIGN_LEFT,0,15,UI_FIT);
}
void pref_setup(mogo_canvas_t *c,const pref_setup_t *s,bool replay,bool connected) {
    bool english=s->english;
    int step=s->step;
    const char *titles[]={T("系统语言","Language"),"Wi-Fi",T("系统字体","System font"),T("首页组件","Home widgets")};
    const char *hints[]={T("选择你想使用的语言。","Choose your language."),
        T("连接 Wi-Fi 下载推荐字体。","Connect to Wi-Fi to download the font."),
        T("安装后自动设为系统字体和阅读字体。","Use this font for menus and reading."),
        T("选择首页模板，或直接完成以保留当前布局。","Choose a layout or keep the current one.")};
    if (step==SETUP_FONT) {
        ui_draw_icon(c,54,75,26,UI_ICON_CHEVRON_LEFT,0);
        ui_line_px(c,78,75,120,70,26,T("返回","Back"),ALIGN_LEFT,0,15,UI_FIT);
    } else if (!(s->first_boot && step==SETUP_LANG)) page_back_icon_at(c,34,51);
    if (replay) {
        char count[20];
        snprintf(count,sizeof count,"%02d / 04",step+1);
        line(c,644,75,180,26,count,ALIGN_RIGHT,15);
        for (int i=0;i<4;i++) mogo_fill(c,(mogo_rect_t){40+153*i,132,145,i<=step?6:2},i<=step?0:9);
    } else mogo_fill(c,(mogo_rect_t){40,132,604,2},9);
    ui_line_px(c,40,224,604,76,60,titles[step],ALIGN_LEFT,0,15,UI_FIT);
    line(c,40,301,604,27,hints[step],ALIGN_LEFT,15);
    if (step==SETUP_LANG) {
        for (int i=0;i<2;i++) {
            int y=PREF_SETUP_TOP+i*143;
            mogo_fill(c,(mogo_rect_t){40,y,604,2},9);
            ui_line(c,44,y+71,520,98,43,i?"English":"简体中文",ALIGN_LEFT,0,15);
            radio(c,y+71,i==english);
        }
        mogo_fill(c,(mogo_rect_t){40,PREF_SETUP_TOP+286,604,2},9);
    } else if (step==SETUP_WIFI) {
        mogo_fill(c,(mogo_rect_t){40,370,604,2},9);
        ui_line_px(c,40,520,604,76,52,connected?T("已连接","Connected"):T("尚未连接","Not connected"),ALIGN_LEFT,0,15,UI_FIT);
        line(c,40,638,604,28,connected?T("可以继续设置系统字体。","Continue to system font."):
            T("TF 卡已有推荐字体时可直接使用。","Already on your TF card? Use that copy."),ALIGN_LEFT,15);
        mogo_fill(c,(mogo_rect_t){40,708,604,2},9);
        if (!connected) {
            setup_button(c,40,252,T("暂时跳过","Skip"),false);
            setup_button(c,312,332,T("选择网络","Choose network"),true);
            return;
        }
    } else if (step==SETUP_FONT) {
        mogo_fill(c,(mogo_rect_t){40,346,604,2},9);
        ui_line_px(c,40,380,604,45,25,T("推荐字体","Recommended font"),ALIGN_LEFT,0,15,UI_FIT);
        ui_line_px(c,40,436,604,66,52,T("霞鹜新晰黑","LXGW Neo XiHei"),ALIGN_LEFT,0,15,UI_FIT);
        ui_line_px(c,40,491,604,45,28,"Screen   /   7.3 MiB",ALIGN_LEFT,0,15,UI_FIT);
        setup_specimen(c,english);
        mogo_fill(c,(mogo_rect_t){40,708,604,2},9);
        status_radio_icon(c,56,752,false);
        ui_line_px(c,88,752,556,68,25,T("通过 Wi-Fi 下载到 TF 卡","Download to TF card over Wi-Fi"),ALIGN_LEFT,0,15,UI_FIT);
        pref_setup_meter(c,s);
        const char *action=s->installed?T("下一步","Next"):s->downloading?
            T("取消下载","Cancel download"):T("下载并使用","Download and apply");
        pill(c,40,PREF_SETUP_FOOT,604,92,8,0);
        ui_line_px(c,342,PREF_SETUP_FOOT+46,576,80,30,action,ALIGN_CENTER,15,0,UI_FIT);
        if (!s->installed && !s->downloading)
            ui_line_px(c,342,1166,604,60,24,T("暂时跳过","Skip for now"),ALIGN_CENTER,0,15,UI_FIT);
        return;
    } else {
        for (int i=0;i<APP_HOME_PRESET_COUNT;i++) preset_row(c,english,i,s->preset==i);
        line(c,342,940,604,22,T("进入首页后，长按组件区可随时自由拼接","Hold a widget on Home to edit your layout"),ALIGN_CENTER,15);
    }
    setup_button(c,40,604,!replay?T("保存","Save"):step==SETUP_HOME?T("完成","Finish"):T("下一步","Next"),true);
}

enum { WIFI_TABS=374, WIFI_LIST=442, WIFI_FOOT=990 };
int pref_wifi_hit(int x,int y) {
    if (x<36 || x>=648) return -1;
    if (x>=540 && y>=150 && y<206) return WIFI_POWER;
    if (x>=501 && x<624 && y>=222 && y<278) return WIFI_CONNECT;
    if (x>=501 && x<624 && y>=293 && y<343) return WIFI_FORGET;
    if (y>=WIFI_TABS && y<WIFI_TABS+52) return x<336?WIFI_NEAR:x>=348?WIFI_SAVED:-1;
    if (y>=WIFI_FOOT && y<WIFI_FOOT+66)
        return x<100?WIFI_PREV:x>=584?WIFI_NEXT:x>=112 && x<572?WIFI_SCAN:-1;
    return y>=WIFI_LIST && y<WIFI_LIST+88*PREF_WIFI_ROWS?(y-WIFI_LIST)/88:-1;
}
void pref_connection_header(mogo_canvas_t *c,const char *title) {
    page_back_icon(c);
    ui_line(c,342,107,468,70,34,title,ALIGN_CENTER,0,15);
}
void pref_connection_card(mogo_canvas_t *c,int y,int height) { panel(c,36,y,612,height,22,0,0); }
void pref_connection_row(mogo_canvas_t *c,int top,int row,const char *name,const char *info) {
    int y=top+88*row;
    if (row) mogo_fill(c,(mogo_rect_t){64,y,556,2},0);
    ui_line_px(c,64,y+26,520,40,ui_px(28),name,ALIGN_LEFT,0,15,UI_VALUE);
    ui_line(c,64,y+65,520,32,21,info,ALIGN_LEFT,0,15);
    ui_draw_icon(c,615,y+44,26,UI_ICON_CHEVRON_RIGHT,0);
}
void pref_pager(mogo_canvas_t *c,const char *caption,bool rescan) {
    for (int i=0;i<2;i++) {
        int x=i?584:36;
        panel(c,x,990,64,66,18,0,0);
        ui_draw_icon(c,x+32,1023,28,i?UI_ICON_CHEVRON_RIGHT:UI_ICON_CHEVRON_LEFT,0);
    }
    if (rescan) pref_button(c,112,990,460,66,caption,false);
    else line(c,342,1023,454,24,caption,ALIGN_CENTER,15);
}
const char *pref_signal(bool english,int rssi) {
    return rssi>=0?T("信号未知","Unknown"):rssi>-60?T("信号强","Strong"):
           rssi>-75?T("信号良好","Good"):T("信号一般","Weak");
}
void pref_wifi(mogo_canvas_t *c,bool english,const pref_wifi_t *v) {
    pref_connection_header(c,T("无线网络","Wi-Fi"));
    line(c,42,179,360,24,T("当前网络","Current network"),ALIGN_LEFT,15);
    pref_toggle(c,570,179,v->enabled);
    pref_connection_card(c,210,142);
    const char *msg=!v->enabled?T("请打开上方开关","Turn on Wi-Fi above"):
        v->error?v->error:
        v->linked && !v->connected?T("正在获取网络地址…","Getting network address…"):
        v->connected?T("已连接，可传书和对时","Ready for transfers and time sync"):
        T("连接后可传书和对时","Connect for transfers and time sync");
    if (v->current) {
        status_radio_icon(c,74,250,false);
        ui_line_px(c,104,243,375,44,ui_px(27),v->current,ALIGN_LEFT,0,15,UI_VALUE);
        line(c,64,284,419,21,v->connected?T("已连接","Connected"):v->connecting?T("正在连接…","Connecting…"):
             T("已保存 · 尚未连接","Saved · Disconnected"),ALIGN_LEFT,15);
        line(c,64,324,419,19,msg,ALIGN_LEFT,15);
        if (v->enabled) pref_button(c,501,222,123,56,v->linked?T("断开","Disconnect"):T("连接","Connect"),!v->linked);
        if (v->can_forget) line(c,562,318,123,21,T("遗忘网络","Forget"),ALIGN_CENTER,15);
    } else {
        line(c,64,248,556,27,T("尚未保存网络","No saved network"),ALIGN_LEFT,15);
        line(c,64,312,556,21,v->enabled && !v->error?T("请从下方列表选择 WiFi","Select a network below"):msg,ALIGN_LEFT,15);
    }
    char text[96];
    for (int i=0;i<2;i++) {
        snprintf(text,sizeof text,"%s %u",i?T("已保存","Saved"):T("附近网络","Nearby"),i?v->known:v->total);
        line(c,186+i*312,397,292,23,text,ALIGN_CENTER,15);
        mogo_fill(c,(mogo_rect_t){36+i*312,423,300,v->saved==i?3:1},v->saved==i?0:10);
    }
    pref_connection_card(c,WIFI_LIST,88*PREF_WIFI_ROWS);
    if (v->scanning && !v->saved) line(c,342,655,560,25,T("正在扫描 WiFi","Scanning for networks…"),ALIGN_CENTER,15);
    else if (!v->count) {
        line(c,342,620,584,27,v->saved?T("尚未保存网络","No saved networks"):!v->enabled?T("Wi-Fi 已关闭","Wi-Fi is off"):
             v->error?T("扫描没有完成","Scan failed"):T("没有发现可用网络","No networks found"),ALIGN_CENTER,15);
        line(c,342,678,584,22,v->saved?T("附近网络中连接后即可保存","Connect to a nearby network to save it"):
             !v->enabled?T("请打开上方开关","Turn on Wi-Fi above"):T("请靠近路由器后重新扫描","Move closer to the router and rescan"),ALIGN_CENTER,15);
    } else for (unsigned i=0;i<v->count;i++) {
        const pref_network_t *row=v->rows+i;
        const char *state=row->connected?T("已连接","Connected"):row->saved?T("已保存","Saved"):
            row->secure?T("需要密码","Password required"):T("开放网络","Open");
        snprintf(text,sizeof text,"%s · %s",pref_signal(english,row->rssi),state);
        pref_connection_row(c,WIFI_LIST,i,row->ssid,v->saved?state:text);
    }
    unsigned total=v->saved?v->known:v->total;
    snprintf(text,sizeof text,"%s · %u/%u",v->saved?T("已保存","Saved"):v->error?T("重试扫描","Retry"):T("重新扫描","Rescan"),
        v->start/PREF_WIFI_ROWS+1,total?(total+PREF_WIFI_ROWS-1)/PREF_WIFI_ROWS:1);
    pref_pager(c,text,!v->saved);
}
static int widget_top(int row) { return row<=PREF_WIDGET_RECENT?360+(row-1)*104:850; }
int pref_widget_hit(int x,int y) {
    if (x<36 || x>=648) return -1;
    if (y>=196 && y<292) return PREF_WIDGET_EDIT;
    if (x<276 || x>=624) return -1;
    for (int row=PREF_WIDGET_BORDER;row<PREF_WIDGET_COUNT;row++) {
        int top=widget_top(row)+26;
        if (y>=top && y<top+52) return row*3+(x-276)/(row<PREF_WIDGET_RECENT?116:174);
    }
    return -1;
}
void pref_widgets(mogo_canvas_t *c,bool english,pref_widgets_t v) {
    char caption[96];
    snprintf(caption,sizeof caption,T("已放 %u 个组件 · 长按首页也可编辑","%u widgets · Hold on Home to edit"),v.count);
    panel(c,36,196,612,96,20,0,0);
    ui_line(c,62,225,510,36,25,T("编辑首页布局","Edit home layout"),ALIGN_LEFT,0,15);
    ui_line(c,62,264,510,34,19,caption,ALIGN_LEFT,0,15);
    arrow(c,244);
    ui_line(c,50,339,580,32,21,T("卡片与组件","Cards & widgets"),ALIGN_LEFT,0,15);
    pref_card(c,360,416);
    ui_line(c,50,829,580,32,21,T("题头","Header"),ALIGN_LEFT,0,15);
    pref_card(c,850,104);
    const char *labels[]={NULL,T("卡片边框","Border"),T("最近阅读","Reading"),T("阅读统计","Statistics"),
        T("迷你书库","Mini library"),T("题头打卡","Reading streak")};
    const char *options[][3]={{NULL},{T("细灰圆角","Soft"),T("墨框纸影","Paper"),T("无边框","None")},
        {T("书刊","Editorial"),T("画廊","Gallery"),T("叠层","Layered")},
        {T("热力","Heatmap"),T("柱状","Bars"),T("趋势","Trend")},
        {T("随机荐书","Random"),T("最近打开","Recent")},{T("显示","Show"),T("隐藏","Hide")}};
    for (int row=PREF_WIDGET_BORDER;row<PREF_WIDGET_COUNT;row++) {
        int cy=widget_top(row)+52,n=row<PREF_WIDGET_RECENT?3:2,w=348/n;
        if (row>1 && row<=PREF_WIDGET_RECENT) mogo_fill(c,(mogo_rect_t){62,cy-52,560,1},10);
        line(c,62,cy,208,24,labels[row],ALIGN_LEFT,15);
        pill(c,276,cy-26,348,52,24,12);
        for (int i=0;i<n;i++) {
            bool on=v.choice[row]==i;
            if (on) pill(c,280+w*i,cy-22,w-8,44,20,0);
            ui_line(c,276+w*i+w/2,cy,w-22,34,20,options[row][i],ALIGN_CENTER,on?15:0,on?0:12);
        }
    }
}
const char *pref_paper_name(unsigned paper,bool english) {
    return paper==PAPER_GRID?T("方格","Grid"):paper==PAPER_DOTS?T("点阵","Dots"):T("纯白","White");
}
static mogo_rect_t paper_card(int i) { return (mogo_rect_t){36+210*i,464,192,122}; }
static mogo_rect_t paper_gallery_card(int i) { return (mogo_rect_t){36+210*i,702,192,354}; }
int pref_paper_hit(int x,int y) {
    if ((x>=52 && x<396 && y>=188 && y<392) || (x>=412 && x<632 && y>=338 && y<392))
        return PREF_PAPER_PREVIEW;
    for (int i=0;i<3;i++) {
        mogo_rect_t r=paper_card(i);
        if (x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h) return i;
    }
    if (x>=276 && x<440 && y>=608 && y<654) return PREF_PAPER_SCOPE;
    if (x>=452 && x<508 && y>=606 && y<656) return PREF_PAPER_PREV;
    if (x>=592 && x<648 && y>=606 && y<656) return PREF_PAPER_NEXT;
    for (int i=0;i<3;i++) {
        mogo_rect_t r=paper_gallery_card(i);
        if (x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h) return PREF_PAPER_ITEM+i;
    }
    return -1;
}
static void paper_blend_custom(mogo_canvas_t *c,const uint8_t *full,mogo_rect_t dst) {
    if (!c || !c->bits || !full || dst.w<=0 || dst.h<=0) return;
    for (int y=0;y<dst.h;y++) {
        unsigned sy=(unsigned)((uint64_t)y*MOGO_HEIGHT/(unsigned)dst.h);
        if (sy>=MOGO_HEIGHT) sy=MOGO_HEIGHT-1;
        unsigned shift=(sy&1u)*4u;
        for (int x=0;x<dst.w;x++) {
            unsigned sx=(unsigned)((uint64_t)x*MOGO_WIDTH/(unsigned)dst.w);
            if (sx>=MOGO_WIDTH) sx=MOGO_WIDTH-1;
            size_t idx=(size_t)sx*MOGO_HEIGHT+sy;
            unsigned src=(full[idx>>1]>>shift)&15u;
            if (src==15u) continue;
            unsigned ink=mogo_gray(c,dst.x+x,dst.y+y);
            if (!ink) continue;
            mogo_pixel(c,dst.x+x,dst.y+y,(uint8_t)((ink*src+7u)/15u));
        }
    }
}
static void paper_draw_thumb(mogo_canvas_t *c,mogo_rect_t r,const uint8_t *px,uint16_t w,uint16_t h) {
    if (!px || !w || !h) { mogo_fill(c,r,14); return; }
    for (int y=0;y<r.h;y++) {
        int sy=y*h/r.h;
        for (int x=0;x<r.w;x++) {
            int sx=x*w/r.w;
            unsigned idx=(unsigned)sy*w+(unsigned)sx;
            uint8_t g=(px[idx>>1]>>((idx&1u)*4u))&15u;
            mogo_pixel(c,r.x+x,r.y+y,g);
        }
    }
}
void pref_paper_thumb(mogo_canvas_t *c,const pref_paper_bg_t *bg,unsigned slot) {
    if (slot>=3) return;
    mogo_rect_t a=paper_gallery_card(slot);
    paper_draw_thumb(c,(mogo_rect_t){a.x+28,a.y+12,136,242},bg->items[slot].pixels,bg->items[slot].w,bg->items[slot].h);
    if (bg->items[slot].active) {
        pill(c,a.x+146,a.y+18,26,26,13,0);
        ui_line_px(c,a.x+159,a.y+31,20,20,16,"✓",ALIGN_CENTER,15,0,UI_FIT);
    }
}

void pref_paper_ex(mogo_canvas_t *c,bool english,unsigned paper,bool preview,const pref_paper_bg_t *bg) {
    const char *sample[]={T("窗外微风拂过书案，","A breeze crosses the desk."),
        T("墨迹在素纸上静静舒展。","Ink settles on the paper."),
        T("一页一世界，静心品读。","A world on every page.")};
    bool custom_active=bg && bg->active_name && *bg->active_name;
    if (!preview) panel(c,36,172,612,236,20,7,7);
    mogo_rect_t r=preview?(mogo_rect_t){36,178,612,878}:(mogo_rect_t){52,188,344,204};
    panel(c,r.x,r.y,r.w,r.h,10,7,15);
    int x=r.x+(preview?32:16),w=r.w-2*(x-r.x);
    ui_line_px(c,x,r.y+(preview?44:20),w,preview?56:26,preview?22:14,T("第一章  夜读","Chapter 1   Night reading"),ALIGN_LEFT,0,15,UI_FIT);
    if (!custom_active && paper==PAPER_WHITE) mogo_fill(c,(mogo_rect_t){x,r.y+(preview?76:34),w,1},9);
    ui_line_px(c,x,r.y+(preview?148:58),w,preview?70:36,preview?38:22,T("纸墨留香","Paper and ink"),ALIGN_LEFT,0,15,UI_FIT);
    for (int i=0;i<3;i++) ui_line_px(c,x,r.y+(preview?258+72*i:96+32*i),w,preview?66:30,preview?30:19,sample[i],ALIGN_LEFT,0,15,UI_FIT);
    ui_line_px(c,x+w,r.y+r.h-(preview?46:16),100,preview?52:24,preview?22:13,"12%",ALIGN_RIGHT,0,15,UI_FIT);
    mogo_rect_t inner={r.x+3,r.y+3,r.w-6,r.h-6};
    if (custom_active && bg->full) paper_blend_custom(c,bg->full,inner);
    else if (!custom_active) reader_pattern(c,paper,inner);
    if (preview) return;
    line(c,412,207,220,20,custom_active?T("自定义图片","Custom image"):T("内置背景","Built in"),ALIGN_LEFT,15);
    if (custom_active)
        ui_line_px(c,412,256,220,38,ui_px(26),bg->active_name,ALIGN_LEFT,0,15,UI_VALUE);
    else
        line(c,412,256,220,30,pref_paper_name(paper,english),ALIGN_LEFT,15);
    const char *desc[]={T("默认白底","Plain white"),T("24 px 细点方格","24 px grid"),T("32 px 棋盘点阵","32 px dots")};
    line(c,412,302,220,20,custom_active?T("点选下方图片更换","Tap below to change"):desc[paper<3?paper:0],ALIGN_LEFT,15);
    panel(c,412,338,220,54,14,0,0);
    line(c,522,365,204,23,T("全屏预览","Preview"),ALIGN_CENTER,15);
    line(c,36,441,380,23,T("内置背景","Built-in backgrounds"),ALIGN_LEFT,15);
    line(c,648,441,220,18,T("无需 TF 卡","No card required"),ALIGN_RIGHT,15);
    for (int i=0;i<3;i++) {
        mogo_rect_t a=paper_card(i);
        bool on=!custom_active && (unsigned)i==paper;
        panel(c,a.x,a.y,a.w,a.h,14,on?0:9,on?0:15);
        reader_pattern(c,i,(mogo_rect_t){a.x+14,a.y+12,164,58});
        if (!i) for (int j=0;j<3;j++) mogo_fill(c,(mogo_rect_t){a.x+36,a.y+24+14*j,120-15*j,2},10);
        line(c,a.x+96,a.y+93,162,22,pref_paper_name(i,english),ALIGN_CENTER,15);
    }
    if (!bg) {
        line(c,342,652,590,21,T("夜间模式下暂停显示背景","Backgrounds pause in night mode"),ALIGN_CENTER,15);
        return;
    }
    char buf[80];
    if (!bg->offline && bg->count)
        snprintf(buf,sizeof buf,T("自定义图片 · %u 张","Custom · %u"),bg->count);
    else snprintf(buf,sizeof buf,"%s",T("自定义图片","Custom images"));
    line(c,36,631,234,23,buf,ALIGN_LEFT,15);
    if (!bg->offline) {
        panel(c,276,608,164,46,10,bg->show_all?0:7,bg->show_all?0:15);
        ui_line(c,358,631,148,38,20,bg->show_all?T("全部图片","All images"):T("背景目录","Backgrounds"),ALIGN_CENTER,0,15);
    }
    if (!bg->offline && bg->count) {
        unsigned pages=bg->pages?bg->pages:1;
        panel(c,452,606,56,50,10,10,15);
        panel(c,592,606,56,50,10,10,15);
        ui_line(c,480,631,40,36,22,"<",ALIGN_CENTER,bg->page?0:10,15);
        ui_line(c,620,631,40,36,22,">",ALIGN_CENTER,bg->page+1<pages?0:10,15);
        snprintf(buf,sizeof buf,"%u/%u",bg->page+1,pages);
        line(c,550,631,80,20,buf,ALIGN_CENTER,15);
    }
    if (bg->notice && *bg->notice) {
        line(c,36,676,612,18,bg->notice,ALIGN_LEFT,15);
    } else {
        const char *hint=bg->offline?T("请插入 TF 卡以使用自定义图片 · 夜间暂停背景","Insert TF card · Backgrounds pause in night mode"):
            bg->count?T("点选即用 · 夜间模式下暂停显示背景","Tap to apply · Backgrounds pause in night mode"):
            bg->show_all?T("请将 JPG / PNG 放入 TF 卡 pictures 文件夹","Place JPG/PNG in /pictures"):
            T("将图片放入 pictures/backgrounds，或切全部图片","Put images in pictures/backgrounds");
        ui_line(c,36,676,612,26,18,hint,ALIGN_LEFT,5,15);
    }
    if (bg->offline || !bg->count) {
        panel(c,36,702,612,240,18,9,14);
        ui_line(c,342,792,564,40,25,bg->offline?T("TF 卡未插入","No TF card"):T("暂无自定义图片","No custom images"),ALIGN_CENTER,0,15);
        ui_line(c,342,846,564,38,19,bg->offline?T("内置纯白、方格与点阵背景仍可正常使用","Built-in white, grid and dots remain available"):
            bg->show_all?T("请将 JPG / PNG 放入 TF 卡 pictures 文件夹","Copy JPG or PNG into /pictures"):
            T("请放入 pictures/backgrounds，或点击上方切全部图片","Copy into pictures/backgrounds or switch to All"),ALIGN_CENTER,5,15);
    } else {
        for (int slot=0;slot<3;slot++) {
            if (!bg->items[slot].name) break;
            mogo_rect_t a=paper_gallery_card(slot);
            bool active=bg->items[slot].active;
            panel(c,a.x,a.y,a.w,a.h,14,active?0:9,active?0:15);
            pref_paper_thumb(c,bg,slot);
            ui_line_px(c,a.x+96,a.y+304,176,38,ui_px(20),bg->items[slot].name,ALIGN_CENTER,0,15,UI_VALUE);
        }
    }
}
void pref_paper(mogo_canvas_t *c,bool english,unsigned paper,bool preview) {
    pref_paper_ex(c,english,paper,preview,NULL);
}

void pref_profile(mogo_canvas_t *c,const char *name) {
    panel(c,36,206,612,156,28,8,11);
    avatar(c,301,222);
    line(c,342,330,560,28,name,ALIGN_CENTER,15);
}
void pref_profile_header(mogo_canvas_t *c,const char *title) {
    page_back_icon(c);
    ui_line(c,342,107,386,70,34,title,ALIGN_CENTER,0,15);
    mogo_fill(c,(mogo_rect_t){36,174,612,1},9);
}

/* Keep the caret on a UTF-8 boundary even when the beginning scrolls out. */
enum { EDIT_X=53, EDIT_DIVIDER=536, EDIT_WIDTH=466, EDIT_CY=284 };
typedef struct { size_t start,end; int caret,px; } edit_view_t;
static int edit_width(const char *s,size_t start,size_t end,int px) {
    return ui_fixed_run_n(NULL,0,0,px,s+start,end-start,0,15,false);
}
static edit_view_t edit_view(const ui_text_edit_t *edit) {
    int px=ui_px(28);
    edit_view_t v={.end=edit->cursor,.px=px>50?50:px};
    const char *s=edit->text;
    while ((v.caret=edit_width(s,v.start,edit->cursor,v.px))>EDIT_WIDTH-3)
        v.start=ui_text_edit_next(s,v.start);
    while (s[v.end]) {
        size_t next=ui_text_edit_next(s,v.end);
        if (edit_width(s,v.start,next,v.px)>EDIT_WIDTH-3) break;
        v.end=next;
    }
    return v;
}
static void edit_box(mogo_canvas_t *c,const ui_text_edit_t *edit,int cy) {
    ui_draw_round_rect_raw(c,(mogo_rect_t){36,cy-41,612,82},10,0);
    edit_view_t v=edit_view(edit);
    ui_fixed_run_n(c,EDIT_X,cy,v.px,edit->text+v.start,v.end-v.start,0,15,false);
    int h=v.px+10;
    mogo_fill(c,(mogo_rect_t){EDIT_X+v.caret,cy-h/2,3,h},0);
    mogo_fill(c,(mogo_rect_t){EDIT_DIVIDER,cy-29,1,58},0);
    for (int i=0;i<2;i++) for (int dy=-10;dy<=10;dy++) {
        int x=EDIT_DIVIDER+28+56*i+(i?1:-1)*(5-abs(dy));
        mogo_fill(c,(mogo_rect_t){x,cy+dy,2,1},0);
    }
}
void pref_edit(mogo_canvas_t *c,bool english,bool signature,const ui_text_edit_t *edit) {
    line(c,642,107,110,24,T("完成","Done"),ALIGN_RIGHT,15);
    line(c,36,221,612,21,signature?T("状态栏中间显示，留空则隐藏","Shown in the status bar. Leave blank to hide."):
         T("显示在设置页的资料卡","Shown on the profile card in Settings"),ALIGN_LEFT,15);
    edit_box(c,edit,EDIT_CY);
}
bool pref_edit_tap(ui_text_edit_t *edit,int x,int y) {
    if (x<36 || x>=648 || y<243 || y>=325) return false;
    if (x>=EDIT_DIVIDER) ui_text_edit_move(edit,x<EDIT_DIVIDER+56?-1:1);
    else {
        edit_view_t v=edit_view(edit);
        size_t best=v.start;
        int distance=abs(x-EDIT_X);
        for (size_t i=v.start;i<v.end;) {
            i=ui_text_edit_next(edit->text,i);
            int d=abs(x-EDIT_X-edit_width(edit->text,v.start,i,v.px));
            if (d<distance) { best=i; distance=d; }
        }
        ui_text_edit_place(edit,best);
    }
    return true;
}

static ui_text_edit_t masked_edit(const ui_text_edit_t *edit,bool reveal,char mask[65]) {
    ui_text_edit_t shown=*edit;
    if (!reveal) {
        size_t n=strlen(edit->text);
        if (n>64) n=64;
        memset(mask,'*',n);
        mask[n]=0;
        shown.text=mask;
        if (shown.cursor>n) shown.cursor=n;
    }
    return shown;
}
void pref_password(mogo_canvas_t *c,bool english,const char *ssid,const ui_text_edit_t *edit,bool reveal) {
    pref_connection_header(c,T("连接 WiFi","Join Wi-Fi"));
    ui_line_px(c,36,198,610,46,ui_px(28),ssid,ALIGN_LEFT,0,15,UI_VALUE);
    pref_button(c,500,215,148,58,reveal?T("隐藏","Hide"):T("显示","Show"),false);
    char mask[65];
    ui_text_edit_t shown=masked_edit(edit,reveal,mask);
    edit_box(c,&shown,331);
    line(c,36,399,612,22,T("支持英文、数字、符号和空格","Use letters, numbers, symbols and spaces"),ALIGN_LEFT,15);
    pref_button(c,36,434,278,68,T("取消","Cancel"),false);
    pref_button(c,330,434,318,68,T("连接并保存","Connect and save"),true);
}
bool pref_password_tap(ui_text_edit_t *edit,int x,int y,bool reveal) {
    char mask[65];
    ui_text_edit_t shown=masked_edit(edit,reveal,mask);
    if (!pref_edit_tap(&shown,x,y-331+EDIT_CY)) return false;
    edit->cursor=shown.cursor;
    return true;
}

enum { AVATAR_DEFAULT_Y=206, AVATAR_LIST_Y=354, AVATAR_STEP=90 };
int pref_avatar_hit(int x,int y) {
    if (x<36 || x>=648) return -1;
    if (y>=AVATAR_DEFAULT_Y && y<AVATAR_DEFAULT_Y+84) return 0;
    if (y<AVATAR_LIST_Y || y>=AVATAR_LIST_Y+PREF_AVATAR_ROWS*AVATAR_STEP) return -1;
    return 1+(y-AVATAR_LIST_Y)/AVATAR_STEP;
}
void pref_check(mogo_canvas_t *c,int cx,int cy) {
    for (int i=0;i<28*28;i++)
        mogo_pixel(c,cx-14+i%28,cy-14+i/28,(mogo_avatar_check[i/2]>>(i%2?0:4))&15);
}
void pref_avatars(mogo_canvas_t *c,bool english,bool custom,const char *names[],unsigned count,int active) {
    pref_card(c,AVATAR_DEFAULT_Y,84);
    ui_line(c,62,248,490,68,26,T("使用默认图标","Use default icon"),ALIGN_LEFT,0,15);
    if (!custom) pref_check(c,606,248);
    ui_line(c,50,333,584,34,20,T("TF 卡 pictures 目录","TF card pictures folder"),ALIGN_LEFT,0,15);
    if (!count) {
        pref_card(c,AVATAR_LIST_Y,96);
        ui_line(c,342,402,560,56,23,T("未找到图片，请放入 pictures 目录","Add images to the pictures folder"),ALIGN_CENTER,0,15);
        return;
    }
    pref_card(c,AVATAR_LIST_Y,count*AVATAR_STEP);
    for (unsigned i=0;i<count;i++) {
        int y=AVATAR_LIST_Y+i*AVATAR_STEP;
        if (i) mogo_fill(c,(mogo_rect_t){62,y,560,1},9);
        ui_line_px(c,62,y+45,504,70,ui_px(24),names[i],ALIGN_LEFT,0,15,UI_VALUE);
        if ((int)i==active) pref_check(c,606,y+45);
    }
}

static const uint8_t styles[]={SH_RAIL,SH_ACRYLIC,SH_LIST,SH_NOTEPAD};
const char *pref_shelf_name(unsigned id,bool english) {
    if (id==SH_RAIL) return T("深色书轨","Dark rail");
    if (id==SH_LIST) return T("列表书架","List");
    if (id==SH_NOTEPAD) return T("便签本","Notepad");
    return T("亚克力书架","Acrylic");
}
static mogo_rect_t shelf_card(int i) {
    return i<2?(mogo_rect_t){36,263+i*300,612,277}:(mogo_rect_t){36+(i-2)*314,863,298,230};
}
int pref_shelf_hit(int x,int y) {
    for (int i=0;i<4;i++) {
        mogo_rect_t r=shelf_card(i);
        if (x<r.x || x>=r.x+r.w || y<r.y || y>=r.y+r.h) continue;
        if (i<2 && y>=r.y+228) return 4+2*i+(x>=342);
        return i;
    }
    return -1;
}
bool pref_shelf_change(shelf_settings_t *s,int hit) {
    if ((unsigned)hit>=8) return false;
    if (hit<4) s->style=styles[hit];
    else if (hit&1) s->progress^=styles[(hit-4)/2];
    else s->titles^=styles[(hit-4)/2];
    return true;
}
static void shelf_style_toggle(mogo_canvas_t *c,mogo_rect_t rect,const char *caption,bool enabled,int bg) {
    int label_x=rect.x+24;
    mogo_rect_t track={rect.x+rect.w-93,rect.y+(rect.h-39)/2,69,39};
    int px=ui_px(22);
    if (px>32) px=32;
    ui_line_px(c,label_x,rect.y+rect.h/2,track.x-label_x-8,rect.h-8,px,caption,ALIGN_LEFT,0,bg,UI_FIT);
    pill(c,track.x,track.y,track.w,track.h,19,enabled?6:12);
    int cx=enabled?track.x+49:track.x+20,cy=track.y+19;
    pill(c,cx-16,cy-16,32,32,16,0);
    pill(c,cx-15,cy-15,30,30,15,15);
}
static void miniature(painter_t p,int top,bool dark,bool titles,bool progress) {
    for (int j=0;j<3;j++) {
        int x=119+j*155,fill=j==2?9:0,ink=j==1?12:14;
        box(p,x,top,116,145,3);
        box(p,x+1,top+1,114,143,fill);
        box(p,x+7,top+7,102,130,ink);
        box(p,x+8,top+8,100,128,fill);
        box(p,x+28,top+47,60,1,ink);
        box(p,x+39,top+54,38,1,ink);
        box(p,x+44,top+111,28,1,ink);
        if (progress && (j==0 || j==2)) {
            bool done=j==2;
            int x1=x+115,x0=x1-33,y0=top,y1=top+16,r=6;
            int cx=x0+r,cy=y1-r;
            int sx=done?x0-1:x0,ey=done?y1+1:y1;
            for (int py=y0+1;py<=ey;py++) {
                for (int px=sx;px<x1;px++) {
                    int dx=cx-px,dy=py-cy;
                    bool in_tab=px>=x0 && py<=y1 && (px>=cx || py<=cy || dx*dx+dy*dy<=r*r+r/2);
                    if (done) {
                        bool in_halo=px>=x0-1 && py<=y1+1 && (px>=cx || py<=cy || dx*dx+dy*dy<=(r+1)*(r+1)+(r+1)/2);
                        if (in_tab) mogo_pixel(p.c,px,py,0);
                        else if (in_halo) mogo_pixel(p.c,px,py,15);
                    } else if (in_tab) {
                        bool inner=px>=x0+1 && py<=y1-1 && (px>=cx || py<=cy || dx*dx+dy*dy<=(r-1)*(r-1)+(r-1)/2);
                        mogo_pixel(p.c,px,py,inner?15:0);
                    }
                }
            }
            box(p,x0+9,y0+8,16,2,done?15:0);
        }
        if (titles) box(p,142+155*j,top+172,70,3,0);
    }
    if (dark) {
        box(p,99,top+143,486,16,0);
        box(p,99,top+143,486,1,8);
    } else {
        shelf_acrylic_guard(p,(mogo_rect_t){99,top+129,486,35});
    }
}
static void compact(painter_t p,mogo_rect_t art,bool note) {
    if (note) {
        shelf_notepad_thumbnail(p,art);
    } else {
        rounded(p,art.x,art.y,art.w,art.h,9,15);
        for (int j=0;j<3;j++) {
            int top=art.y+10+43*j;
            box(p,art.x+10,top,25,34,j==1?9:0);
            box(p,art.x+47,top+5,110,1,0);
            box(p,art.x+47,top+15,57,1,5);
            box(p,art.x+47,top+25,art.w-60,3,12);
            box(p,art.x+47,top+25,40+25*j,3,4);
        }
    }
}
void pref_shelf_draw(mogo_canvas_t *c,bool english,shelf_settings_t s) {
    painter_t p={.c=c};
    pref_connection_header(c,pref_label(PREF_SHELF,english));
    line(c,36,227,612,23,T("选择书架外观与排列方式","Choose a shelf style and layout"),ALIGN_LEFT,15);
    int title_px=ui_px(23); if (title_px>30) title_px=30;
    int detail_px=ui_px(17); if (detail_px>22) detail_px=22;
    for (int i=0;i<4;i++) {
        mogo_rect_t r=shelf_card(i);
        int id=styles[i],active=s.style==id,bg=active?13:15;
        pill(c,r.x,r.y,r.w,r.h,24,active?6:7);
        pill(c,r.x+2,r.y+2,r.w-4,r.h-4,22,bg);
        int cy=r.y+(i<2?207:179),cx=i<2?609:r.x+r.w-35;
        pill(c,cx-13,cy-13,26,26,13,0);
        pill(c,cx-12,cy-12,24,24,12,bg);
        if (active) pill(c,cx-6,cy-6,12,12,6,0);
        if (i<2) {
            miniature(p,r.y+11,i==0,s.titles&id,s.progress&id);
            ui_line_px(c,68,cy,230,38,title_px,pref_shelf_name(id,english),ALIGN_LEFT,0,bg,UI_FIT);
            ui_line_px(c,310,cy,240,34,detail_px,T("每页 9 本","9 books per page"),ALIGN_LEFT,0,bg,UI_FIT);
            box(p,68,r.y+228,548,1,6);
            shelf_style_toggle(c,(mogo_rect_t){r.x,r.y+228,r.w/2,r.h-228},
                               T("显示书名","Show title"),(s.titles&id)!=0,bg);
            shelf_style_toggle(c,(mogo_rect_t){r.x+r.w/2,r.y+228,r.w-r.w/2,r.h-228},
                               T("显示封面进度","Cover progress"),(s.progress&id)!=0,bg);
        } else {
            compact(p,(mogo_rect_t){r.x+22,r.y+13,r.w-44,145},i==3);
            ui_line_px(c,r.x+22,cy,r.w-74,34,title_px,pref_shelf_name(id,english),ALIGN_LEFT,0,bg,UI_FIT);
            ui_line_px(c,r.x+22,r.y+207,r.w-44,28,detail_px,
                       i==2?T("含封面 · 每页 4 本","Covers · 4 books per page"):
                            T("无封面 · 每页 10 本","No covers · 10 books per page"),
                       ALIGN_LEFT,0,bg,UI_FIT);
        }
    }
}
int pref_quick_hit(int x,int y,int total) {
    if (x<36 || x>=648) return -1;
    if (y>=PREF_QUICK_RESET && y<PREF_QUICK_RESET+68) return 3*total;
    if (y<PREF_QUICK_TOP || y>=PREF_QUICK_TOP+total*PREF_QUICK_STEP) return -1;
    return 3*((y-PREF_QUICK_TOP)/PREF_QUICK_STEP)+(x<PREF_QUICK_UP?0:x<PREF_QUICK_DOWN?1:2);
}
void pref_quick_draw(mogo_canvas_t *c,bool english,const char *const names[],int count,int total) {
    char buf[48];
    pref_header(c,english,pref_label(PREF_QUICK,english));
    snprintf(buf,sizeof buf,T("已选 %d / %d","Selected %d / %d"),count,total);
    line(c,50,216,220,21,buf,ALIGN_LEFT,15);
    line(c,634,216,358,20,T("点按开关 · 箭头排序","Tap to show · Arrows to sort"),ALIGN_RIGHT,15);
    pref_card(c,PREF_QUICK_TOP,total*PREF_QUICK_STEP);
    painter_t p={.c=c};
    for (int i=0;i<total;i++) {
        int y=PREF_QUICK_TOP+i*PREF_QUICK_STEP,cy=y+PREF_QUICK_STEP/2;
        bool visible=i<count;
        if (i) box(p,112,y,516,1,9);
        pill(c,61,cy-15,30,30,15,visible?0:9);
        if (!visible) pill(c,63,cy-13,26,26,13,15);
        else for (int j=0;j<17;j++) box(p,67+j,cy+4-abs(j-5),3,3,15);
        line(c,112,cy,265,25,names[i],ALIGN_LEFT,15);
        snprintf(buf,sizeof buf,"%d-%d",i/4+1,i%4+1);
        line(c,426,cy,90,20,visible?buf:T("隐藏","Hidden"),ALIGN_CENTER,15);
        for (int k=0;k<2;k++) {
            int to=i+(k?1:-1);
            bool enabled=to>=0 && to<total && visible==(to<count);
            for (int j=-8;j<=8;j++) box(p,515+80*k+j,cy-2+(k?-1:1)*(abs(j)-4),3,4,enabled?0:12);
        }
    }
    panel(c,36,PREF_QUICK_RESET,612,68,32,5,11);
    line(c,342,PREF_QUICK_RESET+34,580,24,T("恢复默认","Reset layout"),ALIGN_CENTER,15);
}
static mogo_rect_t gesture_width_rect(int i) { return (mogo_rect_t){64+186*i,428,184,52}; }
static bool rect_contains(mogo_rect_t r,int x,int y) {
    return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}
int pref_gestures_hit(int x,int y) {
    if (rect_contains((mogo_rect_t){36,212,612,122},x,y)) return PREF_GEST_TOGGLE;
    for (int i=0;i<3;i++)
        if (rect_contains(gesture_width_rect(i),x,y)) return PREF_GEST_WIDTH+i;
    return PREF_GEST_NONE;
}
void pref_gestures_draw(mogo_canvas_t *c,bool english,bool enabled,unsigned width) {
    if (width>2) width=1;
    static const int widths_px[]={24,36,52};
    const char *const labels[]={T("窄","Narrow"),T("标准","Standard"),T("宽","Wide")};
    pref_card(c,212,122);
    ui_line_px(c,62,248,468,48,ui_px(27),T("手势操作","Gesture controls"),ALIGN_LEFT,0,15,UI_FIT);
    ui_line_px(c,62,296,468,44,ui_px(20),T("从两侧边缘向内滑动返回","Swipe in from either edge to go back"),ALIGN_LEFT,5,15,UI_FIT);
    pref_toggle(c,546,273,enabled);

    ui_line(c,50,379,584,32,18,T("边缘宽度","Edge width"),ALIGN_LEFT,0,15);
    pref_card(c,400,192);
    pill(c,60,424,564,60,18,9);
    pill(c,61,425,562,58,17,12);
    int seg_px=ui_px(24);
    for (int i=0;i<3;i++) seg_px=ui_fit_px(seg_px,168,42,labels[i]);
    for (int i=0;i<3;i++) {
        mogo_rect_t r=gesture_width_rect(i);
        bool active=enabled && width==(unsigned)i;
        if (active) pill(c,r.x,r.y,r.w,r.h,14,0);
        ui_line_px(c,r.x+r.w/2,r.y+r.h/2,r.w-12,r.h-8,seg_px,labels[i],ALIGN_CENTER,
                   active?15:(enabled?4:8),active?0:12,UI_FIT);
    }
    int edge=564*widths_px[width]/MOGO_WIDTH;
    mogo_rect_t strip={60,506,564,60};
    pill(c,strip.x,strip.y,strip.w,strip.h,14,enabled?8:12);
    pill(c,strip.x+1,strip.y+1,strip.w-2,strip.h-2,13,15);
    if (enabled) {
        for (int y=2;y<strip.h-2;y++) {
            for (int x=2;x<edge;x++)
                if (ui_home_card_in_round_rect(x,y,strip.w,strip.h,14)) {
                    mogo_pixel(c,strip.x+x,strip.y+y,12);
                    mogo_pixel(c,strip.x+strip.w-1-x,strip.y+y,12);
                }
        }
        ui_draw_icon(c,strip.x+edge/2,strip.y+strip.h/2,24,UI_ICON_CHEVRON_RIGHT,0);
        ui_draw_icon(c,strip.x+strip.w-edge/2,strip.y+strip.h/2,24,UI_ICON_CHEVRON_LEFT,0);
    }
    ui_draw_round_rect_raw(c,strip,14,enabled?0x80:0xc0);
    ui_line_px(c,strip.x+strip.w/2,strip.y+strip.h/2,strip.w-2*edge-16,40,ui_px(20),
               T("当前两侧热区示意","Active edge zones"),ALIGN_CENTER,enabled?0:6,15,UI_FIT);

    ui_line(c,50,637,584,32,18,T("手势说明","Gesture guide"),ALIGN_LEFT,0,15);
    pref_card(c,658,148);
    ui_line_px(c,62,695,560,50,ui_px(24),T("边缘向内滑：返回上一级","Swipe in from an edge to go back"),ALIGN_LEFT,0,15,UI_FIT);
    mogo_fill(c,(mogo_rect_t){62,732,560,1},9);
    ui_line_px(c,62,769,560,50,ui_px(24),T("设置页内部横滑：循环切换分页","Inner swipe in Settings: cycle tabs"),ALIGN_LEFT,0,15,UI_FIT);
}
