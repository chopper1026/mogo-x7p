// SPDX-License-Identifier: GPL-3.0-only
#include "reader.h"
#include <string.h>
static mogo_page_result_t layout_page(mogo_canvas_t *canvas,const mogo_page_source_t *s,
                                     mogo_position_t pos,mogo_type_t style,mogo_glyph_fn draw,mogo_page_map_t *map,reader_text_t *text) {
    if (map) map->len=map->count=0;
    bool ext=style.font_px!=0;
    if (!ext && (style.size>2 || style.spacing>2 || style.margin>2)) return (mogo_page_result_t){0};
    if (ext && (style.font_px<READER_PX_MIN || style.font_px>READER_PX_MAX)) return (mogo_page_result_t){0};
    mogo_body_t body=style.body;
    if (!body.bottom) body=(mogo_body_t){READER_TOP,READER_BOTTOM};
    if (body.top<0 || body.bottom>MOGO_HEIGHT || body.bottom-body.top<78) return (mogo_page_result_t){0};
    unsigned glyph_arg=ext?style.font_px:style.size;
    bool dark=style.dark;
    int left=ext?(int)style.margin_left:reader_margin(style.margin);
    int right=MOGO_WIDTH-(ext?(int)style.margin_right:reader_margin(style.margin));
    int px=ext?(int)style.font_px:(int)reader_legacy_px(style.size);
    if (right-left<px+8) { left=18; right=MOGO_WIDTH-18; }
    int base_h=(px*5+2)/4;
    int step=ext?((base_h*(int)(style.line_pct?style.line_pct:130)+50)/100):(46+(int)style.size*8+(int)style.spacing*8);
    if (step<base_h) step=base_h;
    int top=body.top+(ext?(int)style.margin_top:0);
    int bottom=body.bottom-(ext?(int)style.margin_bottom:0);
    if (bottom-top<step) { top=body.top; bottom=body.bottom; }
    if (map) map->body=(mogo_body_t){top,bottom};
    int para_gap=ext?((px*(int)style.para_pct+50)/100):0;
    int tracking=ext?(int)style.tracking:0;
    int indent_px=ext?(int)style.indent*px+(int)style.indent_adjust:0;
    if (indent_px<0) indent_px=0;
    if (indent_px>(right-left)/2) indent_px=(right-left)/2;
    size_t i=s->resident?pos.offset:0;
    bool para_start=ext && (pos.offset==s->start || (s->resident && i>0 && s->bytes[i-1]=='\n'));
    int x=left+(para_start?indent_px:0),y=top;
    while (i<s->len) {
        book_txt_unit_t unit={0};
        size_t n=book_txt_decode(s->encoding,(const unsigned char *)s->bytes+i,s->len-i,&unit);
        if (!n || n>s->len-i) break;
        if (unit.cp=='\r' || unit.cp=='\n') {
            if (unit.cp=='\r' && i+n<s->len) {
                book_txt_unit_t next={0};
                size_t k=book_txt_decode(s->encoding,(const unsigned char *)s->bytes+i+n,s->len-i-n,&next);
                if (next.cp=='\n') n+=k;
            }
            if (text) reader_text_append(text,"\n",1);
            if (map && map->len<sizeof(map->utf8)-1) map->utf8[map->len++]='\n';
            x=left+(ext?indent_px:0); y+=step+para_gap;
            para_start=ext;
        } else {
            int width=draw(NULL,0,0,unit.cp,glyph_arg,0,0);
            if (unit.extra) width+=draw(NULL,0,0,unit.extra,glyph_arg,0,0);
            int adv=width+tracking;
            if (adv<2) adv=2;
            if (x>left && x+width>right) { x=left; y+=step; para_start=false; }
            if (y+step>bottom) break;
            if (text) {
                char bytes[8];
                size_t written=book_txt_utf8_encode(unit.cp,bytes);
                if (unit.extra) written+=book_txt_utf8_encode(unit.extra,bytes+written);
                reader_text_append(text,bytes,written);
            }
            if (map && map->count<MOGO_GLYPHS && map->len+8<sizeof(map->utf8)) {
                size_t start=map->len;
                map->len+=book_txt_utf8_encode(unit.cp,map->utf8+map->len);
                if (unit.extra) map->len+=book_txt_utf8_encode(unit.extra,map->utf8+map->len);
                uint32_t raw=s->resident?(uint32_t)i:pos.offset+(uint32_t)i;
                map->source[map->count].start=raw;
                map->source[map->count].end=raw+(uint32_t)n;
                map->cells[map->count++]=(book_layout_glyph_t){start,map->len-start,x,y,width,step};
            }
            int drawn=draw(canvas,x,y,unit.cp,glyph_arg,dark?15:0,dark?0:15);
            if (unit.extra) drawn+=draw(canvas,x+drawn,y,unit.extra,glyph_arg,dark?15:0,dark?0:15);
            int step_x=drawn+tracking;
            x+=step_x<2?2:step_x;
            para_start=false;
        }
        i+=n;
        if (y+step>bottom) break;
    }
    if (map) map->utf8[map->len]=0;
    uint32_t end=s->resident?(uint32_t)i:pos.offset+(uint32_t)i;
    if (end<s->end && end>pos.offset)
        return (mogo_page_result_t){{pos.chapter,end},true};
    if (pos.chapter+1<s->chapters) return (mogo_page_result_t){mogo_chapter_start(s,pos.chapter+1),true};
    return (mogo_page_result_t){0};
}

void reader_text_append(reader_text_t *text,const char *src,size_t size) {
    if (text->more || !size) return;
    if (text->seen<text->skip) {
        size_t n=text->skip-text->seen;
        if (n>size) n=size;
        text->seen+=n;
        src+=n;
        size-=n;
    }
    size_t n=text->cap-text->length;
    if (size>n) {
        while (n && ((unsigned char)src[n]&0xc0)==0x80) n--;
        text->more=true;
    } else n=size;
    if (n) memcpy(text->bytes+text->length,src,n);
    text->length+=n;
    text->seen+=n;
}

mogo_page_result_t reader_plain_text(const mogo_page_source_t *src,mogo_position_t pos,
    mogo_type_t style,mogo_glyph_fn draw,reader_text_t *text) {
    return layout_page(NULL,src,pos,style,draw,NULL,text);
}

mogo_page_result_t mogo_draw_text_page(mogo_canvas_t *canvas,const mogo_page_source_t *src,
    mogo_position_t pos,mogo_type_t style,mogo_glyph_fn draw,mogo_page_map_t *map) {
    return layout_page(canvas,src,pos,style,draw,map,NULL);
}
