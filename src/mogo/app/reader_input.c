// SPDX-License-Identifier: GPL-3.0-only
#include "reader_input.h"
#include "dashboard.h"
#include "../../../assets/mogo/input.inc"
#include <stdio.h>

/* Keep the E4P action numbers. KEY1 belongs to the factory power path. */
static const uint8_t actions[]={RC_PREVIOUS,RC_NEXT,RC_CHAPTER_UP,RC_CHAPTER_DOWN,RC_BACK,RC_RETURN,
    RC_SHOW,RC_REFRESH,RC_LIGHT,RC_TOUCH,RC_CAPTURE,RC_NIGHT,RC_TTS,RC_NONE};

rc_input_t rc_input_default(bool reverse) {
    return (rc_input_t){10,0,{{reverse?RC_NEXT:RC_PREVIOUS,RC_NONE,RC_BACK},
                              {reverse?RC_PREVIOUS:RC_NEXT,RC_NONE,RC_BACK}}};
}
unsigned rc_interval(unsigned i) {
    static const uint8_t steps[]={5,10,15,20,30};
    return i<sizeof steps?steps[i]:0;
}
rc_action_t rc_binding_choice(unsigned option) {
    return option<sizeof actions?actions[option]:RC_NONE;
}
bool rc_input_valid(const rc_input_t *p) {
    if (!p || p->locked>1) return false;
    bool interval=false,recovery=false;
    for (unsigned i=0;i<5;i++) interval|=p->seconds==rc_interval(i);
    for (int k=0;k<2;k++) {
        if (p->keys[k][RC_DOUBLE]!=RC_NONE) return false;
        static const uint8_t slots[]={RC_SINGLE,RC_HOLD};
        for (unsigned i=0;i<2;i++) {
            unsigned a=p->keys[k][slots[i]];
            if (!memchr(actions,a,sizeof actions)) return false;
            recovery|=a==RC_TOUCH;
        }
    }
    return interval && (!p->locked || recovery);
}
uint32_t rc_turn_delay(const rc_timer_t *timer,unsigned seconds,uint32_t now) {
    uint32_t interval=(seconds?seconds:10)*1000u;
    uint32_t elapsed=now-timer->start;
    return elapsed>=interval?0:interval-elapsed;
}
bool rc_due(rc_timer_t *timer,unsigned seconds,uint32_t now,bool eligible) {
    if (!timer->active || !eligible) { timer->armed=false; return false; }
    if (!timer->armed || now-timer->last>1000) {
        timer->armed=true;
        timer->start=now;
    }
    timer->last=now;
    if (rc_turn_delay(timer,seconds,now)) return false;
    timer->armed=false;
    return true;
}
int rc_click_event(rc_press_t press,bool reader,bool has_hold) {
    if (reader && press.key!=1) return has_hold && press.duration>=RC_HOLD_MS?RC_HOLD:RC_SINGLE;
    return press.duration>=3000u?RC_HOLD:RC_SINGLE;
}
static int top(rc_panel_t panel) {
    switch (panel) {
    case RC_TURN: return 190;
    case RC_AUTO: return 640;
    case RC_KEYS: return 300;
    case RC_BIND: return 552;
    default: return 412;
    }
}
static mogo_rect_t item(rc_panel_t panel,int i) {
    if (panel==RC_AUTO) return i?(mogo_rect_t){38+(i-1)*124,948,112,84}:(mogo_rect_t){36,756,612,112};
    if (panel==RC_TURN) return (mogo_rect_t){36,290+i*180,612,166};
    if (panel==RC_BIND) return (mogo_rect_t){36+i%2*314,652+i/2*72+(i>=4?14:0),298,64};
    if (panel==RC_KEYS) return i<2?(mogo_rect_t){36+i*310,422,302,112}:
        (mogo_rect_t){36,619+(i-2)*88,612,88};
    if (i<3) return (mogo_rect_t){36+i*208,520,196,64};
    return (mogo_rect_t){36,608+(i-3)*120,612,112};
}
static unsigned count(rc_panel_t panel) {
    switch (panel) {
    case RC_AUTO: return 6;
    case RC_KEYS: return 4;
    case RC_TURN: return 4;
    case RC_SETTINGS: case RC_PAGE_SETTINGS: return 8;
    case RC_REFRESH_SETTINGS: return 5;
    case RC_BIND: return sizeof actions;
    default: return 7;
    }
}
rc_action_t rc_input_hit(rc_panel_t panel,int x,int y) {
    if (y<top(panel)) return RC_DISMISS;
    if (x>=32 && x<96 && y>=top(panel)+25 && y<top(panel)+89) return RC_CLOSE;
    for (unsigned i=0;i<count(panel);i++) {
        mogo_rect_t r=item(panel,i);
        if (x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h) return RC_ROW+i;
    }
    return RC_NONE;
}
static void pill(painter_t p,mogo_rect_t r,const char *text,bool selected) {
    rounded(p,r.x,r.y,r.w,r.h,16,selected?0:14);
    label(p,r.x+r.w/2,r.y+r.h/2,r.w-14,text,selected?15:0);
}
static void auto_pill(painter_t p,mogo_rect_t r,const char *text,bool selected) {
    rounded(p,r.x,r.y,r.w,r.h,18,selected?0:7);
    if (!selected) rounded(p,r.x+2,r.y+2,r.w-4,r.h-4,16,15);
    label(p,r.x+r.w/2,r.y+r.h/2,r.w-14,text,selected?15:0);
}
static void line(painter_t p,int x,int cy,int width,unsigned px,const char *s,int paper) {
    ui_line(p.c,x,cy,width,42,px,s,ALIGN_LEFT,0,paper);
}
void rc_icon(painter_t p,int i,int cx,int cy,int bg) {
    const uint8_t *pixels=mogo_input_icons+i*338;
    int side=i==RC_ICON_BACK?52:26;
    for (int j=0;j<side*side;j++) {
        int gray=(pixels[j/2]>>(j%2?0:4))&15;
        if (gray!=15) mogo_pixel(p.c,cx-side/2+j%side,cy-side/2+j/side,bg?gray*bg/15:15-gray);
    }
}
static void icon(painter_t p,int i,int cx,int cy,int bg) { rc_icon(p,i,cx,cy,bg); }
/* E4P ui_nav_back(36,79) uses a smaller circle than the reader sheets. */
void page_back_icon_at(mogo_canvas_t *c,int x,int y) {
    for (int i=0;i<48*48;i++) {
        int gray=(mogo_page_back[i/2]>>(i%2?0:4))&15;
        if (gray<15) mogo_pixel(c,x+i%48,y+i/48,gray);
    }
}
void page_back_icon(mogo_canvas_t *c) { page_back_icon_at(c,34,90); }
void rc_back_icon(painter_t p,int y) { rc_icon(p,RC_ICON_BACK,64,y+57,15); }
static void ring(painter_t p,int x,int y,int radius,int gray) {
    rounded(p,x-radius,y-radius,2*radius,2*radius,radius,gray);
}
void rc_sheet(painter_t p,int y,const char *title,bool back) {
    rounded(p,0,y,684,1216-y+28,28,5);
    rounded(p,2,y+2,680,1216-y+26,26,15);
    rounded(p,292,y+14,100,7,3,4);
    if (back) rc_back_icon(p,y);
    if (title && *title) ui_line(p.c,342,y+59,464,66,30,title,ALIGN_CENTER,0,15);
}
void rc_lock_icon(painter_t p,int cx,int cy,int ink,int bg) {
    rounded(p,cx-6,cy-11,12,11,6,ink);
    rounded(p,cx-4,cy-9,8,9,4,bg);
    rounded(p,cx-9,cy-2,18,14,3,ink);
    box(p,cx-1,cy+2,2,5,bg);
}
void rc_rotate_icon(painter_t p,int cx,int cy,int ink,int bg) {
    const uint8_t *pixels=mogo_input_icons+7*338+52*52/2;
    const int side=30;
    for (int j=0;j<side*side;j++) {
        int alpha=15-((pixels[j/2]>>(j%2?0:4))&15);
        if (!alpha) continue;
        int out=bg>=ink?bg-((bg-ink)*alpha+7)/15:bg+((ink-bg)*alpha+7)/15;
        mogo_pixel(p.c,cx-side/2+j%side,cy-side/2+j/side,out);
    }
}
void rc_copy_icon(painter_t p,int cx,int cy,int ink,int bg) {
    rounded(p,cx-9,cy-9,13,14,3,ink);
    rounded(p,cx-7,cy-7,9,10,2,bg);
    rounded(p,cx-3,cy-4,13,14,3,ink);
    rounded(p,cx-1,cy-2,9,10,2,bg);
}
void rc_check_badge(painter_t p,int cx,int cy) {
    ring(p,cx,cy,12,0);
    for (int i=0;i<5;i++) box(p,cx-5+i,cy+i-1,2,2,15);
    for (int i=0;i<8;i++) box(p,cx-1+i,cy+3-i,2,2,15);
}
void rc_switch(painter_t p,int x,int cy,bool on,bool locked) {
    rounded(p,x,cy-19,69,39,19,on?(locked?8:3):12);
    int kx=x+(on?32:4);
    rounded(p,kx,cy-16,33,33,16,locked?6:0);
    rounded(p,kx+2,cy-14,29,29,14,15);
    if (locked) {
        int cx=kx+16;
        rounded(p,cx-4,cy-7,8,7,4,3);
        rounded(p,cx-2,cy-5,4,5,2,15);
        rounded(p,cx-6,cy-1,12,9,2,3);
    }
}
void rc_pill_slider(painter_t p,mogo_rect_t r,const char *left,const char *right,
                    const char *value,int index,int count,int left_px,int right_px) {
    int rad=r.h/2,cy=r.y+rad;
    bool narrow=r.w<400;
    int kr=narrow?33:37,pad=narrow?72:68,lpad=narrow?22:32;
    rounded(p,r.x,r.y,r.w,r.h,rad,0);
    rounded(p,r.x+2,r.y+2,r.w-4,r.h-4,rad-2,15);
    if (left) ui_line_px(p.c,r.x+lpad,cy,36,52,left_px,left,ALIGN_CENTER,0,15,UI_FIT);
    if (right) ui_line_px(p.c,r.x+r.w-lpad,cy,36,52,right_px,right,ALIGN_CENTER,0,15,UI_FIT);
    if (index<0) index=0;
    if (count>1 && index>=count) index=count-1;
    int span=r.w-2*pad;
    int cx=r.x+pad+(count>1?span*index/(count-1):0);
    rounded(p,r.x+pad-6,cy-3,span+12,6,3,0);
    rounded(p,r.x+pad-5,cy-2,span+10,4,2,15);
    int fill=cx-(r.x+pad-6);
    if (fill>0) rounded(p,r.x+pad-6,cy-3,fill,6,3,0);
    ring(p,cx,cy,kr,0);
    ring(p,cx,cy,kr-2,15);
    if (value) ui_line_px(p.c,cx,cy,kr*2-10,50,narrow?19:22,value,ALIGN_CENTER,0,15,UI_FIT);
}
void rc_weight_text(char *out,size_t size,int steps,bool english) {
    if (!steps) { snprintf(out,size,"%s",english?"Standard":"标准"); return; }
    unsigned amount=steps<0?(unsigned)(-steps):(unsigned)steps;
    unsigned whole=amount/16,fraction=(amount%16)*625;
    snprintf(out,size,"%c%u.%04u",steps<0?'-':'+',whole,fraction);
    size_t n=strlen(out);
    while (n && out[n-1]=='0') out[--n]=0;
    if (n && out[n-1]=='.') out[--n]=0;
}
static void turn_card(painter_t p,mogo_rect_t r,int i,bool selected,const char *name,const char *info) {
    int bg=selected?14:15,b=selected?4:2;
    rounded(p,r.x,r.y,r.w,r.h,20,selected?0:8);
    rounded(p,r.x+b,r.y+b,r.w-2*b,r.h-2*b,20-b,bg);
    int x=60,y=r.y+15;
    rounded(p,x,y,128,136,10,6);
    rounded(p,x+2,y+2,124,132,8,15);
    if (!i) {
        box(p,x+64,y,1,136,6);
        icon(p,0,x+32,y+68,15); icon(p,1,x+96,y+68,15);
    } else if (i==1) {
        box(p,x,y+45,128,1,6);
        icon(p,4,x+64,y+23,15); icon(p,5,x+64,y+91,15);
    } else if (i==2) {
        for (int k=1;k<3;k++) {
            box(p,x+k*128/3,y,1,136,6);
            box(p,x,y+45*k,128,1,6);
        }
        rounded(p,x+45,y+46,38,44,6,0);
        box(p,x+54,y+67,20,2,15); box(p,x+63,y+58,2,20,15);
        icon(p,1,610,r.y+116,bg);
    } else {
        ring(p,x+64,y+68,5,6);
        icon(p,0,x+28,y+68,15); icon(p,1,x+100,y+68,15);
        icon(p,4,x+64,y+28,15); icon(p,5,x+64,y+108,15);
    }
    line(p,216,r.y+49,340,30,name,bg);
    line(p,216,r.y+110,368,22,info,bg);
    ring(p,610,r.y+52,12,0); ring(p,610,r.y+52,10,bg);
    if (selected) ring(p,610,r.y+52,7,0);
}
/* glyph_icon: -1 = chevron, -2 = rotate, -3 = lock, >=0 = switch (0=off, 1=on, 2=locked off, 3=locked on) */
static void card(painter_t p,mogo_rect_t r,const char *title,const char *info,int toggle) {
    int cy=r.y+r.h/2;
    line(p,56,cy-24,490,27,title,15);
    line(p,56,cy+24,470,toggle>=0?21:23,info,15);
    if (toggle>=0) rc_switch(p,558,cy,(toggle&1)!=0,(toggle&2)!=0);
    else if (toggle==-2) rc_rotate_icon(p,610,cy,0,15);
    else if (toggle==-3) rc_lock_icon(p,610,cy,3,15);
    else icon(p,1,610,cy,15);
    box(p,56,r.y+r.h-1,572,1,10);
}
#define T(zh,en) (v->english?(en):(zh))
static const char *action_name(unsigned a,const rc_view_t *v) {
    const char *names[]={T("上一页","Previous"),T("下一页","Next"),T("上一章","Prev chapter"),
        T("下一章","Next chapter"),T("返回","Back"),T("返回主页","Home"),
        T("阅读工具栏","Tools"),T("手动全刷","Refresh"),T("前光开关","Frontlight"),T("触摸开关","Touch lock"),T("截屏","Screenshot"),T("夜间模式","Night mode"),
        "听书",T("不操作","None")};
    for (unsigned i=0;i<sizeof actions;i++) if (a==actions[i]) return names[i];
    return "-";
}
void rc_input_draw(painter_t p,const rc_state_t *s,const rc_view_t *v) {
    rc_panel_t panel=s->panel;
    int y=top(panel);
    rounded(p,0,y,684,1216-y+28,28,5);
    rounded(p,2,y+2,680,1216-y+26,26,15);
    rounded(p,292,y+14,100,7,3,4);
    rc_back_icon(p,y);
    const char *gesture[]={T("单击","Press"),T("双击","Double"),T("长按","Hold")};
    const char *keys[]={T("上音量键","Volume up"),T("下音量键","Volume down")};
    const char *title=panel==RC_AUTO?T("自动翻页","Auto turn"):panel==RC_TURN?T("翻页方式","Page turns"):
        panel==RC_KEYS?T("按键控制","Side keys"):panel==RC_BIND?T("选择动作","Choose action"):T("更多","More");
    const rc_input_t *input=&s->input;
    char value[64];
    unsigned slot=s->binding/3;
    if (panel==RC_BIND) {
        unsigned g=s->binding%3==RC_HOLD?RC_HOLD:RC_SINGLE;
        snprintf(value,sizeof value,"%s · %s",keys[slot],gesture[g]);
        title=value;
    }
    label(p,342,y+59,464,title,0);
    const char *modes[]={T("左右翻页","Left / right"),T("上下翻页","Up / down"),
        T("九宫格翻页","Tap grid"),T("滑动翻页","Swipe only")};
    if (panel==RC_AUTO) {
        card(p,item(panel,0),title,T("退出阅读或锁屏自动停止","Stops on exit or lock"),s->timer.active);
        line(p,56,910,400,24,T("翻页间隔","Interval"),15);
        for (unsigned i=0;i<5;i++) {
            snprintf(value,sizeof value,T("%u秒","%us"),rc_interval(i));
            auto_pill(p,item(panel,i+1),value,input->seconds==rc_interval(i));
        }
        line(p,56,1084,572,21,T("手动翻页重新计时，末页自动停止","Resets on turn. Stops at end."),15);
    } else if (panel==RC_TURN) {
        const char *info[]={T("左右各半，轻点翻页","Tap left or right half"),T("上 1/3，下 2/3","Top third / lower two thirds"),
            T("九个区域，自定义动作","Customize nine actions"),T("仅滑动，四向翻页","Swipe in four directions")};
        for (int i=0;i<4;i++) turn_card(p,item(panel,i),i,s->prefs.mode==i,modes[i],info[i]);
    } else if (panel==RC_KEYS) {
        for (unsigned i=0;i<2;i++) {
            mogo_rect_t r=item(panel,i);
            rounded(p,r.x,r.y,r.w,r.h,16,i==slot?0:10);
            if (i!=slot) rounded(p,r.x+2,r.y+2,r.w-4,r.h-4,14,15);
            icon(p,4+i,r.x+r.w/2,r.y+33,i==slot?0:15);
            label(p,r.x+r.w/2,r.y+76,224,keys[i],i==slot?15:0);
        }
        line(p,42,580,368,23,T("按键动作","Key actions"),15);
        label(p,578,580,140,keys[slot],0);
        box(p,36,612,612,2,3);
        static const uint8_t slots[]={RC_SINGLE,RC_HOLD};
        for (int i=0;i<2;i++) {
            unsigned g=slots[i];
            mogo_rect_t r=item(panel,i+2);
            int cy=r.y+44;
            if (g==RC_HOLD) rounded(p,52,cy-3,29,6,3,0);
            else ring(p,66,cy,4,0);
            line(p,100,cy,178,28,gesture[g],15);
            label(p,448,cy,302,action_name(input->keys[slot][g],v),0);
            icon(p,1,625,cy,15);
            box(p,36,r.y+87,612,1,11);
        }
    } else if (panel==RC_BIND) {
        unsigned a=input->keys[slot][s->binding%3];
        for (unsigned i=0;i<sizeof actions;i++) {
            mogo_rect_t r=item(panel,i);
            int cy=r.y+r.h/2;
            bool selected=a==actions[i];
            if (selected || i<4 || actions[i]==RC_NONE) {
                rounded(p,r.x,r.y,r.w,r.h,10,selected?0:12);
                rounded(p,r.x+2,r.y+2,r.w-4,r.h-4,8,15);
            } else box(p,r.x,r.y+r.h-1,r.w,1,12);
            if (selected) {
                ring(p,r.x+r.w-24,cy,14,0);
                icon(p,6,r.x+r.w-24,cy,0);
            }
            if (i<4) icon(p,i,r.x+29,cy,15);
            int inset=i<4?56:16;
            line(p,r.x+inset,cy,r.w-inset-46,26,action_name(actions[i],v),15);
        }
        label(p,342,1186,606,T("从底部上滑可随时打开阅读工具栏","Swipe up for tools"),0);
    } else {
        const char *tabs[]={T("操作","Controls"),T("页面","Page"),T("刷新","Refresh")};
        unsigned selected=panel==RC_SETTINGS?0:panel==RC_PAGE_SETTINGS?1:2;
        for (unsigned i=0;i<3;i++) pill(p,item(panel,i),tabs[i],selected==i);
        if (!selected) {
            card(p,item(panel,3),T("翻页方式","Page turns"),modes[s->prefs.mode],-1);
            card(p,item(panel,4),T("按键控制","Side keys"),T("短按与长按动作","Press and hold"),-1);
            card(p,item(panel,5),T("关闭触摸","Disable touch"),T("先在按键控制绑定触摸开关","Bind Touch lock first"),input->locked);
            snprintf(value,sizeof value,s->timer.active?T("开启 · 每 %u 秒","On · every %us"):T("关闭 · %u 秒","Off · %us"),input->seconds);
            card(p,item(panel,6),T("自动翻页","Auto turn"),value,-1);
            card(p,item(panel,7),"听书",v->tts_busy?"正在朗读":"小米 MiMo",-1);
        } else if (selected==1) {
            card(p,item(panel,3),T("状态栏","Status bar"),T("阅读时显示时间与电量","Clock and battery"),v->status);
            card(p,item(panel,4),T("页眉页脚","Header and footer"),T("显示内容、栏高与进度条","Slots, heights, progress"),-1);
            bool vert=v->format && v->format->title_size && v->format->vertical;
            card(p,item(panel,5),T("竖排文字","Vertical text"),T("从右到左排列正文","Right-to-left columns"),vert);
            const char *styles[]={T("纯白","White"),T("方格","Grid"),T("点阵","Dots")};
            const char *paper=v->bg.active_name && *v->bg.active_name?v->bg.active_name:styles[v->paper<3?v->paper:0];
            card(p,item(panel,6),T("阅读背景","Reading background"),
                 v->dark?T("夜间模式下暂停显示背景","Paused in night mode"):paper,v->dark?-3:-1);
            card(p,item(panel,7),T("夜间模式","Night mode"),T("反转明暗，隐藏背景与插图","Invert colors and hide images"),v->dark);
        } else {
            if (v->refresh_count) snprintf(value,sizeof value,T("每 %u 页","Every %u pages"),v->refresh_count);
            else snprintf(value,sizeof value,"%s",T("不强制","Off"));
            card(p,item(panel,3),T("自动全刷","Full refresh"),value,-2);
            bool ripple=!v->dark && v->format && v->format->turn_effect;
            card(p,item(panel,4),T("翻页效果","Turn effect"),
                 ripple?T("水波纹","Ripple"):T("普通","Normal"),v->dark?-3:-2);
        }
    }
}
