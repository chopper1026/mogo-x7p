// SPDX-License-Identifier: GPL-3.0-only
/* Fixed metrics for the input/geometry tests. native.py uses the real faces. */
#include "app/ui_text.h"
#include <string.h>

enum { STUB_BOOK_FONTS = 3 };
static uint32_t stub_book_keys[STUB_BOOK_FONTS];
static unsigned stub_book_count;
static uint32_t stub_book_active;

bool ui_text_book_font_add(uint32_t family_key,const uint8_t *sfnt,size_t len) {
    if (!family_key || !sfnt || len<12) return false;
    bool sfnt_ok=(!memcmp(sfnt,"\x00\x01\x00\x00",4) || !memcmp(sfnt,"OTTO",4) ||
                  !memcmp(sfnt,"true",4) || !memcmp(sfnt,"typ1",4));
    if (!sfnt_ok) return false;
    for (unsigned i=0;i<stub_book_count;i++)
        if (stub_book_keys[i]==family_key) return true;
    if (stub_book_count>=STUB_BOOK_FONTS) return false;
    stub_book_keys[stub_book_count++]=family_key;
    return true;
}
void ui_text_book_font_select(uint32_t family_key) { stub_book_active=family_key; }
void ui_text_book_fonts_clear(void) { stub_book_count=0; stub_book_active=0; }
unsigned ui_text_book_font_count(void) { return stub_book_count; }
unsigned ui_zoom(void) { return 100; }
int ui_text_glyph(mogo_canvas_t *c,int x,int y,uint32_t cp,unsigned px,int ink,int paper,
                  bool reader,ui_ink_t *bounds) {
    (void)reader; (void)cp; (void)paper;
    if (bounds) *bounds=(ui_ink_t){0,0,(int)px,(int)px};
    if (c) mogo_pixel(c,x,y,ink);
    return px;
}
int ui_text_glyph_styled(mogo_canvas_t *c,int x,int y,uint32_t cp,unsigned px,int ink,int paper,
                         bool reader,int extra_weight,unsigned flags,ui_glyph_metrics_t *metrics) {
    (void)reader; (void)cp; (void)paper; (void)extra_weight; (void)flags;
    int adv=cp<0x80?(int)(px*3/5):(int)px;
    if (adv<4) adv=4;
    int asc=(int)px*4/5, desc=(int)px-asc;
    if (metrics) *metrics=(ui_glyph_metrics_t){adv,asc,desc,{0,0,adv,(int)px}};
    if (flags & UI_GLYPH_BASELINE) y-=asc;
    if (c) mogo_pixel(c,x,y,ink);
    return adv;
}
