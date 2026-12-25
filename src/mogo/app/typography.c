// SPDX-License-Identifier: GPL-3.0-only
#include "typography.h"
#include "reader_input.h"
#include "dashboard.h"
#include <stdio.h>

#define T(zh,en) (english?(en):(zh))
#include "typography_layout.h"
/* The X7P reader already has glyph coverage. Only fill untouched paper so
 * moving a line up never erases descenders or antialiased edge samples. */
static void guide_span(mogo_canvas_t *c,mogo_body_t body,const reader_format_t *f,int first,int last,int y,bool dark) {
    bool dots=f->line==2;
    int left=f->font_px?(int)f->margin_left:reader_margin(f->margin);
    int right=MOGO_WIDTH-(f->font_px?(int)f->margin_right:reader_margin(f->margin));
    if (right<=left+16) { left=18; right=MOGO_WIDTH-18; }
    int start=f->follow && first>left?first:left;
    int end=f->follow && last<right?last:right;
    if (start>=end) return;
    book_guide_field_t size=dots?BOOK_GUIDE_DOT_SIZE:BOOK_GUIDE_DASH_LENGTH;
    book_guide_field_t density=dots?BOOK_GUIDE_DOT_DENSITY:BOOK_GUIDE_DASH_DENSITY;
    int mark=f->line==3?end-start:book_guide_value(size,f->guide.level[size]);
    int step=mark+book_guide_value(density,f->guide.level[density]);
    int height=dots?mark:2;
    int ink=dark?15:book_guide_value(BOOK_GUIDE_INK,f->guide.level[BOOK_GUIDE_INK])>>4;
    int origin=f->line==3?start:left+(start-left)/step*step;
    y+=f->offset;
    if (!body.bottom) body=(mogo_body_t){READER_TOP,READER_BOTTOM};
    if (y<body.top) y=body.top;
    if (y>body.bottom-height) y=body.bottom-height;
    static const uint8_t inset[7][6]={{0},{0},{0},{1,0,1},{1,0,0,1},{1,0,0,0,1},{2,1,0,0,1,2}};
    for (int pos=origin;pos<end;pos+=step) for (int row=0;row<height;row++) {
        int trim=dots?inset[mark][row]:0;
        int a=pos+trim>start?pos+trim:start;
        int b=pos+mark-trim<end?pos+mark-trim:end;
        for (int x=a;x<b;x++) if (mogo_gray(c,x,y+row)==(dark?0:15)) mogo_pixel(c,x,y+row,ink);
    }
}
void reading_guides(mogo_canvas_t *c,const mogo_page_map_t *map,const reader_format_t *f,bool dark) {
    if (!f->line) return;
    for (size_t i=0;i<map->count;) {
        const book_layout_glyph_t *line=map->cells+i;
        int first=MOGO_WIDTH,last=0;
        while (i<map->count && map->cells[i].y==line->y) {
            const book_layout_glyph_t *g=map->cells+i++;
            uint32_t cp;
            if (!book_txt_utf8_one((const unsigned char *)map->utf8+g->start,g->length,&cp) ||
                cp<=32 || cp==0xa0 || cp==0x3000) continue;
            if (g->x<first) first=g->x;
            if (g->x+g->width>last) last=g->x+g->width;
        }
        if (first<last) guide_span(c,map->body,f,first,last,line->y+line->height-4,dark);
    }
}

static void caption(painter_t p,int cx,int cy,int w,int px,const char *s,int ink,int paper) {
    ui_line(p.c,cx,cy,w,40,px,s,ALIGN_CENTER,ink,paper);
}
static void tile(painter_t p,mogo_rect_t r,bool active,const char *s) {
    int n=active?4:2;
    rounded(p,r.x,r.y,r.w,r.h,16,active?0:8);
    rounded(p,r.x+n,r.y+n,r.w-2*n,r.h-2*n,16-n,15);
    if (s) caption(p,r.x+r.w/2,r.y+r.h/2,r.w-12,22,s,0,15);
}
static void dot(painter_t p,int cx,int cy,int radius,int gray) {
    for (int y=-radius;y<=radius;y++) for (int x=-radius;x<=radius;x++)
        if (x*x+y*y<=radius*radius) mogo_pixel(p.c,cx+x,cy+y,gray);
}
static void sample(painter_t p,mogo_rect_t r,book_guide_field_t k,int i,bool active) {
    mogo_rect_t box_r={r.x,r.y+10,r.w,r.h-20};
    int cx=box_r.x+box_r.w/2,cy=box_r.y+box_r.h/2,value=book_guide_value(k,i);
    if (k==BOOK_GUIDE_INK) {
        if (active) {
            rounded(p,box_r.x,box_r.y,box_r.w,box_r.h,13,0);
            rounded(p,box_r.x+2,box_r.y+2,box_r.w-4,box_r.h-4,11,15);
        }
        rounded(p,box_r.x+7,box_r.y+7,box_r.w-14,box_r.h-14,8,value>>4);
        if (active) {
            int chk=value>=144?0:15;
            for (int j=0;j<5;j++) box(p,cx-5+j,cy+j-1,2,2,chk);
            for (int j=0;j<8;j++) box(p,cx-1+j,cy+3-j,2,2,chk);
        }
        return;
    }
    int ink=active?15:0;
    rounded(p,box_r.x,box_r.y,box_r.w,box_r.h,13,0);
    if (!active) rounded(p,box_r.x+2,box_r.y+2,box_r.w-4,box_r.h-4,11,15);
    if (k==BOOK_GUIDE_DASH_LENGTH) box(p,cx-value,cy-2,value*2,4,ink);
    else if (k==BOOK_GUIDE_DOT_SIZE) dot(p,cx,cy,value,ink);
    else for (int j=0;j<i+2;j++) {
        int x=cx-28+j*56/(i+1);
        if (k==BOOK_GUIDE_DOT_DENSITY) dot(p,x,cy,2,ink);
        else box(p,x-4,cy-2,8,4,ink);
    }
}
static void guide_draw(painter_t p,const reader_format_t *f,bool dark,bool english) {
    const char *names[]={T("无","None"),T("虚线","Dash"),T("点线","Dots"),T("实线","Solid")};
    for (int i=0;i<4;i++) {
        mogo_rect_t r=line_card(f->line,i);
        bool active=f->line==i;
        int n=active?4:2;
        rounded(p,r.x,r.y,r.w,r.h,20,0);
        rounded(p,r.x+n,r.y+n,r.w-2*n,r.h-2*n,20-n,15);
        if (active) rc_check_badge(p,r.x+r.w-21,r.y+25);
        caption(p,r.x+60,r.y+34,98,26,names[i],0,15);
        if (!i) caption(p,r.x+72,r.y+79,128,19,T("不显示","Off"),5,15);
        if (i==1) for (int j=0;j<5;j++) box(p,r.x+25+j*20,r.y+78,12,3,0);
        if (i==2) for (int j=0;j<8;j++) dot(p,r.x+26+j*13,r.y+79,2,0);
        if (i==3) box(p,r.x+25,r.y+78,94,3,0);
    }
    if (!f->line) return;
    const char *labels[]={T("线条深浅","Ink"),T("短横长度","Length"),T("虚线密度","Dash density"),
                          T("圆点大小","Dot size"),T("点线密度","Dot density")};
    const char *tones[]={T("很浅","Pale"),T("浅灰","Light"),T("中灰","Medium"),T("深灰","Dark"),T("纯黑","Black")};
    const char *density[]={T("很疏","Sparse"),T("较疏","Loose"),T("适中","Medium"),T("较密","Close"),T("很密","Dense")};
    for (int row=f->line==3?2:0;row<3;row++) {
        book_guide_field_t k=field(f->line,row);
        int y=level_card(row,0).y,i=f->guide.level[k];
        char px[20];
        snprintf(px,sizeof(px),"%u px",book_guide_value(k,i));
        ui_line(p.c,36,y+25,156,44,english?22:26,labels[k],ALIGN_LEFT,0,15);
        if (k==BOOK_GUIDE_INK && dark) {
            ui_line(p.c,36,y+66,156,36,21,T("夜间纯白","White at night"),ALIGN_LEFT,5,15);
            rc_lock_icon(p,606,y+44,0,15);
            continue;
        }
        const char *value=k==BOOK_GUIDE_INK?tones[i]:k==BOOK_GUIDE_DASH_LENGTH || k==BOOK_GUIDE_DOT_SIZE?px:density[i];
        ui_line(p.c,36,y+66,156,36,21,value,ALIGN_LEFT,5,15);
        for (int j=0;j<5;j++) sample(p,level_card(row,j),k,j,j==i);
    }
    box(p,36,978,612,1,10);
    ui_line(p.c,36,1010,480,46,27,T("跟随正文","Follow text"),ALIGN_LEFT,0,15);
    ui_line(p.c,36,1054,480,42,20,f->follow?T("仅显示在文字下方","Only under text"):T("沿正文区域铺满整行","Full line width"),ALIGN_LEFT,5,15);
    rc_switch(p,573,1032,f->follow!=0,false);
    box(p,36,1085,612,1,10);
    ui_line(p.c,36,1125,156,44,24,T("上下位置","Offset"),ALIGN_LEFT,0,15);
    char offset[18];
    snprintf(offset,sizeof(offset),"%+d px",f->offset);
    ui_line(p.c,36,1166,156,36,21,f->offset?offset:T("居中","Center"),ALIGN_LEFT,5,15);
    const char *m[]={T("上移 2px","Up 2 px"),T("恢复居中","Center"),T("下移 2px","Down 2 px")};
    for (int i=0;i<3;i++) {
        mogo_rect_t r=moves[i];
        rounded(p,r.x,r.y,r.w,r.h,16,0);
        rounded(p,r.x+2,r.y+2,r.w-4,r.h-4,14,14);
        caption(p,r.x+r.w/2,r.y+r.h/2,r.w-16,22,m[i],0,14);
    }
}

static void name_for(const preset_slot_t *slot,unsigned i,char *name,size_t size,bool english) {
    if (*slot->name) snprintf(name,size,"%s",slot->name);
    else snprintf(name,size,T("预设 %u","Preset %u"),i+1);
}
static void miniature(painter_t p,mogo_rect_t r,const reader_format_t *f) {
    int left=r.x+20,y=r.y+18;
    int mx=f->font_px?4+f->margin_left/16:6+f->margin*2;
    int step=f->font_px?(8+(f->line_pct-100)/25+(f->font_px-18)/24):(10+2*f->spacing+f->size);
    int thick=f->font_px?(2+(f->font_px-18)/28):(2+f->size);
    rounded(p,left,y,62,86,10,8);
    rounded(p,left+2,y+2,58,82,8,15);
    if (f->bars.visible[0]) box(p,left+6,y+6,50,2,10);
    for (int row=y+13;row<y+74;row+=step) {
        int width=62-2*mx;
        if (width<12) width=12;
        int ind=(row==y+13 && f->indent)?(int)f->indent*4:0;
        if (ind>width/2) ind=width/2;
        box(p,left+mx+ind,row,width-ind,thick,1);
        if (f->line) for (int k=0;k<width;k++) {
            if (f->line==3 || (f->line==1?k%8<5:k%4==0))
                mogo_pixel(p.c,left+mx+k,row+thick+3,6);
        }
    }
    if (f->bars.visible[1] || f->bars.progress) box(p,left+6,y+78,50,2,10);
}
static void scrim(mogo_canvas_t *c,int top_y) {
    /* 12.5% dot-dithered acrylic scrim over the sheet behind action/confirm modals. */
    for (int y=top_y;y<MOGO_HEIGHT;y++) {
        if ((y&3)!=0) continue;
        int x0=(y&4)?2:0;
        for (int x=x0;x<MOGO_WIDTH;x+=4) mogo_pixel(c,x,y,6);
    }
}
static void preset_summary(const reader_format_t *f,char *line1,size_t n1,char *line2,size_t n2,bool english) {
    const char *styles[]={T("无阅读线","No guide"),T("虚线","Dash"),T("点线","Dots"),T("实线","Solid")};
    unsigned px=f->font_px?f->font_px:reader_legacy_px(f->size);
    unsigned lp=f->font_px?f->line_pct:(f->spacing==0?120:f->spacing==2?150:130);
    unsigned ml=f->font_px?f->margin_left:(unsigned)reader_margin(f->margin);
    snprintf(line1,n1,T("字号 %u px · 行距 %u%%","Size %u px · Line %u%%"),px,lp);
    snprintf(line2,n2,T("边距 %u · %s","Margin %u · %s"),ml,styles[f->line&3]);
}
static void slots_draw(painter_t p,const typography_t *t,bool english) {
    if (!t->store.loaded) {
        rounded(p,52,556,580,380,22,9);
        rounded(p,54,558,576,376,20,15);
        label(p,342,686,520,T("请先插入 TF 卡或重试读取","Insert TF card or retry"),0);
        tile(p,(mogo_rect_t){222,750,240,78},false,T("重试读取","Retry"));
        return;
    }
    for (int i=0;i<PRESET_SLOTS;i++) {
        const preset_slot_t *slot=t->store.slots+i;
        mogo_rect_t r=slot_card(i);
        if (!slot->used) {
            rounded(p,r.x,r.y,r.w,r.h,20,14);
            for (int k=16;k<r.w-16;k+=20) {
                box(p,r.x+k,r.y,12,2,8);
                box(p,r.x+k,r.y+r.h-2,12,2,8);
            }
            for (int k=16;k<r.h-16;k+=18) {
                box(p,r.x,r.y+k,2,10,8);
                box(p,r.x+r.w-2,r.y+k,2,10,8);
            }
            /* Dashed mini-page icon with '+'. */
            rounded(p,r.x+20,r.y+18,62,86,10,9);
            rounded(p,r.x+22,r.y+20,58,82,8,15);
            box(p,r.x+42,r.y+60,18,2,4); box(p,r.x+50,r.y+52,2,18,4);
            char empty_name[32];
            snprintf(empty_name,sizeof empty_name,T("预设 %d","Preset %d"),i+1);
            ui_line(p.c,r.x+100,r.y+42,240,40,26,empty_name,ALIGN_LEFT,0,14);
            rounded(p,r.x+506,r.y+24,86,34,17,12);
            caption(p,r.x+549,r.y+41,80,18,T("空槽位","Empty"),3,12);
            ui_line(p.c,r.x+100,r.y+82,420,34,21,T("点击保存当前排版","Tap to save current layout"),ALIGN_LEFT,5,14);
            continue;
        }
        const reader_format_t *f=&slot->format;
        bool active=!memcmp(f,&t->current,sizeof(*f)) &&
            (!slot->face.present || (slot->face.weight==t->face.weight && !strcmp(slot->face.path,t->face.path)));
        int n=active?4:2;
        rounded(p,r.x,r.y,r.w,r.h,20,active?0:8);
        rounded(p,r.x+n,r.y+n,r.w-2*n,r.h-2*n,20-n,15);
        miniature(p,r,f);
        char buf[100],sub1[64],sub2[64];
        name_for(slot,i,buf,sizeof(buf),english);
        ui_line(p.c,r.x+100,r.y+34,340,40,26,buf,ALIGN_LEFT,0,15);
        if (active) {
            rounded(p,458,r.y+19,74,30,15,0);
            caption(p,495,r.y+34,68,18,T("当前","Active"),15,0);
        }
        preset_summary(f,sub1,sizeof sub1,sub2,sizeof sub2,english);
        ui_line(p.c,r.x+100,r.y+71,448,30,19,sub1,ALIGN_LEFT,4,15);
        ui_line(p.c,r.x+100,r.y+98,448,28,18,sub2,ALIGN_LEFT,5,15);
        mogo_rect_t mr=more(i);
        rounded(p,mr.x,mr.y,mr.w,mr.h,14,14);
        for (int j=-1;j<=1;j++) dot(p,mr.x+mr.w/2+j*12,mr.y+mr.h/2,3,0);
    }
    ui_line(p.c,342,1184,612,34,19,T("点选预设立即应用 · 点 ··· 可替换、重命名或删除","Tap preset to apply · Tap ··· for options"),ALIGN_CENTER,5,15);
    if (t->panel==TYPE_SLOTS) return;
    scrim(p.c,380);
    if (t->panel==TYPE_ACTIONS) {
        rounded(p,76,512,532,466,24,0);
        rounded(p,78,514,528,462,22,15);
        char title[PRESET_NAME];
        name_for(t->store.slots+t->slot,t->slot,title,sizeof(title),english);
        caption(p,342,568,460,30,title,0,15);
        const char *commands[]={T("用当前配置替换","Replace with current"),T("重命名预设","Rename preset"),T("删除此预设","Delete preset")};
        for (int j=0;j<3;j++) tile(p,action(j),false,commands[j]);
        rounded(p,104,892,476,62,16,14);
        caption(p,342,923,440,24,T("取消","Cancel"),0,14);
        return;
    }
    rounded(p,64,580,556,326,24,0);
    rounded(p,66,582,552,322,22,15);
    caption(p,342,671,505,30,t->panel==TYPE_DELETE?T("删除此排版预设？","Delete this preset?"):
            T("用当前配置替换？","Replace this preset?"),0,15);
    caption(p,342,741,502,22,T("仅修改这张 TF 卡上的预设","Changes presets on this TF card only"),5,15);
    tile(p,confirm(false),false,T("取消","Cancel"));
    mogo_rect_t yes=confirm(true);
    rounded(p,yes.x,yes.y,yes.w,yes.h,16,0);
    caption(p,yes.x+yes.w/2,yes.y+yes.h/2,yes.w-16,24,t->panel==TYPE_DELETE?T("确认删除","Delete"):T("确认替换","Replace"),15,0);
}
void typography_draw(painter_t p,const typography_t *t,bool dark,bool english) {
    if (t->panel==TYPE_NAME) {
        box(p,0,0,684,1216,15);
        rc_back_icon(p,51);
        ui_line(p.c,342,108,350,48,32,T("重命名预设","Rename preset"),ALIGN_CENTER,0,15);
        rounded(p,544,76,104,64,16,0);
        caption(p,596,108,96,24,T("保存","Save"),15,0);
        /* Mini preview card matching E4P rename header. */
        if (t->slot<PRESET_SLOTS && t->store.slots[t->slot].used) {
            mogo_rect_t pr={36,174,612,128};
            rounded(p,pr.x,pr.y,pr.w,pr.h,20,14);
            miniature(p,pr,&t->store.slots[t->slot].format);
            char nm[PRESET_NAME],sub1[64],sub2[64];
            name_for(t->store.slots+t->slot,t->slot,nm,sizeof nm,english);
            preset_summary(&t->store.slots[t->slot].format,sub1,sizeof sub1,sub2,sizeof sub2,english);
            ui_line(p.c,pr.x+100,pr.y+38,480,38,26,nm,ALIGN_LEFT,0,14);
            ui_line(p.c,pr.x+100,pr.y+76,480,30,19,sub1,ALIGN_LEFT,4,14);
            ui_line(p.c,pr.x+100,pr.y+102,480,28,18,sub2,ALIGN_LEFT,5,14);
        }
        ui_line(p.c,40,359,360,40,24,T("预设名称","Preset name"),ALIGN_LEFT,0,15);
        tile(p,(mogo_rect_t){536,336,112,46},false,T("清空","Clear"));
        tile(p,(mogo_rect_t){36,394,612,86},false,NULL);
        const char *s=t->draft;
        int px=ui_px(26);
        while (*s && ui_fixed_run(NULL,0,0,px,s,0,15,false)>568) s+=ui_text_edit_next(s,0);
        int x=54+ui_line_px(p.c,54,437,568,74,px,s,ALIGN_LEFT,0,15,UI_FIT);
        box(p,x+2,416,2,40,0);
        if (t->error) caption(p,342,514,606,22,T("请确认拼音和 TF 卡状态","Check composition and TF card"),0,15);
        else caption(p,342,514,606,20,T("留空并保存将恢复默认名称","Leave empty to restore default name"),5,15);
        ui_keyboard_draw(&p,TYPE_KEY_TOP);
        return;
    }
    bool guide=t->panel==TYPE_GUIDE;
    int y=guide?top(t->current.line):380;
    rc_sheet(p,y,guide?T("阅读线","Reading guides"):T("排版预设","Layout presets"),true);
    if (!guide && t->store.loaded) {
        unsigned used=0;
        for (int i=0;i<PRESET_SLOTS;i++) if (t->store.slots[i].used) used++;
        char count[16];
        snprintf(count,sizeof count,"%u / %u",used,(unsigned)PRESET_SLOTS);
        rounded(p,566,y+38,84,38,19,14);
        caption(p,608,y+57,76,20,count,0,14);
    }
    if (t->error) caption(p,566,y+57,158,20,T("未保存","Save failed"),0,15);
    if (guide) guide_draw(p,&t->current,dark,english);
    else slots_draw(p,t,english);
}
