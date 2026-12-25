// SPDX-License-Identifier: GPL-3.0-only
/* E4P app_image list bounds and full-screen preview. */
#include "gallery_view.h"
#include "dashboard.h"
#include "reader_input.h"
#include <stdio.h>
#define T(zh,en) (english?(en):(zh))

static void line(painter_t p,int x,int cy,int width,int size,const char *s) {
    int end=x+width;
    for (size_t n=strlen(s);n;) {
        uint32_t cp;
        size_t k=book_txt_utf8_one((const unsigned char *)s,n,&cp);
        if (!k || k>n || x+dashboard_glyph(NULL,0,0,cp,size,0,15)>end) return;
        x+=dashboard_glyph(p.c,x,cy-size*2/3,cp,size,0,15);
        n-=k; s+=k;
    }
}

void gallery_draw(painter_t p,const gallery_t *g,bool picker,bool crop,bool english) {
    box(p,0,0,684,1216,15);
    if (g->photo.image.gray && !picker) {
        gallery_render(&g->photo.image,p.c,(mogo_rect_t){0,0,684,1216},false,false);
        return;
    }
    page_back_icon(p.c);
    label(p,342,114,460,picker?T("选择图片","Choose image"):T("图片","Images"),0);
    if (g->photo.image.gray) {
        box(p,98,155,488,866,7);
        gallery_render(&g->photo.image,p.c,(mogo_rect_t){99,156,486,864},crop,true);
        rounded(p,168,1072,348,76,16,0);
        label(p,342,1110,322,T("使用这张图片","Use this image"),15);
        return;
    }
    char caption[80];
    snprintf(caption,sizeof caption,T("%u 张 · JPG / PNG","%u images · JPG / PNG"),g->count);
    line(p,36,173,418,21,caption);
    if (g->count) {
        snprintf(caption,sizeof caption,"%u / %u",1+g->page,(g->count+GALLERY_ROWS-1)/GALLERY_ROWS);
        line(p,548,173,100,21,caption);
    }
    box(p,36,202,612,1,11);
    for (unsigned row=0;row<GALLERY_ROWS;row++) {
        unsigned i=g->page*GALLERY_ROWS+row;
        if (i>=g->count) break;
        const char *path=g->paths[i],*name=strrchr(path,'/');
        int y=256+101*row;
        line(p,58,y,530,24,name?name+1:T("内置灰阶测试图","Built-in grayscale test"));
        for (int j=-9;j<=9;j++) box(p,620-(j<0?-j:j),y+j,3,2,0);
    }
    if (g->error) label(p,342,1055,620,T("无法打开图片，请检查格式和存储卡","Cannot load image. Check TF card."),0);
    else if (!g->count) label(p,342,460,622,T("未找到可用图片","No images found"),6);
    else if (g->limited) label(p,342,1055,612,T("仅列出前 96 张图片","First 96 images shown"),6);
}
