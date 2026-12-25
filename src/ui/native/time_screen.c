// SPDX-License-Identifier: GPL-3.0-only
#include "time_screen.h"
#include "app/settings_view.h"
#include "app/chart_paint.h"
#include "app/dashboard.h"
#include "system_time_internal.h"
#include "net/network_time.h"
#include "device_zone.h"
#include <stdio.h>
#include <stdlib.h>

#define T(zh,en) (english?(en):(zh))
static bool english,west;
static unsigned region;
static int magnitude;
static enum { CLOCK_MAIN, CITY_LIST, CUSTOM_OFFSET, EDIT_TIME } view;
static struct tm manual;
static network_sync_t shown;
static const struct { const char *city,*country,*name,*nation; } places[]={
    {"北京","中国","Beijing","China"},{"香港","中国","Hong Kong","China"},{"台北","","Taipei",""},{"东京","日本","Tokyo","Japan"},
    {"首尔","韩国","Seoul","Korea"},{"新加坡","","Singapore",""},{"曼谷","泰国","Bangkok","Thailand"},{"新德里","印度","New Delhi","India"},
    {"伦敦","英国","London","UK"},{"巴黎","法国","Paris","France"},{"柏林","德国","Berlin","Germany"},{"罗马","意大利","Rome","Italy"},
    {"马德里","西班牙","Madrid","Spain"},{"苏黎世","瑞士","Zurich","Switzerland"},{"雅典","希腊","Athens","Greece"},{"莫斯科","俄罗斯","Moscow","Russia"},
    {"纽约","美国","New York","USA"},{"芝加哥","美国","Chicago","USA"},{"丹佛","美国","Denver","USA"},{"洛杉矶","美国","Los Angeles","USA"},
    {"多伦多","加拿大","Toronto","Canada"},{"温哥华","加拿大","Vancouver","Canada"},{"墨西哥城","墨西哥","Mexico City","Mexico"},{"圣保罗","巴西","São Paulo","Brazil"},
    {"悉尼","澳大利亚","Sydney","Australia"},{"阿德莱德","澳大利亚","Adelaide","Australia"},{"珀斯","澳大利亚","Perth","Australia"},{"奥克兰","新西兰","Auckland","New Zealand"},
    {"开罗","埃及","Cairo","Egypt"},{"约翰内斯堡","南非","Johannesburg","South Africa"},{"内罗毕","肯尼亚","Nairobi","Kenya"},{"协调世界时","","UTC",""}
};
_Static_assert(sizeof places/sizeof *places==ZONE_CITIES,"city order must match zone_data.inc");

static const char *city_name(unsigned id) {
    return id>=ZONE_CITIES?T("自定义时区","Custom zone"):T(places[id].city,places[id].name);
}
static void offset_text(char out[24],int m) {
    snprintf(out,24,"UTC%c%02d:%02d",m<0?'-':'+',abs(m)/60,abs(m)%60);
}
void time_screen_open(void) { view=CLOCK_MAIN; }
bool time_screen_back(void) {
    if (view==CLOCK_MAIN) return false;
    view=view==CUSTOM_OFFSET?CITY_LIST:CLOCK_MAIN;
    return true;
}
unsigned time_screen_layout(void) { return view*4+region; }
bool time_screen_changed(void) { return shown!=network_time_sync_status(); }
static void divider(mogo_canvas_t *c,int y) { mogo_fill(c,(mogo_rect_t){62,y,560,1},9); }
static void segments(mogo_canvas_t *c,int x,int y,int w,int h,const char **names,int count,int active) {
    painter_t p={.c=c};
    rounded(p,x,y,w,h,19,12);
    for (int i=0;i<count;i++) {
        int l=x+i*w/count,r=x+(i+1)*w/count;
        if (i==active) {
            rounded(p,l+5,y+5,r-l-10,h-10,15,2);
            rounded(p,l+7,y+7,r-l-14,h-14,13,15);
        }
        ui_line(c,(l+r)/2,y+h/2,r-l-18,h-16,24,names[i],ALIGN_CENTER,0,i==active?15:12);
    }
}
static void draw_zones(mogo_canvas_t *c,unsigned id,int64_t now,int offset) {
    const char *tabs[]={T("亚洲","Asia"),T("欧洲","Europe"),T("美洲","Americas"),T("其他","Other")};
    segments(c,36,204,612,70,tabs,4,region);
    pref_card(c,300,640);
    char value[24];
    for (int i=0;i<8;i++) {
        unsigned n=region*8+i;
        int y=340+80*i;
        if (i) divider(c,y-40);
        offset_text(value,device_zone_minutes(n,now));
        ui_line(c,62,y,178,64,26,city_name(n),ALIGN_LEFT,0,15);
        ui_line(c,250,y,154,64,20,T(places[n].country,places[n].nation),ALIGN_LEFT,0,15);
        ui_line(c,568,y,158,64,22,value,ALIGN_RIGHT,0,15);
        if (id==n) pref_check(c,606,y);
    }
    pref_card(c,970,94);
    ui_line(c,62,1017,280,74,25,city_name(ZONE_CUSTOM),ALIGN_LEFT,0,15);
    offset_text(value,offset);
    ui_line(c,568,1017,218,64,20,id==ZONE_CUSTOM?value:T("固定 UTC 偏移","Fixed UTC offset"),ALIGN_RIGHT,0,15);
    if (id==ZONE_CUSTOM) pref_check(c,590,1017);
    ui_draw_icon(c,618,1017,24,UI_ICON_CHEVRON_RIGHT,0);
}
static void draw_custom(mogo_canvas_t *c) {
    const char *signs[]={T("东区 (+)","East (+)"),T("西区 (-)","West (-)")},*mins[]={"00","15","30","45"};
    const char *labels[]={T("方向","Direction"),T("小时","Hours"),T("分钟","Minutes")};
    ui_line(c,50,375,584,34,20,T("与 UTC 的时差","UTC offset"),ALIGN_LEFT,0,15);
    pref_card(c,396,324);
    for (int i=0;i<3;i++) {
        if (i) divider(c,396+108*i);
        ui_line(c,62,450+108*i,145,64,25,labels[i],ALIGN_LEFT,0,15);
    }
    segments(c,221,418,401,64,signs,2,west);
    char hours[12];
    snprintf(hours,sizeof hours,"%02d",magnitude/60);
    pref_button(c,221,526,88,64,"−",false);
    pref_button(c,534,526,88,64,"+",false);
    ui_line(c,422,558,212,64,33,hours,ALIGN_CENTER,0,15);
    segments(c,221,634,401,64,mins,4,magnitude%60/15);
    ui_line(c,50,766,584,52,21,T("固定时差，不随夏令时变化。","Fixed offsets ignore daylight saving time."),ALIGN_LEFT,0,15);
    pref_button(c,36,841,294,78,T("取消","Cancel"),false);
    pref_button(c,354,841,294,78,T("保存","Save"),true);
}
static void draw_manual(mogo_canvas_t *c,unsigned id,const char *offset) {
    ui_line(c,50,223,300,34,20,city_name(id),ALIGN_LEFT,0,15);
    ui_line(c,634,223,260,34,20,offset,ALIGN_RIGHT,0,15);
    pref_card(c,246,390);
    const char *fields[]={T("年","Year"),T("月","Month"),T("日","Day"),T("时","Hour"),T("分","Minute")};
    int vals[]={manual.tm_year+1900,manual.tm_mon+1,manual.tm_mday,manual.tm_hour,manual.tm_min};
    for (int i=0;i<5;i++) {
        int x=52+118*i;
        char text[16];
        snprintf(text,sizeof text,"%02d",vals[i]);
        ui_line(c,x+54,290,108,44,22,fields[i],ALIGN_CENTER,0,15);
        pref_button(c,x,326,108,64,"+",false);
        ui_line(c,x+54,451,108,86,34,text,ALIGN_CENTER,0,15);
        pref_button(c,x,512,108,64,"−",false);
    }
    pref_button(c,36,680,612,78,T("保存时间","Save time"),true);
    pref_button(c,36,782,612,78,T("取消","Cancel"),false);
}
void time_screen_draw(mogo_canvas_t *c,bool en) {
    english=en;
    system_time_settings_t cfg;
    system_time_get_settings(&cfg);
    unsigned id=system_time_zone();
    int64_t now=system_time_get_utc();
    shown=network_time_sync_status();
    const char *titles[]={T("日期与时间","Date & time"),T("时区","Time zone"),city_name(ZONE_CUSTOM),T("手动设置时间","Set time")};
    pref_profile_header(c,titles[view]);
    if (view==CITY_LIST) { draw_zones(c,id,now,cfg.timezone_minutes); return; }
    char offset[24],value[96];
    bool custom=view==CUSTOM_OFFSET;
    int delta=custom?(west?-magnitude:magnitude):cfg.timezone_minutes;
    offset_text(offset,delta);
    if (view==EDIT_TIME) { draw_manual(c,id,offset); return; }
    pref_card(c,206,124);
    ui_line(c,62,239,300,34,20,custom?T("调整后时间","Adjusted time"):T("当前时间","Current time"),ALIGN_LEFT,0,15);
    ui_line(c,622,239,240,34,21,offset,ALIGN_RIGHT,0,15);
    time_t civil=now+delta*60;
    struct tm tm;
    if (now<SYSTEM_TIME_MIN_UTC || !gmtime_r(&civil,&tm) || !strftime(value,sizeof value,"%Y-%m-%d  %H:%M",&tm))
        strcpy(value,T("未设置","Not set"));
    ui_line(c,62,288,560,56,36,value,ALIGN_LEFT,0,15);
    if (custom) { draw_custom(c); return; }
    ui_line(c,50,375,584,34,20,T("校准与设置","Time settings"),ALIGN_LEFT,0,15);
    pref_card(c,PREF_TIME_TOP,336);
    const char *labels[]={T("时区","Time zone"),T("自动对时","Automatic time"),T("立即网络对时","Sync now"),T("手动设置","Set manually")};
    const char *values[]={city_name(id),NULL,shown==SYNC_BUSY?T("同步中…","Syncing…"):T("同步","Sync"),T("编辑","Edit")};
    for (int i=0;i<4;i++) {
        int cy=PREF_TIME_TOP+42+84*i;
        if (i) divider(c,cy-42);
        ui_line(c,62,cy,286,68,25,labels[i],ALIGN_LEFT,0,15);
        if (i==1) pref_toggle(c,546,cy,cfg.automatic);
        else {
            ui_line(c,594,cy,236,64,i?20:22,values[i],ALIGN_RIGHT,0,15);
            ui_draw_icon(c,618,cy,24,UI_ICON_CHEVRON_RIGHT,0);
        }
    }
    uint32_t last=system_time_last_sync();
    int64_t age=now-last;
    if (!last || age<60) strcpy(value,!last?T("上次对时：从未","Last sync: never"):T("上次对时：刚刚","Last sync: just now"));
    else {
        int unit=age<3600?60:age<86400?3600:86400;
        const char *suffix=unit==60?T("分钟前","min ago"):unit==3600?T("小时前","h ago"):T("天前","days ago");
        snprintf(value,sizeof value,"%s %u %s",T("上次对时：","Last sync:"),(unsigned)(age/unit),suffix);
    }
    ui_line(c,50,777,584,38,21,value,ALIGN_LEFT,0,15);
    const char *msg=shown==SYNC_DONE?T("网络对时完成","Time synchronized"):shown==SYNC_FAILED?T("网络对时失败，请重试","Sync failed. Try again."):
        shown==SYNC_OFFLINE?T("请先连接 Wi-Fi，再重试","Connect to Wi-Fi and retry"):"";
    ui_line(c,50,824,584,40,22,msg,ALIGN_LEFT,0,15);
    pref_card(c,878,86);
    pref_row(c,878,0,T("时间格式","Time format"),cfg.hour24?"24 h":"12 h",false);
}

static int hit(point_t p) {
    int x=p.x,y=p.y;
    if (x<36 || x>=648) return -1;
    switch (view) {
    case CLOCK_MAIN:
        if (y>=PREF_TIME_TOP && y<PREF_TIME_TOP+336) return (y-PREF_TIME_TOP)/84;
        if (y>=878 && y<964) return 4;
        break;
    case CITY_LIST:
        if (y>=204 && y<274) return (x-36)*4/612;
        if (y>=300 && y<940) return 4+(y-300)/80;
        if (y>=970 && y<1064) return 12;
        break;
    case CUSTOM_OFFSET:
        if (y>=841 && y<919) return x<330?8:x>=354?9:-1;
        if (x<221 || x>=622) break;
        if (y>=418 && y<482) return x>=421;
        if (y>=526 && y<590) return x<309?2:x>=534?3:-1;
        if (y>=634 && y<698) return 4+(x-221)*4/401;
        break;
    case EDIT_TIME:
        if (y>=680 && y<758) return 10;
        if (y>=782 && y<860) return 11;
        if (x<52 || x>=632 || (x-52)%118>=108) break;
        if (y>=326 && y<390) return (x-52)/118;
        if (y>=512 && y<576) return 5+(x-52)/118;
        break;
    }
    return -1;
}
static void adjust_field(int i,int step) {
    int *fields[]={&manual.tm_year,&manual.tm_mon,&manual.tm_mday,&manual.tm_hour,&manual.tm_min};
    int min[]={124,0,1,0,0},max[]={199,11,31,23,59};
    static const int days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    max[2]=days[manual.tm_mon]+(manual.tm_mon==1 && manual.tm_year%4==0);
    int next=*fields[i]+step;
    *fields[i]=next<min[i]?max[i]:next>max[i]?min[i]:next;
    int limit=days[manual.tm_mon]+(manual.tm_mon==1 && manual.tm_year%4==0);
    if (manual.tm_mday>limit) manual.tm_mday=limit;
}
void time_screen_tap(point_t first,point_t p) {
    int i=hit(p);
    if (i<0 || i!=hit(first)) return;
    system_time_settings_t cfg;
    system_time_get_settings(&cfg);
    bool ok=true;
    switch (view) {
    case CLOCK_MAIN:
        if (network_time_sync_status()==SYNC_BUSY && i!=4) return;
        if (i==0) {
            unsigned id=system_time_zone();
            region=id<ZONE_CITIES?id/8:0;
            view=CITY_LIST;
        } else if (i==1) ok=system_time_request_automatic(!cfg.automatic);
        else if (i==2) network_time_sync_now();
        else if (i==3) {
            if (!system_time_get_local(&manual)) manual=(struct tm){.tm_year=124,.tm_mday=1,.tm_hour=12};
            manual.tm_sec=0;
            view=EDIT_TIME;
        } else {
            ok=system_time_request_hour24(!cfg.hour24);
            if (ok) home_hour_format(!cfg.hour24);
        }
        break;
    case CITY_LIST:
        if (i<4) region=i;
        else if (i==12) {
            west=cfg.timezone_minutes<0;
            magnitude=abs(cfg.timezone_minutes)/15*15;
            view=CUSTOM_OFFSET;
        } else {
            ok=system_time_request_city(region*8+i-4);
            if (ok) view=CLOCK_MAIN;
        }
        break;
    case CUSTOM_OFFSET:
        if (i==8) view=CITY_LIST;
        else if (i==9) {
            ok=system_time_request_timezone(west?-magnitude:magnitude);
            if (ok) view=CLOCK_MAIN;
        } else {
            if (i<2) west=i;
            else if (i==2) magnitude-=magnitude>=60?60:0;
            else if (i==3) magnitude+=60;
            else magnitude=magnitude/60*60+(i-4)*15;
            if (magnitude>(west?-ZONE_MIN:ZONE_MAX)) magnitude=west?-ZONE_MIN:ZONE_MAX;
        }
        break;
    case EDIT_TIME:
        if (i==11) view=CLOCK_MAIN;
        else if (i==10) {
            if (system_time_edit_local(&manual)) view=CLOCK_MAIN;
            else native_notice(T("请检查日期、夏令时或设备时钟","Check date, daylight saving time or clock"));
        } else adjust_field(i%5,i<5?1:-1);
        break;
    }
    if (!ok) native_notice(T("保存失败，请重试","Could not save. Retry."));
}
