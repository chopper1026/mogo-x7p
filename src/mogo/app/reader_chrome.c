// SPDX-FileCopyrightText: 2026 mindreset
// SPDX-License-Identifier: Apache-2.0
/* E4P reader_chrome slot layout adapted to the native X7P GRAY4 canvas. */
#include "reader_chrome.h"
#include "reader_input.h"
#include "dashboard.h"
#include <stdio.h>

static const uint8_t choice[]={SLOT_TITLE,SLOT_CHAPTER,SLOT_PAGE,SLOT_CLOCK,SLOT_DATE,SLOT_PERCENT,
    SLOT_BATTERY,SLOT_ICON,SLOT_BOTH,SLOT_BLANK,SLOT_COMBINED};
static const uint8_t low[]={40,41},high[]={144,121};
enum { CHROME_ROW_PX=28, CHROME_BODY_GAP=8 };
chrome_config_t chrome_defaults(bool reset) {
    return (chrome_config_t){{SLOT_TITLE,SLOT_CLOCK,SLOT_ICON,SLOT_CHAPTER,SLOT_BLANK,SLOT_BOTH},
                              {80,57},{reset,reset},1,1};
}
bool chrome_valid(const chrome_config_t *c) {
    if (!c || c->status>1 || c->progress>1) return false;
    for (int i=0;i<6;i++) if (c->items[i]>=SLOT_COUNT) return false;
    for (int i=0;i<2;i++) if (c->visible[i]>1 || c->height[i]<low[i] || c->height[i]>high[i] ||
                               (c->height[i]-low[i])%8) return false;
    return true;
}
static int foot_space(const chrome_config_t *c) {
    return c->visible[1]?24+c->height[1]-(c->progress?0:19):(c->progress?12:0);
}
mogo_body_t chrome_body(const chrome_config_t *c) {
    return (mogo_body_t){(c->status?80:0)+(c->visible[0]?c->height[0]:9),
                         MOGO_HEIGHT-foot_space(c)-9};
}
bool chrome_needs_pages(const chrome_config_t *c,bool editing) {
    for (int i=0;i<6;i++)
        if ((editing || c->visible[i/3]) && (c->items[i]==SLOT_PAGE || c->items[i]==SLOT_BOTH)) return true;
    return false;
}
static mogo_rect_t preview(int i) { return (mogo_rect_t){58+i%3*194,i<3?163:365,180,62}; }
static mogo_rect_t option(int i) { return (mogo_rect_t){36+i%3*208,548+i/3*80,i==10?404:196,66}; }
static bool hit(mogo_rect_t r,int x,int y) {
    return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}
int chrome_hit(int x,int y) {
    if (hit((mogo_rect_t){32,25,64,64},x,y)) return CH_BACK;
    if (hit((mogo_rect_t){484,23,164,70},x,y)) return CH_DEFAULT;
    if (hit((mogo_rect_t){36,1110,612,90},x,y)) return CH_PROGRESS;
    for (int i=0;i<6;i++) if (hit(preview(i),x,y)) return CH_SELECT+i;
    for (int i=0;i<2;i++) if (hit((mogo_rect_t){36,917+i*93,612,80},x,y)) {
        if (x<216) return CH_VISIBLE+i;
        if (x>=403 && x<466) return CH_HEIGHT+i*2;
        if (x>=578 && x<641) return CH_HEIGHT+i*2+1;
    }
    for (int i=0;i<SLOT_COUNT;i++) if (hit(option(i),x,y)) return CH_SET+choice[i];
    return CH_NONE;
}
bool chrome_update(chrome_config_t *c,int a,unsigned slot) {
    if (!chrome_valid(c) || slot>=6) return false;
    if (a==CH_DEFAULT) {
        uint8_t status=c->status;
        *c=chrome_defaults(true);
        c->status=status;
    } else if (a==CH_PROGRESS) c->progress^=1;
    else if (a>=CH_VISIBLE && a<CH_HEIGHT) c->visible[a-CH_VISIBLE]^=1;
    else if (a>=CH_HEIGHT && a<CH_SELECT) {
        int i=(a-CH_HEIGHT)/2,value=c->height[i]+((a-CH_HEIGHT)%2?8:-8);
        if (value<low[i] || value>high[i]) return false;
        c->height[i]=value;
    } else if (a>=CH_SET && a<CH_NONE) c->items[slot]=a-CH_SET;
    else return false;
    return true;
}
#define L(zh,en) (d->english?(en):(zh))
static const char *name(const chrome_data_t *d,unsigned item) {
    const char *names[]={L("不显示","Blank"),L("书名","Book"),L("章节名","Chapter"),L("本章页码","Pages"),
        L("页码·全书进度","Page + %"),L("全书进度","Progress"),L("时间","Clock"),L("电量","Battery"),
        L("日期星期","Date"),L("电量图标","Icon"),L("电量百分比·电量图标","Battery % and icon")};
    return names[item];
}
typedef struct { int item,width; bool drawn; char text[96]; } chrome_slot_t;
static void compose(const chrome_data_t *d,chrome_slot_t *slot,int item) {
    slot->item=item;
    char *out=slot->text;
    size_t cap=sizeof slot->text;
    *out=0;
    lock_face_t f=d->status.face;
    switch (item) {
    case SLOT_TITLE: case SLOT_CHAPTER: {
        const char *s=item==SLOT_TITLE?d->title:d->chapter;
        if (!s) break;
        size_t n=strlen(s);
        if (n>=cap) {
            n=cap-4;
            while (n && ((unsigned char)s[n]&0xc0)==0x80) n--;
            memcpy(out,s,n);
            strcpy(out+n,"…");
        } else memcpy(out,s,n+1);
        break;
    }
    case SLOT_BOTH: case SLOT_PAGE:
        if (d->total) snprintf(out,cap,"%u/%u",d->page,d->total);
        else if (d->page) snprintf(out,cap,"%u/--",d->page);
        else strcpy(out,"--/--");
        if (item==SLOT_BOTH) {
            size_t n=strlen(out);
            snprintf(out+n,cap-n,L(" · 全书 %u%%"," · %u%%"),d->percent);
        }
        break;
    case SLOT_PERCENT: snprintf(out,cap,"%u%%",d->percent); break;
    case SLOT_CLOCK:
        if (f.valid) snprintf(out,cap,"%02d:%02d",f.hour,f.minute);
        else strcpy(out,"--:--");
        break;
    case SLOT_DATE: {
        static const char *const zh[]={"周日","周一","周二","周三","周四","周五","周六"};
        static const char *const en[]={"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
        if (f.valid && (unsigned)f.weekday<7)
            snprintf(out,cap,"%02d-%02d %s",f.month,f.day,(d->english?en:zh)[f.weekday]);
        break;
    }
    case SLOT_BATTERY: case SLOT_COMBINED:
        if (f.charge.percent<0) strcpy(out,"--%");
        else snprintf(out,cap,"%d%%",f.charge.percent);
        break;
    }
}
static int measure(const char *s,int px) { return ui_fixed_run(NULL,0,0,px,s,0,15,true); }
static int trim(char *s,int px,int max) {
    int width=measure(s,px);
    if (width<=max) return width;
    int dots=measure("…",px);
    size_t n=strlen(s);
    while (n && width+dots>max) {
        do { --n; } while (n && ((unsigned char)s[n]&0xc0)==0x80);
        s[n]=0;
        width=measure(s,px);
    }
    if (!n) return 0;
    if (n+3<96) { strcpy(s+n,"…"); width+=dots; }
    return width;
}
static void slot_draw(painter_t p,const chrome_data_t *d,const chrome_slot_t *s,int x,int y,int ink,int bg) {
    ui_fixed_run(p.c,x,y,CHROME_ROW_PX,s->text,ink,bg,true);
    if (s->item==SLOT_ICON || s->item==SLOT_COMBINED)
        status_battery_draw(p.c,x+s->width-42,y,d->status.face.charge,ink,bg);
}
static void row(painter_t p,const chrome_data_t *d,const uint8_t *items,int y) {
    chrome_slot_t slots[3]={0};
    for (int i=0;i<3;i++) {
        chrome_slot_t *s=slots+i;
        compose(d,s,items[i]);
        s->width=trim(s->text,CHROME_ROW_PX,612)+(s->item==SLOT_ICON?42:s->item==SLOT_COMBINED?53:0);
        s->drawn=s->width>0;
    }
    const int left_x=36,right_x=648,center_x=342,CHROME_SLOT_GAP=24;
    for (int pass = 0; pass < 6; ++pass) {
        const int start[3] = {left_x, center_x - slots[1].width / 2, right_x - slots[2].width};
        const int end[3] = {left_x + slots[0].width, start[1] + slots[1].width, right_x};
        int previous = -1, a = -1, b = -1;
        for (int i = 0; i < 3; ++i) {
            if (!slots[i].drawn) continue;
            if (previous >= 0 && end[previous] + CHROME_SLOT_GAP > start[i]) {
                a = previous; b = i;
                break;
            }
            previous = i;
        }
        if (a < 0) break;
        int victim = -1, widest = 0;
        for (int i = a; i <= b; i += b - a) {
            if (slots[i].item != SLOT_TITLE &&
                slots[i].item != SLOT_CHAPTER) continue;
            if (slots[i].width > widest) {
                widest = slots[i].width;
                victim = i;
            }
        }
        if (victim < 0) {
            const int hidden = a == 1 || b == 1 ? 1 : 2;
            slots[hidden].drawn = false;
            slots[hidden].width = 0;
            continue;
        }
        int quota;
        if (victim == 0)
            quota = start[b] - CHROME_SLOT_GAP - left_x;
        else if (victim == 2)
            quota = right_x - end[a] - CHROME_SLOT_GAP;
        else {
            // 中格锚定在中心：可用宽度是两侧较窄一侧的两倍。
            // The center slot anchors mid-row: its room is twice the narrower side.
            const int lo = slots[0].drawn ? end[0] + CHROME_SLOT_GAP : left_x;
            const int hi = slots[2].drawn ? start[2] - CHROME_SLOT_GAP : right_x;
            const int left_room = center_x - lo, right_room = hi - center_x;
            quota = 2 * (left_room < right_room ? left_room : right_room);
        }
        slots[victim].width=trim(slots[victim].text,CHROME_ROW_PX,quota);
        slots[victim].drawn = slots[victim].width > 0;
    }
    int edge=left_x;
    for (int i=0;i<3;i++) {
        chrome_slot_t *s=slots+i;
        if (!s->drawn) continue;
        int x=i==0?left_x:i==1?center_x-s->width/2:right_x-s->width;
        if (x<edge || x+s->width>right_x) continue;
        slot_draw(p,d,s,x,y,d->dark?15:0,d->dark?0:15);
        edge=x+s->width+CHROME_SLOT_GAP;
    }
}
static void progress(painter_t p,int x,int y,int width,int thick,unsigned percent,int ink) {
    rounded(p,x,y,width,thick,thick/2,ink?4:11);
    int filled=width*(int)percent/100;
    if (filled) rounded(p,x,y,filled,thick,filled<thick?0:thick/2,ink);
}
void chrome_draw_header(painter_t p,const chrome_config_t *c,const chrome_data_t *d) {
    if (c->status) status_bar_draw(p.c,d->status,d->dark);
    if (c->visible[0]) row(p,d,c->items,chrome_body(c).top-CHROME_BODY_GAP-CHROME_ROW_PX/2);
}
void chrome_draw_footer(painter_t p,const chrome_config_t *c,const chrome_data_t *d) {
    int ink=d->dark?15:0;
    if (c->visible[1]) {
        int top=chrome_body(c).bottom+CHROME_BODY_GAP;
        row(p,d,c->items+3,top+CHROME_ROW_PX/2);
        if (c->progress) progress(p,36,top+CHROME_ROW_PX+8,612,6,d->percent,ink);
    } else if (c->progress) {
        progress(p,36,MOGO_HEIGHT-foot_space(c)+3,612,3,d->percent,ink);
    }
}
static void caption(painter_t p,int cx,int cy,int w,int px,const char *value,int ink,int bg) {
    ui_line(p.c,cx,cy,w,46,px,value,ALIGN_CENTER,ink,bg);
}
static void toggle(painter_t p,int x,int y,bool on) {
    rounded(p,x,y-19,69,39,19,on?3:12);
    rounded(p,x+(on?32:4),y-16,33,33,16,0);
    rounded(p,x+(on?34:6),y-14,29,29,14,15);
}
void chrome_editor(painter_t p,const chrome_config_t *c,const chrome_data_t *d,unsigned slot) {
    if (slot>5) return;
    box(p,0,0,684,1216,15);
    rc_back_icon(p,0);
    caption(p,342,58,272,36,L("页眉页脚","Page bars"),0,15);
    caption(p,566,58,164,30,L("恢复默认","Reset"),0,15);
    box(p,36,113,612,1,6);
    rounded(p,36,145,612,301,17,5);
    rounded(p,38,147,608,297,15,15);
    for (unsigned i=0;i<6;i++) {
        mogo_rect_t r=preview(i);
        bool visible=c->visible[i/3];
        int cx=r.x+90,cy=r.y+31,ink=i==slot?15:0,bg=i==slot?0:visible?14:15;
        rounded(p,r.x,r.y,r.w,r.h,11,i==slot || visible?bg:10);
        if (!visible && i!=slot) rounded(p,r.x+2,r.y+2,r.w-4,r.h-4,9,15);
        int item=c->items[i];
        if (!visible) caption(p,cx,cy,166,item==SLOT_COMBINED?17:item==SLOT_BOTH?23:25,name(d,item),ink,bg);
        else {
            chrome_slot_t s={0};
            compose(d,&s,item);
            if (item==SLOT_BOTH) {
                compose(d,&s,SLOT_PAGE);
                size_t n=strlen(s.text);
                snprintf(s.text+n,sizeof s.text-n," · %u%%",d->percent);
            }
            bool icon=item==SLOT_ICON || item==SLOT_COMBINED;
            if (icon) status_battery_draw(p.c,cx+(item==SLOT_ICON?-20:19),cy,d->status.face.charge,ink,bg);
            if (item!=SLOT_ICON) ui_line_px(p.c,cx-(icon?35:0),cy,icon?92:166,48,item==SLOT_BOTH?22:26,
                *s.text?s.text:item==SLOT_BLANK?"+":"--",ALIGN_CENTER,ink,bg,UI_READER|UI_VALUE);
        }
    }
    ui_line_px(p.c,342,273,568,38,28,L("雨停时，山谷还笼在薄雾里。我推开木窗，","The rain stopped. I opened the window."),ALIGN_CENTER,0,15,UI_READER);
    ui_line_px(p.c,342,314,568,38,28,L("看见溪水绕过老桥，顺着石阶下的小路……","A stream wound past the old bridge."),ALIGN_CENTER,0,15,UI_READER);
    if (c->progress) progress(p,59,435,566,c->visible[1]?6:3,d->percent,0);
    const char *titles[]={L("页眉左侧内容","Header left"),L("页眉中间内容","Header center"),L("页眉右侧内容","Header right"),
        L("页脚左侧内容","Footer left"),L("页脚中间内容","Footer center"),L("页脚右侧内容","Footer right")};
    ui_line(p.c,38,504,294,58,32,titles[slot],ALIGN_LEFT,0,15);
    caption(p,495,504,302,23,c->visible[slot/3]?L("点预览中的位置切换","Tap a slot to edit"):
        L("此栏已隐藏，仍可编辑","Hidden, still editable"),0,15);
    for (int i=0;i<SLOT_COUNT;i++) {
        mogo_rect_t r=option(i);
        int b=choice[i]==c->items[slot]?4:1,bg=b==4?14:15;
        rounded(p,r.x,r.y,r.w,r.h,14,b==4?0:7);
        rounded(p,r.x+b,r.y+b,r.w-2*b,r.h-2*b,14-b,bg);
        caption(p,r.x+r.w/2,r.y+r.h/2,r.w-12,choice[i]==SLOT_BOTH?25:28,name(d,choice[i]),0,bg);
    }
    box(p,36,897,612,1,6);
    for (int i=0;i<2;i++) {
        int y=957+i*93;
        ui_line(p.c,48,y,80,60,32,i?L("页脚","Foot"):L("页眉","Head"),ALIGN_LEFT,0,15);
        toggle(p,135,y,c->visible[i]);
        caption(p,289,y,110,28,L("栏高","Height"),0,15);
        rounded(p,403,y-29,238,58,16,7);
        rounded(p,405,y-27,234,54,14,15);
        char value[16];
        snprintf(value,sizeof value,"%u px",c->height[i]);
        caption(p,522,y,104,28,value,0,15);
        box(p,465,y-14,1,28,11); box(p,578,y-14,1,28,11);
        box(p,424,y-1,21,3,c->height[i]==low[i]?10:0);
        int gray=c->height[i]==high[i]?10:0;
        box(p,599,y-1,21,3,gray); box(p,608,y-10,3,21,gray);
    }
    box(p,36,1103,612,1,7);
    ui_line(p.c,48,1155,492,78,34,L("页脚进度条","Progress bar"),ALIGN_LEFT,0,15);
    toggle(p,569,1155,c->progress);
}
