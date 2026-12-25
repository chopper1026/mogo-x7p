// SPDX-License-Identifier: GPL-3.0-only
#include "font_library.h"
#include "app/reader_controls.h"
#include "app/reader_input.h"
#include "app/reader_paint.h"
#include <stdio.h>

#define T(zh,en) (english?(en):(zh))
const char *fonts_error(font_result_t result,bool english) {
    switch (result) {
    case FONT_BAD: return T("字体损坏或格式不支持","Invalid or unsupported font");
    case FONT_GONE: return T("字体不可用，请检查存储卡","Font unavailable. Check card.");
    case FONT_NO_SPACE: return T("内存不足","Insufficient memory");
    default: return T("字体设置未保存","Font settings not saved");
    }
}
static void tile(painter_t p,int x,int y,int w,int h,bool on) {
    int border=on?4:2;
    rounded(p,x,y,w,h,18,on?0:9);
    rounded(p,x+border,y+border,w-2*border,h-2*border,18-border,15);
}
/* The picker preview has its own temporary face and fixed sample size. */
static void sample_label(painter_t p,int cx,int cy,int width,const char *s,unsigned size_arg,int ink)
{
    int used=0;
    const char *end=s;
    size_t n=strlen(s);
    while (n) {
        uint32_t cp;
        size_t k=book_txt_utf8_one((const unsigned char *)end,n,&cp);
        if (!k || k>n || cp=='\n' || cp=='\r') break;
        int dx=p.draw(NULL,0,0,cp,size_arg,0,0);
        if (used+dx>width) break;
        used+=dx; end+=k; n-=k;
    }
    int x=cx-used/2;
    int top_off=size_arg>=18?(int)size_arg/2:(size_arg?20:14);
    while (s<end) {
        uint32_t cp;
        size_t k=book_txt_utf8_one((const unsigned char *)s,end-s,&cp);
        if (!k) break;
        x+=p.draw(p.c,x,cy-top_off,cp,size_arg,ink,ink==15?0:15);
        s+=k;
    }
}
unsigned reader_fonts_per_page(void) {
    return ui_zoom()>=150?6u:9u;
}
void reader_fonts_draw(mogo_canvas_t *c,unsigned page,bool english,bool weight) {
    painter_t p={c,glyph},body={c,reader_glyph};
    char text[96];
    bool large=!weight && ui_zoom()>=150;
    int top=weight?580:(large?270:584);
    rc_sheet(p,top,weight?T("字重","Weight"):T("字体","Font"),true);
    if (weight) {
        int cur=fonts_weight();
        ui_line(p.c,342,730,540,36,22,T("调整阅读文字粗细","Adjust reading stroke weight"),ALIGN_CENTER,4,15);
        sample_label(body,342,824,600,T("阅读文字 Aa 123","Reading Aa 123"),48,0);
        /* Large E4P pill stepper container {36, 895, 612, 114}, r=57, gray 14. */
        rounded(p,36,895,612,114,57,3);
        rounded(p,38,897,608,110,55,14);
        /* Circular minus and plus buttons {56, 909, 86, 86} & {542, 909, 86, 86}. */
        rounded(p,56,909,86,86,43,3); rounded(p,58,911,82,82,41,15);
        rounded(p,542,909,86,86,43,3); rounded(p,544,911,82,82,41,15);
        box(p,87,951,24,3,cur<=-FONT_WEIGHT_LIMIT?11:0);
        int plus_ink=cur>=FONT_WEIGHT_LIMIT?11:0;
        box(p,573,951,24,3,plus_ink);
        box(p,584,940,3,24,plus_ink);
        rc_weight_text(text,sizeof text,cur,english);
        ui_line(p.c,342,936,360,52,42,text,ALIGN_CENTER,0,14);
        ui_line(p.c,342,977,360,30,19,T("像素 · 每次 1/16","px · 1/16 step"),ALIGN_CENTER,4,14);
        ui_line(p.c,342,1044,540,32,20,T("标准保留字体原始笔画（点按数值复位）","Standard keeps original strokes (tap value to reset)"),ALIGN_CENTER,5,15);
        ui_line(p.c,342,1084,540,32,20,T("同时适用于导入字体和书内字体","Applies to imported and book fonts"),ALIGN_CENTER,5,15);
        return;
    }
    unsigned per=reader_fonts_per_page();
    unsigned cols=large?2u:3u;
    int col_step=large?314:204, card_w=large?298:180, grid_y=top+(large?150:131);
    unsigned count=fonts_count(),selected=fonts_selected(FONT_READER);
    unsigned pages=(count+per-1)/per;
    if (!pages) pages=1;
    if (pages>1) {
        rounded(p,510,top+34,54,46,12,10); rounded(p,512,top+36,50,42,10,15);
        rounded(p,576,top+34,54,46,12,10); rounded(p,578,top+36,50,42,10,15);
        rc_icon(p,RC_ICON_LEFT,537,top+57,page?15:11);
        rc_icon(p,RC_ICON_RIGHT,603,top+57,page+1<pages?15:11);
    }
    const char *caption=fonts_missing(FONT_READER)?T("字体不可用，已用内建字体","Using built-in font"):
        fonts_partial()?T("仅显示部分字体","Partial font list"):fonts_name(FONT_READER);
    snprintf(text,sizeof text,T("当前选择 · %s  %u/%u","Current · %s  %u/%u"),caption,page+1,pages);
    ui_line(p.c,342,top+106,580,34,20,text,ALIGN_CENTER,5,15);
    for (unsigned i=0;i<per && page*per+i<count;i++) {
        unsigned index=page*per+i;
        int x=36+(int)(i%cols)*col_step,y=grid_y+(int)(i/cols)*146;
        tile(p,x,y,card_w,126,index==selected);
        if (index==selected) rounded(p,x+card_w-28,y+15,14,14,7,0);
        bool ok=fonts_sample(index);
        if (ok) sample_label(((painter_t){c,sample_glyph}),x+card_w/2,y+44,card_w-36,T("阅读 Aa","Abc 123"),0,0);
        else label(p,x+card_w/2,y+44,card_w-36,T("不可用","Invalid"),6);
        fonts_sample_end();
        ui_line_px(c,x+card_w/2,y+92,card_w-20,40,ui_px(22),fonts_item(index),ALIGN_CENTER,0,15,UI_VALUE);
    }
}
int reader_fonts_hit(int x,int y,bool weight) {
    bool large=!weight && ui_zoom()>=150;
    int top=weight?580:(large?270:584);
    if (y<top) return RC_CLOSE;
    if (x>=32 && x<96 && y>=top+25 && y<top+89) return RC_CLOSE;
    if (weight) {
        if (y>=909 && y<995) {
            if (x>=56 && x<142) return RC_MINUS;
            if (x>=542 && x<628) return RC_PLUS;
            if (x>=160 && x<524) return RC_ROW;
        }
        return x>=120 && x<564 && y>=1016 && y<1104?RC_ROW:RC_NONE;
    }
    if (y>=top+25 && y<top+90 && x>=504 && x<636) return x<570?RC_PAGE_UP:RC_PAGE_DOWN;
    int cols=large?2:3, col_step=large?314:204, card_w=large?298:180, grid_y=top+(large?150:131);
    x-=36; y-=grid_y;
    if (x<0 || y<0 || x/col_step>=cols || y/146>=3 || x%col_step>=card_w || y%146>=126) return RC_NONE;
    return RC_ROW+cols*(y/146)+x/col_step;
}
