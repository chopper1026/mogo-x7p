#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>
#include "display/canvas.h"
#include "document.h"
#include "app/reader.h"
#include "book_dictionary.h"
#include "ui/ui_home_grid.h"
#include "ui/mogo_nav.h"

static int glyph(mogo_canvas_t *c,int x,int y,uint32_t cp,unsigned size,int ink,int paper) {
    (void)c; (void)x; (void)y; (void)cp; (void)size; (void)ink; (void)paper;
    return 24;
}
#include "services/memory_manager.h"

static void pixels(void) {
    static uint8_t packed[MOGO_PIXELS/2], gray[MOGO_PIXELS];
    mogo_canvas_t c;
    mogo_rect_t rect;
    assert(!mogo_canvas_init(&c,packed,1));
    assert(mogo_canvas_init(&c,packed,sizeof packed));
    assert(!mogo_present(&c,gray,MOGO_WIDTH,sizeof gray-1,&rect));
    assert(mogo_present(&c,gray,MOGO_WIDTH,sizeof gray,&rect));
    mogo_fill(&c,(mogo_rect_t){0,0,MOGO_WIDTH,MOGO_HEIGHT},15);
    assert(!mogo_present(&c,gray,MOGO_WIDTH,sizeof gray,&rect));
    for (unsigned r=0;r<4;r++) {
        c.rotation=r;
        for (int y=0;y<MOGO_HEIGHT;y+=243) for (int x=0;x<MOGO_WIDTH;x+=113) {
            int a=x,b=y;
            assert(mogo_touch_map(r,&a,&b));
            mogo_pixel(&c,a,b,r);
        }
        assert(mogo_present(&c,gray,MOGO_WIDTH,sizeof gray,&rect));
        for (int y=0;y<MOGO_HEIGHT;y+=243) for (int x=0;x<MOGO_WIDTH;x+=113)
            assert(gray[y*MOGO_WIDTH+x]==17*r);
    }
    c.rotation=0;
    mogo_fill(&c,(mogo_rect_t){INT_MAX,0,INT_MAX,8},0);
    assert(!mogo_present(&c,gray,MOGO_WIDTH,sizeof gray,&rect));
    mogo_fill(&c,(mogo_rect_t){-1,-1,2,3},7);
    assert(mogo_present(&c,gray,MOGO_WIDTH,sizeof gray,&rect));
    assert(rect.w==1 && rect.h==2 && packed[0]==0x77);
    for (unsigned tab=0;tab<4;tab++) {
        mogo_nav_draw(&c,tab);
        assert(mogo_present(&c,gray,MOGO_WIDTH,sizeof gray,&rect));
        assert(rect.y>=UI_NAV_TOP);
        for (unsigned i=0;i<4;i++) {
            unsigned x=(2*i+1)*MOGO_WIDTH/8;
            assert(gray[UI_NAV_TOP*MOGO_WIDTH+x]==9*17);
            assert(gray[UI_NAV_MARKER_TOP*MOGO_WIDTH+x]==(i==tab?0:255));
            assert(gray[UI_NAV_MARKER_TOP*MOGO_WIDTH+x+28]==255);
            unsigned ink=0;
            for (unsigned y=1142;y<1186;y++)
                for (unsigned j=x-22;j<x+22;j++) ink+=gray[y*MOGO_WIDTH+j]<255;
            assert(ink>100 && ink<1500);
        }
    }
    puts("PASS: four orientations, nibble order, clipping, capacity and dirty rectangles");
}

int main(int argc,char **argv) {
    assert(argc==8);
    pixels();
    size_t actual=0;
    void *p=mm_alloc_reader_block(128,32,32,10,&actual);
    assert(p && actual==128 && !((uintptr_t)p%32) && mm_free(p));
    mogo_page_source_t src={0};
    mogo_position_t pos={0};
    assert(mogo_read_source(&src,argv[1],&pos)==MOGO_OK);
    assert(src.encoding==BOOK_TXT_UTF16LE && pos.offset==2);
    uint32_t destination;
    assert(mogo_seek_percent(&src,argv[1],100,&destination) && destination==4);
    assert(!mogo_seek_percent(&src,argv[1],101,&destination));
    pos=(mogo_position_t){0};
    assert(mogo_read_source(&src,argv[2],&pos)==MOGO_OK);
    assert(src.chapters==2 && strstr(src.bytes,"第一章 & Hello") && !strstr(src.bytes,"hidden"));
    assert(mogo_seek_percent(&src,argv[2],10,&destination) && destination==0);
    puts("PASS: UTF-8/UTF-16 seek boundaries");
    pos.chapter=1;
    assert(mogo_read_source(&src,argv[2],&pos)==MOGO_OK && strstr(src.bytes,"Second"));
    char *previous=src.bytes;
    assert(mogo_read_source(&src,argv[3],&pos)!=MOGO_OK && src.bytes==previous);
    assert(mogo_read_source(&src,"unknown.bin",&pos)==MOGO_ERR_NOT_SUPPORTED);
    for (int file=4;file<=5;file++) {
        pos=(mogo_position_t){0};
        assert(mogo_read_source(&src,argv[file],&pos)==MOGO_OK);
        assert(strstr(src.bytes,"Second"));
    }
    previous=src.bytes;
    assert(mogo_read_source(&src,argv[6],&pos)==MOGO_ERR_NOT_SUPPORTED && src.bytes==previous);
    puts("PASS: MOBI6, PalmDOC KF8 text and rejection of protected books");
    static mogo_page_map_t map;
    mogo_page_result_t page=mogo_draw_text_page(NULL,&src,pos,(mogo_type_t){.size=1,.margin=1,.spacing=1},glyph,&map);
    assert(!page.more && map.count==6);
    reader_selection_t selection={0};
    assert(reader_selection_begin(&selection,map.utf8,map.len,map.cells,map.count,0,1,60,150));
    char key[READER_SELECTION_BYTES+1];
    assert(reader_selection_english_key(selection.query,key) && !strcmp(key,"second"));
    book_dictionary_result_t result;
    assert(book_dictionary_lookup(argv[7],key,&result,NULL,NULL)==BOOK_DICTIONARY_OK);
    assert(!strcmp(result.definition,"秒"));
    assert(book_dictionary_lookup(argv[7],"other",&result,NULL,NULL)==BOOK_DICTIONARY_NOT_FOUND);
    assert(book_dictionary_lookup(argv[3],key,&result,NULL,NULL)==BOOK_DICTIONARY_CORRUPT);
    puts("PASS: page rendering, word selection and compressed dictionary validation");
    for (unsigned i=0;i<8;i++) {
        unsigned col,row;
        mogo_rect_t r=ui_home_grid_rect(i%2,i/2,1,1);
        assert(ui_home_grid_hit_cell(r.x+100,r.y+100,&col,&row) && row*2+col==i);
    }
    puts("PASS: home grid geometry and hit testing");
    mogo_source_close(&src);
    puts("PASS: UTF16, EPUB spine order, entities, script exclusion, failure rollback");
}
