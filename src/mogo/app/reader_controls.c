// SPDX-License-Identifier: GPL-3.0-only
#include "reader_controls.h"
#include "reader_pattern.h"
#include "reader_input.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "ui/ui_home_grid.h"
#include "../../../assets/mogo/reader.inc"

static const uint8_t choices[]={RC_PREVIOUS,RC_NEXT,RC_SHOW,RC_CONTENTS,RC_BOOKMARK,
                                RC_RETURN,RC_REFRESH,RC_LIGHT,RC_CAPTURE,RC_NONE};
static unsigned choice(unsigned value)
{
    for (unsigned i=0;i<sizeof choices;i++) if (choices[i]==value) return i;
    return sizeof choices;
}

rc_preferences_t rc_defaults(void)
{
    return (rc_preferences_t){.cells={RC_PREVIOUS,RC_NEXT,RC_NEXT,RC_PREVIOUS,RC_SHOW,
        RC_NEXT,RC_PREVIOUS,RC_NEXT,RC_NEXT},.margin=1,.spacing=1};
}

bool rc_valid(const rc_preferences_t *p)
{
    if (!p || p->mode>RC_SWIPE_ONLY || p->margin>2 || p->spacing>2 || p->reverse_keys>1) return false;
    for (int i=0;i<9;i++) if (choice(p->cells[i])==sizeof choices) return false;
    return true;
}

void rc_cycle_cell(rc_preferences_t *p,unsigned cell)
{
    if (cell<9) p->cells[cell]=choices[(choice(p->cells[cell])+1)%sizeof choices];
}

void rc_set_cell(rc_preferences_t *p,unsigned cell,unsigned choice_index)
{
    if (cell<9 && choice_index<sizeof choices) p->cells[cell]=choices[choice_index];
}

int rc_cell_choice(unsigned action)
{
    unsigned idx=choice(action);
    return idx<sizeof choices?(int)idx:-1;
}

static bool inside(mogo_rect_t r,int x,int y)
{
    return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}
static mogo_rect_t grid_cell(int i,int margin,mogo_body_t body)
{
    int w=MOGO_WIDTH-margin*2, h=body.bottom-body.top;
    int col=i%3,row=i/3;
    return (mogo_rect_t){margin+w*col/3,body.top+h*row/3,
        w*(col+1)/3-w*col/3,h*(row+1)/3-h*row/3};
}
rc_action_t rc_tap(const rc_preferences_t *p,int x,int y) {
    return rc_body_tap(p,(mogo_body_t){READER_TOP,READER_BOTTOM},x,y);
}
rc_action_t rc_body_tap(const rc_preferences_t *p,mogo_body_t body,int x,int y)
{
    if ((unsigned)x>=MOGO_WIDTH || y<body.top || y>=body.bottom) return RC_NONE;
    if (p->mode==RC_SWIPE_ONLY) return RC_NONE;
    if (p->mode==RC_HORIZONTAL) return x<MOGO_WIDTH/2?RC_PREVIOUS:RC_NEXT;
    if (p->mode==RC_VERTICAL) return y<body.top+(body.bottom-body.top)/3?RC_PREVIOUS:RC_NEXT;
    int m=reader_margin(p->margin);
    if (x<m) x=m;
    if (x>=MOGO_WIDTH-m) x=MOGO_WIDTH-m-1;
    for (int i=0;i<9;i++) if (inside(grid_cell(i,m,body),x,y)) return p->cells[i];
    return RC_NONE;
}

rc_action_t rc_swipe(int x,int y,int end_x,int end_y) {
    return rc_body_swipe((mogo_body_t){READER_TOP,READER_BOTTOM},x,y,end_x,end_y);
}
rc_action_t rc_body_swipe(mogo_body_t body,int x,int y,int end_x,int end_y)
{
    if ((unsigned)x>=MOGO_WIDTH || (unsigned)end_x>=MOGO_WIDTH ||
        (unsigned)y>=MOGO_HEIGHT || (unsigned)end_y>=MOGO_HEIGHT) return RC_NONE;
    int dx=end_x-x,dy=end_y-y,ax=abs(dx),ay=abs(dy);
    if (ay>=2*ax && dy<=-RC_SWIPE && y>=RC_TOOLS_Y) return RC_SHOW;
    if (y<body.top || y>=body.bottom) return RC_NONE;
    if (ay>=2*ax) return ay<RC_SWIPE?RC_NONE:dy<0?RC_NEXT:RC_PREVIOUS;
    if (ax>=2*ay ? ax<RC_SWIPE : ax*ax+ay*ay<RC_SWIPE*RC_SWIPE) return RC_NONE;
    return dx<0?RC_NEXT:RC_PREVIOUS;
}

static mogo_rect_t tool(int i)
{
    int x=16+i*(MOGO_WIDTH-32)/5;
    return (mogo_rect_t){x,RC_TOOLS_Y,16+(i+1)*(MOGO_WIDTH-32)/5-x,120};
}

enum { LAYOUT_TOP=388, LAYOUT_SLIDER_Y=508, LAYOUT_LIST_Y=616, LAYOUT_PITCH=84, LAYOUT_ROW_H=76,
       SPACING_TOP=420, TITLE_SHEET_TOP=405, TITLE_VIEW_TOP=513, TITLE_SLOT_PITCH=230, TITLE_CARD_H=214,
       BOOK_DISPLAY_TOP=468, BOOK_DISPLAY_ROW_Y=576, BOOK_DISPLAY_STEP=120 };

static const unsigned k_title_order[READER_TITLE_COUNT]={
    READER_TITLE_ORIGINAL, READER_TITLE_EMBLEM, READER_TITLE_FRAME,
    READER_TITLE_MARK, READER_TITLE_PLAIN, READER_TITLE_DIAMOND,
};

static mogo_rect_t title_size_rect(int slot_y,int i) {
    static const mogo_rect_t base[3]={{214,76,100,64},{322,76,208,64},{538,76,100,64}};
    return (mogo_rect_t){base[i].x,slot_y+base[i].y,base[i].w,base[i].h};
}

mogo_rect_t rc_slider_rect(unsigned slider) {
    switch (slider) {
    case 0: return (mogo_rect_t){36,LAYOUT_SLIDER_Y,612,76};
    case 1: return (mogo_rect_t){36,540,294,76};
    case 2: return (mogo_rect_t){354,540,294,76};
    case 3: return (mogo_rect_t){36,636,294,76};
    case 4: return (mogo_rect_t){354,636,294,76};
    case 5: return (mogo_rect_t){36,732,294,76};
    case 6: return (mogo_rect_t){354,732,294,76};
    default: return (mogo_rect_t){36,828,612,76};
    }
}

unsigned rc_preview_rects(const rc_state_t *s, mogo_rect_t out[3]) {
    if (!s || !out) return 0;
    if (s->slider_drag) {
        out[0]=rc_slider_rect(s->slider_drag-1);
        return 1;
    }
    if (rc_jumping(s->panel)) {
        out[0]=(mogo_rect_t){182,487,320,60};
        out[1]=(mogo_rect_t){70,590,544,44};
        out[2]=(mogo_rect_t){74,706,536,92};
        return 3;
    }
    if (s->panel==RC_SEEK) {
        out[0]=(mogo_rect_t){186,RC_SEEK_Y+8,308,56};
        out[1]=(mogo_rect_t){RC_TRACK_X-22,RC_SEEK_Y+90,RC_TRACK_W+44,44};
        return 2;
    }
    return 0;
}

static unsigned slider_stops(unsigned slider) {
    switch (slider) {
    case 0: return READER_PX_MAX-READER_PX_MIN+1;
    case 1: case 2: return READER_MARGIN_X_MAX/READER_MARGIN_STEP+1;
    case 3: case 4: return READER_MARGIN_Y_MAX/READER_MARGIN_STEP+1;
    case 5: return (READER_LINE_PCT_MAX-READER_LINE_PCT_MIN)/READER_LINE_PCT_STEP+1;
    case 6: return READER_PARA_STOPS;
    default: return (unsigned)(READER_TRACK_MAX-READER_TRACK_MIN+1);
    }
}

int rc_slider_value_at(unsigned slider,int x) {
    mogo_rect_t r=rc_slider_rect(slider);
    int span=r.w-128;
    int stops=(int)slider_stops(slider);
    int dx=x-(r.x+64);
    if (dx<0) dx=0;
    if (dx>span) dx=span;
    int idx=(stops>1 && span>0)?(dx*(stops-1)+span/2)/span:0;
    switch (slider) {
    case 0: return READER_PX_MIN+idx;
    case 1: case 2: case 3: case 4: return idx*READER_MARGIN_STEP;
    case 5: return READER_LINE_PCT_MIN+idx*READER_LINE_PCT_STEP;
    case 6: return reader_para_pct((unsigned)idx);
    default: return READER_TRACK_MIN+idx;
    }
}

static mogo_rect_t grid_option_rect(unsigned i) {
    return (mogo_rect_t){36+(int)(i%2)*312,626+(int)(i/2)*114,300,98};
}

static const struct { rc_action_t action; mogo_rect_t rect; } seek_hits[]={
    {RC_COLLAPSE,{44,RC_SEEK_Y+8,138,56}}, {RC_ORIGIN,{498,RC_SEEK_Y+13,136,46}},
    {RC_MINUS,{54,RC_SEEK_Y+88,64,48}}, {RC_PLUS,{566,RC_SEEK_Y+88,64,48}},
    {RC_TRACK,{RC_TRACK_X-16,RC_SEEK_Y+73,RC_TRACK_W+32,79}}};
static const rc_action_t tools[]={RC_CONTENTS,RC_BOOKMARK,RC_TYPE,RC_CONFIG,RC_OPTIONS};

static rc_action_t hit_slider(unsigned slider,int x,int y) {
    mogo_rect_t r=rc_slider_rect(slider);
    if (!inside(r,x,y)) return RC_NONE;
    if (x<r.x+60) return (rc_action_t)(RC_SLIDER_MINUS+slider);
    if (x>=r.x+r.w-60) return (rc_action_t)(RC_SLIDER_PLUS+slider);
    return (rc_action_t)(RC_SLIDER_TRACK+slider);
}

rc_action_t rc_hit_state(const rc_state_t *s,int x,int y)
{
    if (!s || (unsigned)x>=MOGO_WIDTH || (unsigned)y>=MOGO_HEIGHT) return RC_NONE;
    if (s->panel==RC_GRID && s->grid_pick) {
        if (y<494 || x<12 || x>=672) return RC_CLOSE;
        if (inside((mogo_rect_t){36,522,112,68},x,y)) return RC_CLOSE;
        for (unsigned i=0;i<sizeof choices;i++)
            if (inside(grid_option_rect(i),x,y)) return (rc_action_t)(RC_GRID_PICK+i);
        return RC_NONE;
    }
    if (s->panel==RC_TITLE_STYLE) {
        if (y<TITLE_SHEET_TOP) return RC_DISMISS;
        if (inside((mogo_rect_t){32,TITLE_SHEET_TOP+25,64,64},x,y)) return RC_CLOSE;
        if (inside((mogo_rect_t){504,TITLE_SHEET_TOP+25,64,64},x,y)) return RC_PAGE_UP;
        if (inside((mogo_rect_t){576,TITLE_SHEET_TOP+25,64,64},x,y)) return RC_PAGE_DOWN;
        int scroll=s->title_scroll>4?4:(int)s->title_scroll;
        for (int vis=0;vis<3;vis++) {
            int slot=scroll+vis;
            int sy=TITLE_VIEW_TOP+vis*TITLE_SLOT_PITCH;
            if (slot==0) {
                if (inside(title_size_rect(sy,0),x,y)) return RC_TITLE_MINUS;
                if (inside(title_size_rect(sy,1),x,y)) return RC_TITLE_RESET;
                if (inside(title_size_rect(sy,2),x,y)) return RC_TITLE_PLUS;
            } else if (slot<=READER_TITLE_COUNT) {
                if (inside((mogo_rect_t){36,sy,612,TITLE_CARD_H},x,y))
                    return (rc_action_t)(RC_ROW+k_title_order[slot-1]);
            }
        }
        return RC_NONE;
    }
    return rc_hit(s->panel,x,y);
}

rc_action_t rc_hit(rc_panel_t panel,int x,int y)
{
    if ((unsigned)x>=MOGO_WIDTH || (unsigned)y>=MOGO_HEIGHT) return RC_NONE;
    if (rc_input_panel(panel)) return rc_input_hit(panel,x,y);
    if (panel==RC_LAYOUT) {
        if (y<LAYOUT_TOP) return RC_DISMISS;
        if (inside((mogo_rect_t){32,LAYOUT_TOP+25,64,64},x,y)) return RC_CLOSE;
        if (inside((mogo_rect_t){516,LAYOUT_TOP+31,134,52},x,y)) return RC_PRESETS;
        rc_action_t sl=hit_slider(0,x,y);
        if (sl!=RC_NONE) return sl;
        for (int i=0;i<7;i++)
            if (inside((mogo_rect_t){36,LAYOUT_LIST_Y+i*LAYOUT_PITCH,612,LAYOUT_ROW_H},x,y))
                return (rc_action_t)(RC_ROW+i);
        return RC_NONE;
    }
    if (panel==RC_BOOK_DISPLAY) {
        if (y<BOOK_DISPLAY_TOP) return RC_DISMISS;
        if (inside((mogo_rect_t){32,BOOK_DISPLAY_TOP+25,64,64},x,y)) return RC_CLOSE;
        for (int i=0;i<5;i++)
            if (inside((mogo_rect_t){36,BOOK_DISPLAY_ROW_Y+i*BOOK_DISPLAY_STEP,612,BOOK_DISPLAY_STEP-8},x,y))
                return (rc_action_t)(RC_ROW+i);
        return RC_NONE;
    }
    if (panel==RC_SPACING) {
        if (y<SPACING_TOP) return RC_CLOSE;
        if (inside((mogo_rect_t){32,SPACING_TOP+25,64,64},x,y)) return RC_CLOSE;
        for (unsigned i=1;i<=7;i++) {
            rc_action_t sl=hit_slider(i,x,y);
            if (sl!=RC_NONE) return sl;
        }
        for (int i=0;i<4;i++)
            if (inside((mogo_rect_t){214+i*108,952,100,80},x,y)) return (rc_action_t)(RC_INDENT+i);
        if (inside((mogo_rect_t){210,1058,108,112},x,y)) return RC_INDENT_MINUS;
        if (inside((mogo_rect_t){318,1058,216,112},x,y)) return RC_INDENT_RESET;
        if (inside((mogo_rect_t){534,1058,108,112},x,y)) return RC_INDENT_PLUS;
        return RC_NONE;
    }
    if (panel==RC_GRID) {
        if (y<106) {
            if (inside((mogo_rect_t){20,18,108,64},x,y)) return RC_CANCEL;
            if (inside((mogo_rect_t){556,18,108,64},x,y)) return RC_SAVE;
            return RC_NONE;
        }
        for (int i=0;i<9;i++)
            if (inside(grid_cell(i,0,(mogo_body_t){106,MOGO_HEIGHT}),x,y)) return (rc_action_t)(RC_ROW+i);
        return RC_NONE;
    }
    if (panel==RC_TOOLS || panel==RC_SEEK) {
        if (y>=RC_TOOLS_Y) {
            for (int i=0;i<5;i++) if (inside(tool(i),x,y)) return tools[i];
            return RC_NONE;
        }
        if (x<36 || x>=648 || y>=RC_FLOAT_END) return RC_CLOSE;
        if (panel==RC_TOOLS) {
            if (y<RC_BAR_Y) return RC_CLOSE;
            return x<212?RC_PREV_CH:x>=472?RC_NEXT_CH:RC_EXPAND;
        }
        if (y<RC_SEEK_Y) return RC_CLOSE;
        for (size_t i=0;i<sizeof seek_hits/sizeof *seek_hits;i++)
            if (inside(seek_hits[i].rect,x,y)) return seek_hits[i].action;
        return RC_NONE;
    }
    if (rc_jumping(panel)) {
        if (y>=488 && y<546) {
            if (x>=92 && x<164) return RC_MINUS;
            if (x>=520 && x<592) return RC_PLUS;
        }
        if (y>=822 && y<882) {
            if (x>=74 && x<332) return RC_CANCEL;
            if (x>=352 && x<610) return RC_SAVE;
        }
        if (x>=56 && x<628 && y>=560 && y<686) return RC_TRACK;
        return RC_NONE;
    }
    if (panel==RC_MORE || panel==RC_STATS || panel==RC_DAYS || panel==RC_PAPER) {
        int top=panel==RC_MORE?708:panel==RC_STATS?768:panel==RC_DAYS?584:560;
        if (y<top) return RC_DISMISS;
        if (panel==RC_DAYS && y<top+112) return RC_CLOSE;
        if (y<top+100 && x<130) return RC_CLOSE;
        if (panel==RC_MORE && x>=36 && x<648 && y>=820 && y<1196 && (y-820)%96<88)
            return (rc_action_t)(RC_ROW+(y-820)/96);
        if (panel==RC_STATS && y>=1087 && y<1165) {
            if (x>=36 && x<330) return RC_LIST_MARKS;
            if (x>=354 && x<648) return RC_ROW;
        }
        if (panel==RC_PAPER) {
            if (y>=664 && y<778 && x>=36 && x<648 && (x-36)%210<192)
                return (rc_action_t)(RC_ROW+(x-36)/210);
            if (inside((mogo_rect_t){276,795,164,46},x,y)) return RC_BG_SCOPE;
            if (inside((mogo_rect_t){452,794,56,48},x,y)) return RC_BG_PREV;
            if (inside((mogo_rect_t){592,794,56,48},x,y)) return RC_BG_NEXT;
            if (y>=884 && y<1192 && x>=36 && x<648 && (x-36)%210<192)
                return (rc_action_t)(RC_BG_ITEM+(x-36)/210);
        }
        return RC_NONE;
    }
    if (panel==RC_MARK_CONFIRM || panel==RC_HL_CONFIRM) {
        if (y>=640 && y<700) {
            if (x>=80 && x<332) return RC_CANCEL;
            if (x>=352 && x<604) return RC_SAVE;
        }
        if (x<52 || x>=632 || y<456 || y>=728) return RC_CANCEL;
        return RC_NONE;
    }
    if (panel==RC_TOC || rc_marks(panel) || rc_highlights(panel)) {
        bool hl=rc_highlights(panel),marks=rc_marks(panel)||hl,edit=panel==RC_MARK_EDIT || panel==RC_HL_EDIT;
        if (x<108 && y>=76 && y<152) return RC_CLOSE;
        if (x>=524 && x<648 && y>=88 && y<140) return marks?RC_EDIT:RC_SELECT_BOOK;
        if (x<36 || x>=648) return RC_NONE;
        if (edit && y>=986 && y<1050) return x<316?RC_SELECT_ALL:x>=332?RC_DELETE:RC_NONE;
        if (!edit && ((y>=160 && y<224) || (y>=1150 && x>=240 && x<444)))
            return x<(y<224?240:308)?RC_CONTENTS:x<(y<224?444:376)?RC_LIST_MARKS:RC_LIST_HL;
        int rows=rc_rows(panel);
        int step=hl?(edit?170:154):edit?114:marks?110:86;
        if (y>=282 && y<282+rows*step) return (rc_action_t)(RC_ROW+(y-282)/step);
        if (y<1076 || y>=1136) return RC_NONE;
        if (marks) return x<152?RC_PAGE_UP:x>=532?RC_PAGE_DOWN:RC_NONE;
        if (x<122) return RC_TEN_UP;
        if (x>=134 && x<232) return RC_PAGE_UP;
        if (x>=244 && x<440) return RC_SELECT_PAGE;
        if (x>=452 && x<550) return RC_PAGE_DOWN;
        if (x>=562) return RC_TEN_DOWN;
        return RC_NONE;
    }
    return RC_NONE;
}

unsigned mogo_track_percent(int x) {
    if (x<=RC_TRACK_X) return 0;
    if (x>=RC_TRACK_X+RC_TRACK_W) return 100;
    return ((unsigned)(x-RC_TRACK_X)*100+RC_TRACK_W/2)/RC_TRACK_W;
}

void rc_drag(rc_state_t *s,int x,bool begin)
{
    if (!begin && !s->dragging) return;
    if (begin) s->preview_submitted=s->preview_fallback=false;
    if (s->slider_drag) {
        if (!begin && abs(x-s->anchor)<4) return;
        s->anchor=x;
        int val=rc_slider_value_at(s->slider_drag-1,x);
        if (begin || val!=s->slider_val) s->preview=true;
        s->slider_val=val;
        s->dragging=true;
        return;
    }
    int lo=rc_jumping(s->panel)?92:RC_TRACK_X;
    int hi=rc_jumping(s->panel)?592:RC_TRACK_X+RC_TRACK_W;
    if (!begin && x>lo && x<hi && abs(x-s->anchor)<4) return;
    s->anchor=x;
    unsigned pct=rc_jumping(s->panel)?(x<=92?0:x>=592?100:(unsigned)(x-92+2)/5):mogo_track_percent(x);
    if (begin || pct!=s->percent) s->preview=true;
    s->percent=pct;
    s->dragging=true;
}
void rc_cancel_drag(rc_state_t *s)
{
    s->dragging=s->preview=s->preview_submitted=s->preview_fallback=false;
    s->slider_drag=0;
}

#define T(zh,en) (v->english?(en):(zh))
static void toolbar(painter_t p,const rc_view_t *v)
{
    const char *titles[]={T("目录","Contents"),v->marked?T("已书签","Marked"):T("书签","Mark"),
                          T("排版","Layout"),T("设置","Settings"),T("更多","More")};
    _Static_assert(sizeof mogo_reader_icons==6*40*40/2,"reader icon dimensions");
    box(p,0,RC_TOOLS_Y,MOGO_WIDTH,120,15);
    box(p,0,RC_TOOLS_Y,MOGO_WIDTH,2,0);
    for (int i=0;i<5;i++) {
        mogo_rect_t r=tool(i);
        int cx=r.x+r.w/2,index=i==1 && v->marked?5:i;
        for (int y=0;y<40;y++) for (int x=0;x<40;x++) {
            uint8_t b=mogo_reader_icons[index*800+y*20+x/2];
            mogo_pixel(p.c,cx-20+x,r.y+22+y,x%2?b&15:b>>4);
        }
        label(p,cx,r.y+83,r.w-10,titles[i],0);
    }
}

static void draw_scrubber_track(painter_t p,unsigned percent,bool has_origin,unsigned origin_pct,bool dragging) {
    int cy=RC_SEEK_Y+112,dx=(int)(percent*RC_TRACK_W+50)/100;
    box(p,RC_TRACK_X-22,cy-22,RC_TRACK_W+44,44,15);
    rounded(p,RC_TRACK_X,cy-4,RC_TRACK_W,8,4,12);
    if (dragging) box(p,RC_TRACK_X+4,cy-1,RC_TRACK_W-8,2,7);
    if (dx>0) rounded(p,RC_TRACK_X,cy-4,dx,8,dx<8?0:4,2);
    if (has_origin) {
        int ox=RC_TRACK_X+(int)(origin_pct*RC_TRACK_W+50)/100;
        rounded(p,ox-2,cy-10,4,20,2,8);
    }
    int r=dragging?21:19;
    rounded(p,RC_TRACK_X+dx-r,cy-r,2*r,2*r,r,0);
    rounded(p,RC_TRACK_X+dx-(r-3),cy-(r-3),2*(r-3),2*(r-3),r-3,15);
}

void rc_preview(mogo_canvas_t *c,unsigned percent,mogo_glyph_fn draw)
{
    painter_t p={c,draw};
    char value[32];
    if (percent>100) percent=100;
    snprintf(value,sizeof value,"%u%%",percent);
    box(p,186,RC_SEEK_Y+8,308,56,15);
    ui_line(p.c,342,RC_SEEK_Y+36,296,44,26,value,ALIGN_CENTER,0,15);
    draw_scrubber_track(p,percent,false,0,true);
}

static void draw_stepper(painter_t p,int x,int y,const char *sym,bool enabled) {
    rounded(p,x,y,64,48,14,enabled?7:12);
    rounded(p,x+2,y+2,60,44,12,15);
    ui_line(p.c,x+32,y+24,52,40,30,sym,ALIGN_CENTER,enabled?0:10,15);
}

static void chapter(painter_t p,const rc_state_t *s,const rc_view_t *v)
{
    char buf[48];
    if (s->panel==RC_TOOLS) {
        frame(p,RC_BAR_Y,84);
        int cy=RC_BAR_Y+42;
        bool can_prev=v->chapter>0, can_next=v->chapter+1<v->chapters;
        box(p,212,RC_BAR_Y+20,1,44,11);
        box(p,471,RC_BAR_Y+20,1,44,11);
        rc_icon(p,RC_ICON_LEFT,62,cy,can_prev?15:10);
        ui_line(p.c,136,cy,120,44,24,T("上一章","Prev"),ALIGN_CENTER,can_prev?0:10,15);
        rc_icon(p,RC_ICON_RIGHT,622,cy,can_next?15:10);
        ui_line(p.c,548,cy,120,44,24,T("下一章","Next"),ALIGN_CENTER,can_next?0:10,15);
        if (v->page_total>1 && v->page_cur)
            snprintf(buf,sizeof buf,T("第 %u / %u 页","Page %u / %u"),v->page_cur,v->page_total);
        else
            snprintf(buf,sizeof buf,T("章内 %u%%","Chapter %u%%"),v->progress);
        if (v->title) {
            ui_line_px(p.c,342,RC_BAR_Y+22,234,30,ui_px(20),v->title,ALIGN_CENTER,0,15,UI_READER|UI_VALUE);
            ui_line(p.c,342,RC_BAR_Y+50,234,24,18,buf,ALIGN_CENTER,5,15);
        } else label(p,342,RC_BAR_Y+38,236,buf,0);
        if (v->seekable) {
            int line_w=220,fill_w=line_w*(int)v->progress/100;
            if (fill_w<4) fill_w=4;
            rounded(p,232,RC_BAR_Y+70,line_w,4,2,13);
            rounded(p,232,RC_BAR_Y+70,fill_w,4,2,2);
        }
    } else {
        frame(p,RC_SEEK_Y,152);
        unsigned pct=s->dragging?s->percent:s->settled;
        if (pct>100) pct=100;
        rc_icon(p,RC_ICON_LEFT,66,RC_SEEK_Y+36,15);
        ui_line(p.c,124,RC_SEEK_Y+36,104,44,24,T("返回","Back"),ALIGN_CENTER,0,15);
        bool undo=v->can_undo;
        rounded(p,498,RC_SEEK_Y+13,136,46,23,undo?2:12);
        rounded(p,500,RC_SEEK_Y+15,132,42,21,15);
        ui_line(p.c,566,RC_SEEK_Y+36,120,38,22,T("回原位","Restore"),ALIGN_CENTER,undo?0:10,15);
        box(p,56,RC_SEEK_Y+72,572,1,13);
        if (s->dragging) snprintf(buf,sizeof buf,T("%u%% · 松手跳转","%u%% · Release"),pct);
        else if (v->page_total>1 && v->page_cur)
            snprintf(buf,sizeof buf,T("第 %u / %u 页 · %u%%","%u / %u · %u%%"),v->page_cur,v->page_total,pct);
        else snprintf(buf,sizeof buf,T("章内 %u%%","Chapter %u%%"),pct);
        ui_line(p.c,342,RC_SEEK_Y+36,296,44,24,buf,ALIGN_CENTER,0,15);
        draw_stepper(p,54,RC_SEEK_Y+88,"-",pct>0);
        draw_stepper(p,566,RC_SEEK_Y+88,"+",pct<100);
        draw_scrubber_track(p,pct,undo,s->origin_percent,s->dragging);
    }
    toolbar(p,v);
}

static void grid(painter_t p,const rc_state_t *s,const rc_view_t *v)
{
    const char *names[]={T("上一页","Previous"),T("下一页","Next"),T("工具栏","Tools"),
        T("打开目录","Contents"),T("切换书签","Bookmark"),T("返回主页","Home"),
        T("手动全刷","Refresh"),T("前光开关","Light"),T("截屏","Capture"),T("不操作","None")};
    /* 80% white translucent veil keeps live book text legible behind the grid. */
    uint8_t veil[16];
    for (unsigned g=0;g<16;g++) veil[g]=(uint8_t)((15*80+g*20+50)/100);
    for (unsigned i=0;i<MOGO_PIXELS/2;i++) {
        unsigned pair=p.c->bits[i];
        p.c->bits[i]=(uint8_t)((veil[pair>>4]<<4)|veil[pair&15]);
    }
    p.c->dirty=(mogo_rect_t){0,0,MOGO_WIDTH,MOGO_HEIGHT};
    int selected=s->grid_pick?(int)s->grid_pick-1:-1;
    for (int i=0;i<9;i++) {
        mogo_rect_t r=grid_cell(i,0,(mogo_body_t){106,MOGO_HEIGHT});
        unsigned n=choice(s->draft.cells[i]);
        bool active=i==selected;
        int b=active?3:1,ink=active?0:6;
        box(p,r.x,r.y,r.w,b,ink);
        box(p,r.x,r.y+r.h-b,r.w,b,ink);
        box(p,r.x,r.y,b,r.h,ink);
        box(p,r.x+r.w-b,r.y,b,r.h,ink);
        char num[4];
        snprintf(num,sizeof num,"%d",i+1);
        ui_line(p.c,r.x+29,r.y+28,34,36,20,num,ALIGN_CENTER,4,15);
        if (n<sizeof choices)
            ui_line(p.c,r.x+r.w/2,r.y+r.h/2,r.w-24,68,28,names[n],ALIGN_CENTER,0,15);
    }
    box(p,0,0,MOGO_WIDTH,106,15);
    box(p,0,105,MOGO_WIDTH,1,11);
    ui_line(p.c,342,38,404,48,30,T("九宫格翻页","Tap grid"),ALIGN_CENTER,0,15);
    ui_line(p.c,342,80,404,32,18,T("点选区域，设置它的功能","Tap a cell to set its action"),ALIGN_CENTER,5,15);
    ui_line(p.c,74,50,108,64,25,T("取消","Cancel"),ALIGN_CENTER,0,15);
    rounded(p,556,18,108,64,16,0);
    ui_line(p.c,610,50,100,56,25,T("保存","Save"),ALIGN_CENTER,15,0);
    if (selected>=0 && selected<9) {
        rounded(p,12,494,660,722,26,0);
        rounded(p,14,496,656,718,24,15);
        rc_icon(p,RC_ICON_LEFT,66,556,15);
        char title[48];
        snprintf(title,sizeof title,T("区域 %d 的功能","Cell %d action"),selected+1);
        ui_line(p.c,140,556,480,64,30,title,ALIGN_LEFT,0,15);
        unsigned cur=choice(s->draft.cells[selected]);
        for (unsigned i=0;i<sizeof choices;i++) {
            mogo_rect_t r=grid_option_rect(i);
            bool active=i==cur;
            rounded(p,r.x,r.y,r.w,r.h,18,active?0:8);
            if (!active) rounded(p,r.x+2,r.y+2,r.w-4,r.h-4,16,14);
            ui_line(p.c,r.x+r.w/2,r.y+r.h/2,r.w-24,68,26,names[i],ALIGN_CENTER,active?15:0,active?0:14);
        }
    }
}

static int toc_px(int base_px,int cap_px)
{
    unsigned pct=ui_zoom();
    if (pct<100) pct=100;
    if (pct>130) pct=130;
    int px=(base_px*(int)pct+50)/100;
    return (cap_px>0 && px>cap_px)?cap_px:px;
}
static void toc_one_line(char *dst,size_t cap,const char *src)
{
    if (!cap) return;
    size_t out=0;
    bool gap=false;
    for (const unsigned char *p=(const unsigned char *)(src?src:"");*p && out+1<cap;) {
        unsigned char c=*p;
        if (c<=0x20 || c==0x7f) { gap=out!=0; ++p; continue; }
        if (gap && out+2<cap) dst[out++]=' ';
        gap=false;
        int bytes=c<0x80?1:c>=0xf0?4:c>=0xe0?3:c>=0xc0?2:1;
        if (out+(size_t)bytes>=cap) break;
        for (int i=0;i<bytes && *p;++i) dst[out++]=(char)*p++;
    }
    while (out && dst[out-1]==' ') --out;
    dst[out]=0;
}
static void toc_ios_card(painter_t p,mogo_rect_t r,int radius,bool strong)
{
    rounded(p,r.x,r.y,r.w,r.h,radius,strong?2:8);
    if (r.w>2 && r.h>2) rounded(p,r.x+1,r.y+1,r.w-2,r.h-2,radius>1?radius-1:0,strong?4:11);
    if (r.w>4 && r.h>4) rounded(p,r.x+2,r.y+2,r.w-4,r.h-4,radius>2?radius-2:0,15);
}
static void toc_ios_pill(painter_t p,mogo_rect_t r,const char *text,int px,bool primary)
{
    int rad=r.h>=44?20:r.h/2;
    rounded(p,r.x,r.y,r.w,r.h,rad,primary?1:8);
    if (r.w>2 && r.h>2) rounded(p,r.x+1,r.y+1,r.w-2,r.h-2,rad>1?rad-1:0,primary?3:11);
    if (r.w>4 && r.h>4) rounded(p,r.x+2,r.y+2,r.w-4,r.h-4,rad>2?rad-2:0,15);
    ui_line_px(p.c,r.x+r.w/2,r.y+r.h/2,r.w-20,r.h-12,px,text,ALIGN_CENTER,0,15,primary?UI_BOLD:UI_FIT);
}
static void toc_stepper(painter_t p,mogo_rect_t r,const char *sym)
{
    rounded(p,r.x,r.y,r.w,r.h,16,8);
    rounded(p,r.x+1,r.y+1,r.w-2,r.h-2,15,11);
    rounded(p,r.x+2,r.y+2,r.w-4,r.h-4,14,15);
    ui_line_px(p.c,r.x+r.w/2,r.y+r.h/2,r.w-12,r.h-10,30,sym,ALIGN_CENTER,0,15,UI_FIT);
}
static void toc_chevron(painter_t p,int cx,int cy,int dir,int half,int ink)
{
    /* Crisp thin-line chevron matching E4P Lucide arrows (dir: -1 left, 1 right, 0 down). */
    for (int i=-half;i<=half;i++) {
        int a=abs(i);
        if (!dir) {
            box(p,cx+i,cy+half/2-a,2,2,ink);
        } else {
            int ox=dir*(half/2-a);
            box(p,cx+ox,cy+i,2,2,ink);
        }
    }
}
static void toc_pager_btn(painter_t p,mogo_rect_t r,int dir,bool dbl,bool enabled)
{
    int ink=enabled?0:11;
    rounded(p,r.x,r.y,r.w,r.h,14,enabled?4:12);
    if (enabled) rounded(p,r.x+2,r.y+2,r.w-4,r.h-4,12,15);
    else rounded(p,r.x+1,r.y+1,r.w-2,r.h-2,13,15);
    int cx=r.x+r.w/2,cy=r.y+r.h/2;
    if (dbl) {
        toc_chevron(p,cx-6,cy,dir,7,ink);
        toc_chevron(p,cx+6,cy,dir,7,ink);
    } else toc_chevron(p,cx,cy,dir,7,ink);
}
static void toc_bookmark_icon(painter_t p,int cx,int cy,bool current,int ink,int bg)
{
    /* Crisp outline bookmark matching E4P UI_ICON_BOOKMARK / UI_ICON_BOOKMARK_CHECK. */
    box(p,cx-8,cy-11,16,2,ink);
    box(p,cx-8,cy-11,2,22,ink);
    box(p,cx+6,cy-11,2,22,ink);
    for (int i=0;i<=8;i++) {
        box(p,cx-8+i,cy+11-i/2-1,2,2,ink);
        box(p,cx+6-i,cy+11-i/2-1,2,2,ink);
    }
    if (current) {
        for (int i=0;i<3;i++) box(p,cx-4+i,cy-2+i,2,2,ink);
        for (int i=0;i<5;i++) box(p,cx-1+i,cy-i,2,2,ink);
    }
    (void)bg;
}
static void toc_empty_card(painter_t p,int kind,const char *title,const char *sub)
{
    toc_ios_card(p,(mogo_rect_t){36,282,612,774},26,false);
    int cx=MOGO_WIDTH/2,by=282+276;
    rounded(p,cx-41,by-41,82,82,22,14);
    if (kind==1) {
        toc_bookmark_icon(p,cx,by,false,4,14);
    } else if (kind==2) {
        box(p,cx-16,by-12,32,3,4);
        box(p,cx-16,by-2,24,3,4);
        box(p,cx-16,by+8,28,3,4);
    } else {
        /* Open book emblem */
        rounded(p,cx-18,by-13,17,26,3,4); rounded(p,cx-16,by-11,13,22,2,14);
        rounded(p,cx+1,by-13,17,26,3,4); rounded(p,cx+3,by-11,13,22,2,14);
    }
    ui_line_px(p.c,cx,by+82,520,40,toc_px(27,31),title,ALIGN_CENTER,0,15,UI_BOLD|UI_VALUE);
    if (sub && *sub)
        ui_line_px(p.c,cx,by+128,520,34,toc_px(20,24),sub,ALIGN_CENTER,5,15,UI_VALUE);
}
static void toc_quote_two_lines(painter_t p,mogo_rect_t r,int px,const char *raw)
{
    char sample[256];
    toc_one_line(sample,sizeof sample,raw);
    if (!sample[0]) return;
    char line1[256]={0},line2[256]={0};
    size_t total=strlen(sample),pos=0;
    while (pos<total) {
        unsigned char c=(unsigned char)sample[pos];
        size_t step=c<0x80?1:c>=0xf0?4:c>=0xe0?3:c>=0xc0?2:1;
        if (pos+step>total) step=total-pos;
        char probe[256];
        size_t cur=strlen(line1);
        if (cur+step>=sizeof probe) break;
        memcpy(probe,line1,cur);
        memcpy(probe+cur,sample+pos,step);
        probe[cur+step]=0;
        if (cur>0 && ui_fixed_run(NULL,0,0,px,probe,0,15,false)>r.w) break;
        memcpy(line1,probe,cur+step+1);
        pos+=step;
    }
    while (pos<total && sample[pos]==' ') ++pos;
    if (pos>=total) {
        ui_line_px(p.c,r.x,r.y+r.h/2,r.w,r.h,px,line1,ALIGN_LEFT,0,15,UI_VALUE);
        return;
    }
    size_t rest=total-pos;
    if (rest>=sizeof line2) {
        rest=sizeof line2-1;
        while (rest && ((unsigned char)sample[pos+rest]&0xc0)==0x80) --rest;
    }
    memcpy(line2,sample+pos,rest);
    line2[rest]=0;
    int half=r.h/2;
    ui_line_px(p.c,r.x,r.y+half/2+2,r.w,half,px,line1,ALIGN_LEFT,0,15,UI_VALUE);
    ui_line_px(p.c,r.x,r.y+half+half/2-2,r.w,half,px,line2,ALIGN_LEFT,0,15,UI_VALUE);
}
static void check_circle(painter_t p,int cx,int cy,bool checked) {
    rounded(p,cx-15,cy-15,30,30,15,0);
    rounded(p,cx-13,cy-13,26,26,13,checked?0:15);
    if (checked) {
        for (int i=0;i<5;i++) box(p,cx-5+i,cy+i-1,2,2,15);
        for (int i=0;i<8;i++) box(p,cx-1+i,cy+3-i,2,2,15);
    }
}
unsigned rc_jump_page(unsigned pct,unsigned pages)
{
    if (!pages || !pct) return 0;
    return pct>=100?pages-1:(pct*pages+99)/100-1;
}
static void draw_jump_dynamic(painter_t p,const rc_state_t *s,const rc_view_t *v,bool dragging)
{
    char buf[128];
    box(p,182,487,320,60,15);
    snprintf(buf,sizeof buf,"%u%%",s->percent);
    ui_line_px(p.c,342,517,320,60,52,buf,ALIGN_CENTER,0,15,UI_BOLD);
    box(p,70,590,544,44,15);
    rounded(p,92,608,500,8,4,12);
    if (dragging) box(p,96,611,492,2,7);
    int w=5*(int)s->percent;
    if (w) rounded(p,92,608,w,8,w<8?0:4,2);
    rounded(p,70+w,590,44,44,22,0);
    rounded(p,71+w,591,42,42,21,4);
    rounded(p,72+w,592,40,40,20,15);
    /* Pure white rounded preview card with 0x90 border matching E4P book_toc_render_jump. */
    rounded(p,74,706,536,92,18,9);
    rounded(p,75,707,534,90,17,15);
    if (s->panel==RC_PAGE_JUMP) {
        unsigned pages=v->visible?(v->visible+RC_TOC_ROWS-1)/RC_TOC_ROWS:1;
        unsigned target=rc_jump_page(s->percent,pages);
        unsigned first=target*RC_TOC_ROWS+1;
        unsigned last=first+RC_TOC_ROWS-1;
        if (last>v->visible) last=v->visible;
        ui_line_px(p.c,96,732,492,28,20,T("目标位置","Destination"),ALIGN_LEFT,5,15,UI_VALUE);
        if (v->visible)
            snprintf(buf,sizeof buf,T("约第 %u / %u 页 · 第 %u～%u 节","Page %u / %u · #%u-%u"),
                     target+1,pages,first,last);
        else snprintf(buf,sizeof buf,"%s",T("这本书没有可用目录","No contents available"));
        ui_line_px(p.c,96,768,492,36,24,buf,ALIGN_LEFT,0,15,UI_BOLD|UI_VALUE);
    } else {
        snprintf(buf,sizeof buf,T("第 %u / %u 节","Section %u / %u"),v->target+1,v->chapters);
        ui_line_px(p.c,96,732,492,28,20,buf,ALIGN_LEFT,5,15,UI_VALUE);
        char clean[160];
        toc_one_line(clean,sizeof clean,v->preview?v->preview:"");
        if (!clean[0]) snprintf(clean,sizeof clean,T("第 %u 节","Section %u"),v->target+1);
        ui_line_px(p.c,96,768,492,36,24,clean,ALIGN_LEFT,0,15,UI_BOLD|UI_VALUE);
    }
}
void rc_jump_drag_preview(mogo_canvas_t *c,const rc_state_t *s,const rc_view_t *v,mogo_glyph_fn draw)
{
    painter_t p={c,draw};
    draw_jump_dynamic(p,s,v,true);
}
void rc_jump_preview(mogo_canvas_t *c,const rc_state_t *s,const rc_view_t *v,mogo_glyph_fn draw)
{
    painter_t p={c,draw};
    char buf[16];
    toc_ios_card(p,(mogo_rect_t){44,344,596,560},26,true);
    ui_line_px(p.c,342,396,528,48,30,s->panel==RC_PAGE_JUMP?T("跳到目录位置","Contents page"):T("跳到阅读进度","Book progress"),
               ALIGN_CENTER,0,15,UI_BOLD);
    ui_line_px(p.c,342,444,534,34,21,T("拖动或微调百分比，先预览目标位置","Drag to preview the destination"),
               ALIGN_CENTER,5,15,UI_FIT);
    toc_stepper(p,(mogo_rect_t){92,488,72,58},"−");
    toc_stepper(p,(mogo_rect_t){520,488,72,58},"+");
    for (int i=0;i<=4;i++) {
        snprintf(buf,sizeof buf,"%d%%",25*i);
        ui_line_px(p.c,92+i*125,662,96,30,20,buf,ALIGN_CENTER,5,15,UI_FIT);
    }
    draw_jump_dynamic(p,s,v,false);
    toc_ios_pill(p,(mogo_rect_t){74,822,258,60},T("取消","Cancel"),25,false);
    toc_ios_pill(p,(mogo_rect_t){352,822,258,60},T("确认跳转","Confirm"),25,true);
}
static void contents(painter_t p,const rc_state_t *s,const rc_view_t *v)
{
    bool hl=rc_highlights(s->panel),marks=rc_marks(s->panel)||hl,edit=marks && s->panel!=RC_MARKS && s->panel!=RC_HL;
    unsigned count=marks?v->mark_count:v->visible;
    unsigned rows=rc_rows(s->panel),step=hl?(edit?170:154):edit?114:marks?110:86;
    unsigned n=count>s->first?count-s->first:0;
    if (n>rows) n=rows;
    char buf[160];
    box(p,0,0,MOGO_WIDTH,MOGO_HEIGHT,15);
    page_back_icon(p.c);
    char hdr[160];
    toc_one_line(hdr,sizeof hdr,v->book_title && *v->book_title?v->book_title:T("当前书籍","Current book"));
    if (!hdr[0]) snprintf(hdr,sizeof hdr,"%s",T("当前书籍","Current book"));
    ui_line_px(p.c,136+376/2,114,376,52,toc_px(29,34),hdr,ALIGN_CENTER,0,15,UI_BOLD|UI_VALUE);
    int btn_px=toc_px(22,26);
    if (!marks) {
        mogo_rect_t rb={524,88,124,52};
        rounded(p,rb.x,rb.y,rb.w,rb.h,26,8);
        rounded(p,rb.x+1,rb.y+1,rb.w-2,rb.h-2,25,11);
        rounded(p,rb.x+2,rb.y+2,rb.w-4,rb.h-4,24,15);
        snprintf(buf,sizeof buf,"%u%%",v->book_progress>100?100u:v->book_progress);
        ui_line_px(p.c,rb.x+rb.w/2-10,rb.y+rb.h/2,84,40,btn_px,buf,ALIGN_CENTER,0,15,UI_BOLD);
        toc_chevron(p,rb.x+rb.w-22,rb.y+rb.h/2,1,6,4);
    } else if (count && !v->marks_error) {
        toc_ios_pill(p,(mogo_rect_t){524,88,124,52},edit?T("完成","Done"):T("管理","Edit"),btn_px,edit);
    }
    /* Three-segment iOS pill bar at y=160..224 matching E4P toc_draw_segmented_bar. */
    rounded(p,36,160,612,64,20,9);
    rounded(p,37,161,610,62,19,12);
    int active_tab=hl?2:marks?1:0;
    const char *tab_names[3]={T("目录","Chapters"),T("书签","Bookmarks"),T("划线","Highlights")};
    int seg_px=toc_px(24,28);
    for (int i=0;i<3;i++) {
        int fit=ui_fit_px(seg_px,180,44,tab_names[i]);
        if (fit>0 && fit<seg_px) seg_px=fit;
    }
    for (int i=0;i<3;i++) {
        mogo_rect_t seg={36+5+i*202,165,198,54};
        if (i==active_tab) {
            rounded(p,seg.x,seg.y,seg.w,seg.h,15,2);
            rounded(p,seg.x+1,seg.y+1,seg.w-2,seg.h-2,14,4);
            rounded(p,seg.x+2,seg.y+2,seg.w-4,seg.h-4,13,15);
            ui_line_px(p.c,seg.x+seg.w/2,seg.y+seg.h/2,184,44,seg_px,tab_names[i],ALIGN_CENTER,0,15,UI_BOLD);
        } else {
            ui_line_px(p.c,seg.x+seg.w/2,seg.y+seg.h/2,184,44,seg_px,tab_names[i],ALIGN_CENTER,0,12,UI_FIT);
        }
    }
    int sub_px=toc_px(20,24);
    if (edit) snprintf(buf,sizeof buf,T("已选 %u / %u 条","%u / %u selected"),v->selected_count,count);
    else if (hl) snprintf(buf,sizeof buf,v->marks_error?T("划线读取失败","Cannot read highlights"):T("共 %u 条划线","%u highlights"),count);
    else if (marks) snprintf(buf,sizeof buf,v->marks_error?T("书签读取失败","Cannot read bookmarks"):T("共 %u 条书签","%u bookmarks"),count);
    else snprintf(buf,sizeof buf,T("共 %u 节","%u entries"),v->toc_total);
    ui_line_px(p.c,48,256,300,36,sub_px,buf,ALIGN_LEFT,5,15,UI_FIT);
    buf[0]=0;
    if (marks) {
        if (!v->marks_error && (edit || count))
            snprintf(buf,sizeof buf,"%s",edit?T("点按条目多选","Tap to select"):
                     hl?T("点按直跳正文","Tap to jump"):T("按保存时间倒序","Newest first"));
    } else snprintf(buf,sizeof buf,T("已读 %u%%","Read %u%%"),v->book_progress>100?100u:v->book_progress);
    if (buf[0]) ui_line_px(p.c,636,256,280,36,sub_px,buf,ALIGN_RIGHT,5,15,UI_FIT);

    if (!n || (marks && v->marks_error)) {
        if (hl) toc_empty_card(p,2,v->marks_error?T("划线读取失败","Cannot read highlights"):T("还没有保存划线","No highlights yet"),
                               v->marks_error?"":T("在正文长按拖动即可划线或写注释","Hold and drag in text to highlight or add a note"));
        else if (marks) toc_empty_card(p,1,v->marks_error?T("书签读取失败","Cannot read bookmarks"):T("还没有保存书签","No bookmarks yet"),
                                       v->marks_error?"":T("阅读时点按底部工具栏“书签”即可保存当前位置","Tap Mark in the reader toolbar to save this page"));
        else toc_empty_card(p,0,T("这本书没有可用目录","No contents available"),"");
    } else {
        toc_ios_card(p,(mogo_rect_t){36,282,612,(int)(n*step)},26,false);
    }

    int num_px=toc_px(19,23),ch_px=toc_px(25,30),bm_px=toc_px(24,29),meta_px=toc_px(19,23);
    int quote_px=toc_px(23,27),hl_meta_px=toc_px(19,22);
    for (unsigned i=0;i<n && !(marks && v->marks_error);i++) {
        int y=282+(int)(i*step),cy=y+(int)step/2;
        if (hl) {
            const char *quote=v->marks[i].quote,*note=v->marks[i].note,*title=v->marks[i].title;
            bool has_note=note && *note;
            if (i) box(p,60,y,564,1,9);
            rounded(p,60,y+22,4,(int)step-44,2,has_note?0:8);
            int text_x=80,text_w=(648-(edit?76:54))-text_x;
            if (text_w<120) text_w=120;
            toc_quote_two_lines(p,(mogo_rect_t){text_x,y+16,text_w,(int)step-66},quote_px,quote);
            char meta[160]="";
            if (has_note) {
                char clean_note[140];
                toc_one_line(clean_note,sizeof clean_note,note);
                snprintf(meta,sizeof meta,"%s：%s",T("注释","Note"),clean_note);
            } else if (title && *title) {
                toc_one_line(meta,sizeof meta,title);
            } else {
                snprintf(meta,sizeof meta,T("第 %u 章","Chapter %u"),v->marks[i].chapter+1u);
            }
            ui_line_px(p.c,text_x,y+(int)step-28,text_w,32,hl_meta_px,meta,ALIGN_LEFT,has_note?2:5,15,UI_VALUE);
            if (edit) check_circle(p,609,cy,v->marks[i].selected);
            else toc_chevron(p,618,cy,1,7,7);
            continue;
        }
        if (marks) {
            if (i) box(p,128,y,496,1,9);
            bool current=v->marks[i].current,checked=v->marks[i].selected;
            if (current) rounded(p,38,y+22,6,(int)step-44,3,0);
            rounded(p,60,cy-24,48,48,14,12);
            toc_bookmark_icon(p,84,cy,current,0,12);
            snprintf(buf,sizeof buf,T("章节 %u","Section %u"),v->marks[i].chapter+1);
            int right_lim=648-(edit?76:54);
            int where_w=ui_fixed_run(NULL,0,0,meta_px,buf,5,15,false);
            if (where_w>180) where_w=180;
            int text_x=126,title_w=right_lim-where_w-14-text_x;
            if (title_w<80) title_w=80;
            char clean[160];
            toc_one_line(clean,sizeof clean,v->marks[i].title?v->marks[i].title:buf);
            int top_cy=y+14+((int)step/2-12)/2;
            ui_line_px(p.c,text_x,top_cy,title_w,(int)step/2-12,bm_px,clean,ALIGN_LEFT,0,15,
                       UI_VALUE|(current?UI_BOLD:0));
            ui_line_px(p.c,right_lim,top_cy,where_w+4,30,meta_px,buf,ALIGN_RIGHT,5,15,UI_FIT);
            const char *sub=edit?(checked?T("已选中","Selected"):T("点按选择","Tap to select")):
                (current?T("当前阅读位置","Current position"):T("点按跳转到此处","Tap to go here"));
            ui_line_px(p.c,text_x,y+(int)step/2+((int)step/2-16)/2,right_lim-text_x,34,meta_px,sub,
                       ALIGN_LEFT,current?0:6,15,UI_FIT);
            if (edit) check_circle(p,609,cy,checked);
            else toc_chevron(p,618,cy,1,7,7);
            continue;
        }
        int indent=rc_indent(v->entries[i].level);
        if (i) box(p,60+indent,y,564-indent,1,9);
        bool parent=v->entries[i].parent;
        unsigned index=v->entries[i].chapter;
        bool selected=index==v->chapter;
        if (selected) {
            rounded(p,38,y+18,6,50,3,0);
            rounded(p,611,cy-7,14,14,7,0);
        } else toc_chevron(p,618,cy,1,6,7);
        if (parent) toc_chevron(p,68+indent,cy,v->entries[i].closed?1:0,7,0);
        int num_x=36+indent+(parent?56:24);
        snprintf(buf,sizeof buf,"%02u",index+1);
        int nw=ui_line_px(p.c,num_x,cy,96,44,num_px,buf,ALIGN_LEFT,selected?0:6,15,selected?UI_BOLD:UI_FIT);
        int text_x=num_x+(nw+12>44?nw+12:44);
        int text_w=(648-52)-text_x;
        if (text_w<80) text_w=80;
        char clean[160];
        toc_one_line(clean,sizeof clean,v->entries[i].title?v->entries[i].title:"");
        if (!clean[0]) snprintf(clean,sizeof clean,T("第 %u 节","Section %u"),index+1);
        ui_line_px(p.c,text_x,cy,text_w,(int)step-20,ch_px,clean,ALIGN_LEFT,0,15,
                   UI_VALUE|(selected?UI_BOLD:0));
    }
    if (edit && n && !v->marks_error) {
        int epx=toc_px(23,27);
        toc_ios_pill(p,(mogo_rect_t){36,986,280,64},T("全选本页","Select page"),epx,false);
        snprintf(buf,sizeof buf,T("删除已选 · %u","Delete · %u"),v->selected_count);
        toc_ios_pill(p,(mogo_rect_t){332,986,316,64},buf,epx,v->selected_count>0);
    }
    unsigned pages=count?(count+rows-1)/rows:1;
    bool has_prev=s->first>0,has_next=s->first+rows<count;
    if (!marks) {
        toc_pager_btn(p,(mogo_rect_t){36,1076,86,60},-1,true,has_prev);
        toc_pager_btn(p,(mogo_rect_t){134,1076,98,60},-1,false,has_prev);
        snprintf(buf,sizeof buf,"%u / %u",s->first/rows+1,pages);
        toc_ios_pill(p,(mogo_rect_t){244,1076,196,60},buf,toc_px(23,27),true);
        toc_pager_btn(p,(mogo_rect_t){452,1076,98,60},1,false,has_next);
        toc_pager_btn(p,(mogo_rect_t){562,1076,86,60},1,true,has_next);
    } else if (n && !v->marks_error) {
        toc_pager_btn(p,(mogo_rect_t){36,1076,116,60},-1,false,has_prev);
        toc_pager_btn(p,(mogo_rect_t){532,1076,116,60},1,false,has_next);
        snprintf(buf,sizeof buf,"%u / %u",s->first/rows+1,pages);
        ui_line_px(p.c,342,1106,200,44,toc_px(22,26),buf,ALIGN_CENTER,0,15,UI_BOLD);
    }
    /* Active 34x10 pill dot + two 10x10 dots at y=1168 matching E4P TOC_DOT_Y. */
    int dx=303;
    for (int i=0;i<3;i++) {
        int dw=i==active_tab?34:10;
        rounded(p,dx,1168,dw,10,5,i==active_tab?0:11);
        dx+=dw+12;
    }
    if (s->panel==RC_MARK_CONFIRM || s->panel==RC_HL_CONFIRM) {
        toc_ios_card(p,(mogo_rect_t){52,456,580,272},26,true);
        snprintf(buf,sizeof buf,hl?T("删除选中的 %u 条划线？","Delete %u highlights?"):T("删除选中的 %u 条书签？","Delete %u bookmarks?"),v->selected_count);
        ui_line_px(p.c,342,524,520,44,28,buf,ALIGN_CENTER,0,15,UI_BOLD);
        ui_line_px(p.c,342,576,514,34,20,hl?T("删除后关联注释将一并清除，且无法恢复","Notes will be deleted too"):T("只删除书签，不影响阅读进度","Reading progress is kept"),ALIGN_CENTER,5,15,UI_FIT);
        toc_ios_pill(p,(mogo_rect_t){80,640,252,60},T("取消","Cancel"),25,false);
        toc_ios_pill(p,(mogo_rect_t){352,640,252,60},T("确认删除","Delete"),25,true);
    }
    if (rc_jumping(s->panel)) rc_jump_preview(p.c,s,v,p.draw);
}

static void draw_builtin_swatch(painter_t p,mogo_rect_t r,unsigned kind) {
    rounded(p,r.x,r.y,r.w,r.h,8,9);
    rounded(p,r.x+1,r.y+1,r.w-2,r.h-2,7,15);
    if (kind==PAPER_GRID) {
        for (int gx=r.x+12;gx<r.x+r.w-4;gx+=12)
            for (int gy=r.y+6;gy<r.y+r.h-4;gy+=3) mogo_pixel(p.c,gx,gy,6);
        for (int gy=r.y+12;gy<r.y+r.h-4;gy+=12)
            for (int gx=r.x+6;gx<r.x+r.w-4;gx+=3) mogo_pixel(p.c,gx,gy,6);
    } else if (kind==PAPER_DOTS) {
        for (int gy=r.y+12;gy<r.y+r.h-6;gy+=14)
            for (int gx=r.x+12;gx<r.x+r.w-6;gx+=14) box(p,gx,gy,3,3,4);
    }
    for (int i=0;i<4;i++) box(p,r.x+10,r.y+18+i*16,r.w-20-(i==3?14:0),3,3);
}

static void draw_thumb_4bpp(mogo_canvas_t *c,mogo_rect_t dst,const uint8_t *pix,unsigned w,unsigned h) {
    if (!pix || !w || !h) {
        mogo_fill(c,dst,14);
        return;
    }
    unsigned lim_y=h<(unsigned)dst.h?h:(unsigned)dst.h;
    unsigned lim_x=w<(unsigned)dst.w?w:(unsigned)dst.w;
    for (unsigned y=0;y<lim_y;y++) {
        for (unsigned x=0;x<lim_x;x++) {
            unsigned idx=y*w+x;
            uint8_t byte=pix[idx>>1];
            uint8_t g=(idx&1)?(byte>>4):(byte&15);
            mogo_pixel(c,dst.x+(int)x,dst.y+(int)y,g);
        }
    }
}

static void more(painter_t p,const rc_state_t *s,const rc_view_t *v)
{
    bool stats=s->panel==RC_STATS,days=s->panel==RC_DAYS,paper=s->panel==RC_PAPER;
    int top=stats?768:days?584:paper?560:708;
    const char *title=stats?T("阅读统计","Reading stats"):days?T("最近 30 天","Last 30 days"):
                      paper?T("阅读背景","Paper"):T("更多","More");
    rc_sheet(p,top,title,!days);
    if (days) rc_icon(p,RC_ICON_DOWN,64,top+57,15);
    char buf[80];
    const char *styles[]={T("纯白","White"),T("方格","Grid"),T("点阵","Dots")};
    const char *subs[]={T("默认白底","Plain"),T("经典方格","Grid"),T("棋盘点阵","Dots")};
    if (paper) {
        const char *summary=v->bg.active_name && *v->bg.active_name?v->bg.active_name:styles[v->paper<3?v->paper:0];
        ui_line(p.c,648,top+57,154,44,20,summary,ALIGN_RIGHT,5,15);
        bool custom_active=v->bg.active_name && *v->bg.active_name;
        for (unsigned i=0;i<3;i++) {
            int x=36+210*(int)i;
            bool active=!custom_active && v->paper==i;
            int b=active?3:1;
            rounded(p,x,664,192,114,14,active?0:9);
            rounded(p,x+b,664+b,192-2*b,114-2*b,14-b,15);
            draw_builtin_swatch(p,(mogo_rect_t){x+14,677,60,88},i);
            ui_line(p.c,x+84,703,96,34,24,styles[i],ALIGN_LEFT,0,15);
            ui_line(p.c,x+84,740,96,28,17,subs[i],ALIGN_LEFT,5,15);
            if (active) rc_check_badge(p,x+174,682);
        }
        if (!v->bg.offline && v->bg.count)
            snprintf(buf,sizeof buf,T("自定义图片 · %u 张","Custom · %u"),v->bg.count);
        else snprintf(buf,sizeof buf,"%s",T("自定义图片","Custom images"));
        ui_line(p.c,36,818,232,36,23,buf,ALIGN_LEFT,0,15);
        if (!v->bg.offline) {
            int b=v->bg.show_all?2:1;
            rounded(p,276,795,164,46,10,v->bg.show_all?0:7);
            rounded(p,276+b,795+b,164-2*b,46-2*b,10-b,15);
            ui_line(p.c,358,818,148,38,20,v->bg.show_all?T("全部图片","All images"):T("背景目录","Backgrounds"),ALIGN_CENTER,0,15);
        }
        if (!v->bg.offline && v->bg.count) {
            unsigned pages=v->bg.pages?v->bg.pages:1;
            rounded(p,452,794,56,48,10,10); rounded(p,453,795,54,46,9,15);
            rounded(p,592,794,56,48,10,10); rounded(p,593,795,54,46,9,15);
            rc_icon(p,RC_ICON_LEFT,480,818,v->bg.page?15:11);
            rc_icon(p,RC_ICON_RIGHT,620,818,v->bg.page+1<pages?15:11);
            snprintf(buf,sizeof buf,"%u/%u",v->bg.page+1,pages);
            ui_line(p.c,550,818,80,38,20,buf,ALIGN_CENTER,0,15);
        }
        if (v->bg.notice && *v->bg.notice) {
            rounded(p,40,859,8,8,4,0);
            ui_line(p.c,56,863,592,26,18,v->bg.notice,ALIGN_LEFT,0,15);
        } else {
            const char *hint=v->bg.offline?T("请插入 TF 卡以使用自定义图片","Insert TF card for custom images"):
                v->bg.count?T("点选即用 · 轻点上方正文收起","Tap to apply · Tap text to close"):
                v->bg.show_all?T("可将 JPG / PNG 放入 TF 卡 pictures 文件夹","Place JPG/PNG in /pictures"):
                T("将图片放入 pictures/backgrounds，或切全部图片","Put images in pictures/backgrounds");
            ui_line(p.c,36,863,612,26,18,hint,ALIGN_LEFT,5,15);
        }
        if (v->bg.offline || !v->bg.count) {
            rounded(p,36,892,612,224,18,9);
            rounded(p,37,893,610,222,17,14);
            ui_line(p.c,342,974,564,40,25,v->bg.offline?T("TF 卡未插入","No TF card"):T("暂无自定义图片","No custom images"),ALIGN_CENTER,0,14);
            ui_line(p.c,342,1029,564,38,19,v->bg.offline?T("内置纯白、方格与点阵背景仍可正常使用","Built-in white, grid and dots remain available"):
                v->bg.show_all?T("请将 JPG / PNG 放入 TF 卡 pictures 文件夹","Copy JPG or PNG into /pictures"):
                T("请放入 pictures/backgrounds，或点击上方切全部图片","Copy into pictures/backgrounds or switch to All"),ALIGN_CENTER,5,14);
        } else {
            for (int slot=0;slot<3;slot++) {
                if (!v->bg.items[slot].name) break;
                int x=36+slot*210,y=884;
                bool active=v->bg.items[slot].active;
                int b=active?3:1;
                rounded(p,x+24,y+4,144,250,6,active?0:9);
                rounded(p,x+24+b,y+4+b,144-2*b,250-2*b,6-b,15);
                draw_thumb_4bpp(p.c,(mogo_rect_t){x+28,y+8,136,242},v->bg.items[slot].pixels,v->bg.items[slot].w,v->bg.items[slot].h);
                if (active) rc_check_badge(p,x+150,y+22);
                ui_line_px(p.c,x+96,y+278,184,38,ui_px(20),v->bg.items[slot].name,ALIGN_CENTER,0,15,UI_VALUE);
            }
        }
        return;
    }
    if (days) {
        if (!v->days_valid) {
            ui_line(p.c,342,840,570,40,26,v->days_error?T("无法读取统计，原记录已保留","Cannot load statistics. Original kept."):
                  T("请先完成日期与时间设置","Set the date and time first"),ALIGN_CENTER,0,15);
            if (!v->days_error)
                ui_line(p.c,342,892,570,36,20,T("完成对时后开始记录每天的阅读时长","Daily reading is recorded after time sync"),ALIGN_CENTER,5,15);
            return;
        }
        uint64_t sum=0;
        uint32_t maximum=0;
        for (int i=0;i<30;i++) {
            sum+=v->days[i];
            if (v->days[i]>maximum) maximum=v->days[i];
        }
        snprintf(buf,sizeof buf,T("累计 %u 小时 %u 分钟","Total %u h %u min"),(unsigned)(sum/3600),(unsigned)(sum/60%60));
        ui_line(p.c,342,696,606,44,28,buf,ALIGN_CENTER,0,15);
        box(p,42,1022,600,1,11);
        for (int i=0;i<30;i++) if (v->days[i]) {
            int h=(int)((uint64_t)v->days[i]*250/maximum);
            if (h<5) h=5;
            rounded(p,47+i*20,1022-h,10,h,h<10?2:5,3);
        }
        ui_line(p.c,42,1064,170,34,19,T("30 天前","30 days ago"),ALIGN_LEFT,5,15);
        ui_line(p.c,642,1064,140,34,19,T("今天","Today"),ALIGN_RIGHT,5,15);
        return;
    }
    if (stats) {
        const char *names[]={T("阅读进度","Progress"),T("本次阅读","Session"),T("翻页","Turns")};
        for (unsigned i=0;i<3;i++) {
            int x=114+(int)i*228;
            if (i==0) snprintf(buf,sizeof buf,"%u%%",v->book_progress);
            else if (i==1) snprintf(buf,sizeof buf,T("%u 分钟","%u min"),v->minutes);
            else snprintf(buf,sizeof buf,T("%u 次","%u"),v->turns);
            ui_line(p.c,x,886,200,48,33,buf,ALIGN_CENTER,0,15);
            ui_line(p.c,x,938,200,32,20,names[i],ALIGN_CENTER,4,15);
            if (i<2) box(p,x+114,867,1,74,12);
        }
        ui_line(p.c,54,983,168,34,21,T("本书进度","This book"),ALIGN_LEFT,4,15);
        rounded(p,54,1013,576,12,6,13);
        int fw=576*(int)v->book_progress/100;
        if (fw>0) rounded(p,54,1013,fw,12,fw<12?0:6,4);
        if (v->page_total && v->page_cur) {
            snprintf(buf,sizeof buf,T("第 %u 页","Page %u"),v->page_cur);
            ui_line(p.c,54,1052,208,32,20,buf,ALIGN_LEFT,5,15);
            snprintf(buf,sizeof buf,T("共 %u 页","%u pages"),v->page_total);
            ui_line(p.c,630,1052,208,32,20,buf,ALIGN_RIGHT,5,15);
        } else {
            snprintf(buf,sizeof buf,T("第 %u 节","Section %u"),v->chapter+1);
            ui_line(p.c,54,1052,208,32,20,buf,ALIGN_LEFT,5,15);
            snprintf(buf,sizeof buf,T("共 %u 节","%u sections"),v->chapters);
            ui_line(p.c,630,1052,208,32,20,buf,ALIGN_RIGHT,5,15);
        }
        snprintf(buf,sizeof buf,T("查看书签 · %u","Bookmarks · %u"),v->mark_count);
        rounded(p,36,1087,294,78,20,6); rounded(p,38,1089,290,74,18,13);
        ui_line(p.c,183,1126,274,44,24,buf,ALIGN_CENTER,0,13);
        rounded(p,354,1087,294,78,20,6); rounded(p,356,1089,290,74,18,13);
        ui_line(p.c,501,1126,274,44,24,T("最近 30 天","Last 30 days"),ALIGN_CENTER,0,13);
        return;
    }
    const char *bg_name=v->bg.active_name && *v->bg.active_name?v->bg.active_name:styles[v->paper<3?v->paper:0];
    const char *items[]={T("阅读统计","Reading stats"),T("阅读背景","Paper"),T("夜间模式","Night mode"),T("退出阅读","Exit book")};
    const char *values[]={T("时长与翻页","Time and turns"),v->dark?T("夜间暂停","Paused"):bg_name,
                          v->dark?T("开启","On"):T("关闭","Off"),""};
    for (int i=0;i<4;i++) {
        int y=820+96*i,cy=y+44;
        ui_line(p.c,56,cy,244,44,27,items[i],ALIGN_LEFT,0,15);
        if (*values[i]) ui_line(p.c,592,cy,280,44,24,values[i],ALIGN_RIGHT,i==1 && v->dark?6:4,15);
        if (i==1 && v->dark) rc_lock_icon(p,620,cy,3,15);
        else rc_icon(p,RC_ICON_RIGHT,620,cy,15);
        box(p,56,y+87,572,1,10);
    }
}

static void draw_font_pair(painter_t p,int y,int h,const char *title,const char *value,int icon_kind,bool reader_face) {
    int cy=y+h/2;
    ui_line(p.c,56,cy,244,h-16,27,title,ALIGN_LEFT,0,15);
    if (reader_face) ui_line_px(p.c,592,cy,280,h-16,ui_px(24),value,ALIGN_RIGHT,0,15,UI_READER|UI_VALUE);
    else ui_line(p.c,592,cy,280,h-16,24,value,ALIGN_RIGHT,0,15);
    if (icon_kind==1) rc_rotate_icon(p,620,cy,0,15);
    else if (icon_kind==2) rc_lock_icon(p,620,cy,3,15);
    else rc_icon(p,RC_ICON_RIGHT,620,cy,15);
    box(p,56,y+h-1,572,1,10);
}

static void draw_slider_num(painter_t p,unsigned slider,int value,bool english) {
    char val[24];
    mogo_rect_t r=rc_slider_rect(slider);
    int idx=0,stops=(int)slider_stops(slider);
    const char *lo=english?"S":"小",*hi=english?"L":"大";
    int lpx=20,rpx=20;
    if (slider==0) {
        if (value<READER_PX_MIN) value=READER_PX_MIN;
        if (value>READER_PX_MAX) value=READER_PX_MAX;
        snprintf(val,sizeof val,"%d",value);
        idx=value-READER_PX_MIN;
        lo="A"; hi="A"; lpx=20; rpx=31;
    } else if (slider<=4) {
        int maxv=slider<=2?READER_MARGIN_X_MAX:READER_MARGIN_Y_MAX;
        if (value<0) value=0;
        if (value>maxv) value=maxv;
        const char *tag=slider==1?(english?"L":"左"):slider==2?(english?"R":"右"):slider==3?(english?"T":"上"):(english?"B":"下");
        snprintf(val,sizeof val,"%s%d",tag,value);
        idx=value/READER_MARGIN_STEP;
    } else if (slider==5) {
        if (value<READER_LINE_PCT_MIN) value=READER_LINE_PCT_MIN;
        if (value>READER_LINE_PCT_MAX) value=READER_LINE_PCT_MAX;
        snprintf(val,sizeof val,english?"%d%%":"行距%d%%",value-100);
        idx=(value-READER_LINE_PCT_MIN)/READER_LINE_PCT_STEP;
        lo=english?"-":"紧"; hi=english?"+":"松";
    } else if (slider==6) {
        int pi=reader_para_index((unsigned)value);
        if (pi<0) pi=0;
        snprintf(val,sizeof val,english?"P%u%%":"段%u%%",reader_para_pct((unsigned)pi));
        idx=pi;
        lo=english?"-":"紧"; hi=english?"+":"松";
    } else {
        if (value<READER_TRACK_MIN) value=READER_TRACK_MIN;
        if (value>READER_TRACK_MAX) value=READER_TRACK_MAX;
        snprintf(val,sizeof val,english?"%+d":"字距%+d",value);
        idx=value-READER_TRACK_MIN;
        lo=english?"-":"紧"; hi=english?"+":"松";
    }
    rc_pill_slider(p,r,lo,hi,val,idx,stops,lpx,rpx);
}

void rc_slider_preview(mogo_canvas_t *c,unsigned slider,int value,bool english,mogo_glyph_fn draw)
{
    painter_t p={c,draw};
    draw_slider_num(p,slider,value,english);
}

static reader_format_t effective_format(const rc_state_t *s,const rc_view_t *v) {
    reader_format_t f={0};
    if (v->format) f=*v->format;
    else {
        f.size=v->size<3?v->size:1;
        f.spacing=s->prefs.spacing;
        f.margin=s->prefs.margin;
        f.line=v->guide&3;
    }
    if (!f.font_px) reader_format_fill_extended(&f);
    if (!f.title_size) reader_format_fill_display(&f);
    return f;
}

static const char *title_style_name(unsigned style,bool english) {
    const char *zh[READER_TITLE_COUNT]={"中央章徽","边框索引","左锋题签","静页余白","跟随原书","菱形章徽"};
    const char *en[READER_TITLE_COUNT]={"Emblem","Frame","Left mark","Plain","Book","Diamond"};
    if (style>=READER_TITLE_COUNT) style=READER_TITLE_ORIGINAL;
    return english?en[style]:zh[style];
}

static void layout_sheet(painter_t p,const rc_state_t *s,const rc_view_t *v)
{
    reader_format_t f=effective_format(s,v);
    int font_px=(s->dragging && s->slider_drag==1)?s->slider_val:f.font_px;
    rc_sheet(p,LAYOUT_TOP,T("字体与排版","Typography"),true);
    /* Header right Presets pill button. */
    rounded(p,516,LAYOUT_TOP+31,134,52,26,4);
    rounded(p,518,LAYOUT_TOP+33,130,48,24,14);
    rc_copy_icon(p,548,LAYOUT_TOP+57,3,14);
    ui_line(p.c,600,LAYOUT_TOP+57,78,40,22,T("预设","Presets"),ALIGN_CENTER,0,14);
    draw_slider_num(p,0,font_px,v->english);
    char weight_buf[24];
    rc_weight_text(weight_buf,sizeof weight_buf,v->weight,v->english);
    const char *lines[]={T("无","Off"),T("虚线","Dash"),T("点线","Dots"),T("实线","Solid")};
    unsigned aa=v->dark?READER_AA_OFF:f.aa;
    const char *aa_name=aa==READER_AA_WEAK?T("弱","Weak"):aa==READER_AA_OFF?T("关闭","Off"):T("标准","Standard");
    draw_font_pair(p,LAYOUT_LIST_Y+0*LAYOUT_PITCH,LAYOUT_ROW_H,T("阅读字体","Reading font"),v->font_name?v->font_name:"Mogo SC",0,true);
    draw_font_pair(p,LAYOUT_LIST_Y+1*LAYOUT_PITCH,LAYOUT_ROW_H,T("字重","Weight"),weight_buf,0,false);
    draw_font_pair(p,LAYOUT_LIST_Y+2*LAYOUT_PITCH,LAYOUT_ROW_H,T("标题样式","Heading style"),title_style_name(f.title_style,v->english),0,false);
    draw_font_pair(p,LAYOUT_LIST_Y+3*LAYOUT_PITCH,LAYOUT_ROW_H,T("行距与边距","Margins & spacing"),T("段距 · 缩进","Para · Indent"),0,false);
    draw_font_pair(p,LAYOUT_LIST_Y+4*LAYOUT_PITCH,LAYOUT_ROW_H,T("精排设置","Rich layout"),T("样式 · 字体 · 插图","Style · Font · Art"),0,false);
    draw_font_pair(p,LAYOUT_LIST_Y+5*LAYOUT_PITCH,LAYOUT_ROW_H,T("阅读线","Reading guides"),lines[f.line&3],0,false);
    draw_font_pair(p,LAYOUT_LIST_Y+6*LAYOUT_PITCH,LAYOUT_ROW_H,T("抗锯齿","Antialiasing"),aa_name,v->dark?2:1,false);
}

static void draw_heading_preview(painter_t p,mogo_rect_t w,unsigned style,const char *title_s,bool english)
{
    const char *title=title_s && *title_s?title_s:(english?"Letter from Afar":"远方来信");
    const char *label=english?"Chapter 12":"第十二章";
    int cx=w.x+w.w/2,cy=w.y+w.h/2;
    if (style==READER_TITLE_ORIGINAL) {
        ui_line_px(p.c,w.x+28,w.y+62,w.w-56,44,32,title,ALIGN_LEFT,0,15,UI_READER|UI_VALUE);
        ui_line(p.c,w.x+28,w.y+114,w.w-56,36,20,
                english?"Keep original book headings and order":"保留原书章节标题、扉页插图与顺序",
                ALIGN_LEFT,5,15);
        return;
    }
    if (style==READER_TITLE_EMBLEM) {
        int lw=ui_fixed_run(NULL,0,0,22,label,0,15,true);
        int pw=lw+44;
        if (pw<96) pw=96;
        if (pw>w.w-80) pw=w.w-80;
        rounded(p,cx-pw/2,w.y+24,pw,42,21,0);
        ui_line_px(p.c,cx,w.y+45,pw-20,38,22,label,ALIGN_CENTER,15,0,UI_READER|UI_VALUE);
        ui_line_px(p.c,cx,w.y+118,w.w-48,48,36,title,ALIGN_CENTER,0,15,UI_READER|UI_VALUE);
        return;
    }
    if (style==READER_TITLE_FRAME) {
        mogo_rect_t b={w.x+24,w.y+12,w.w-48,w.h-24};
        rounded(p,b.x,b.y,b.w,b.h,14,0);
        rounded(p,b.x+2,b.y+2,b.w-4,b.h-4,12,15);
        rounded(p,b.x+2,b.y+2,14,b.h-4,7,0);
        ui_line_px(p.c,b.x+34,b.y+40,b.w-52,34,22,label,ALIGN_LEFT,4,15,UI_READER|UI_VALUE);
        ui_line_px(p.c,b.x+34,b.y+104,b.w-52,48,36,title,ALIGN_LEFT,0,15,UI_READER|UI_VALUE);
        return;
    }
    if (style==READER_TITLE_MARK) {
        box(p,w.x+24,w.y+20,8,w.h-40,0);
        ui_line_px(p.c,w.x+48,w.y+44,w.w-72,34,22,label,ALIGN_LEFT,4,15,UI_READER|UI_VALUE);
        ui_line_px(p.c,w.x+48,w.y+110,w.w-72,48,36,title,ALIGN_LEFT,0,15,UI_READER|UI_VALUE);
        return;
    }
    if (style==READER_TITLE_DIAMOND) {
        int dy=w.y+40;
        box(p,cx-80,dy,64,2,0);
        box(p,cx+16,dy,64,2,0);
        for (int i=-7;i<=7;i++) {
            int half=7-(i<0?-i:i);
            box(p,cx-half,dy+i,2*half+1,1,0);
        }
        char full[128];
        snprintf(full,sizeof full,"%s %s",label,title);
        ui_line_px(p.c,cx,cy+20,w.w-48,48,34,full,ALIGN_CENTER,0,15,UI_READER|UI_VALUE);
        return;
    }
    ui_line_px(p.c,cx,w.y+34,w.w-48,34,22,label,ALIGN_CENTER,5,15,UI_READER|UI_VALUE);
    ui_line_px(p.c,cx,w.y+98,w.w-48,48,36,title,ALIGN_CENTER,0,15,UI_READER|UI_VALUE);
    box(p,cx-120,w.y+w.h-20,240,2,10);
}

static void title_style_sheet(painter_t p,const rc_state_t *s,const rc_view_t *v)
{
    reader_format_t f=effective_format(s,v);
    rc_sheet(p,TITLE_SHEET_TOP,T("标题样式","Heading style"),true);
    int scroll=s->title_scroll>4?4:(int)s->title_scroll;
    /* Header up/down pager buttons for quick scrolling without swipe. */
    rounded(p,510,TITLE_SHEET_TOP+34,54,46,12,10); rounded(p,512,TITLE_SHEET_TOP+36,50,42,10,15);
    rounded(p,576,TITLE_SHEET_TOP+34,54,46,12,10); rounded(p,578,TITLE_SHEET_TOP+36,50,42,10,15);
    rc_icon(p,RC_ICON_UP,537,TITLE_SHEET_TOP+57,scroll>0?15:11);
    rc_icon(p,RC_ICON_DOWN,603,TITLE_SHEET_TOP+57,scroll<4?15:11);
    for (int vis=0;vis<3;vis++) {
        int slot=scroll+vis;
        int sy=TITLE_VIEW_TOP+vis*TITLE_SLOT_PITCH;
        if (slot==0) {
            const char *note=f.vertical?T("竖排保留原文，按列显示题头装饰","Vertical keeps original text with column ornaments"):
                T("选择章节标题装饰与标题字号","Choose chapter heading ornament and size");
            ui_line(p.c,342,sy+24,612,30,19,note,ALIGN_CENTER,5,15);
            ui_line(p.c,42,sy+108,154,64,24,T("标题字号","Title size"),ALIGN_LEFT,0,15);
            char sz[28];
            snprintf(sz,sizeof sz,T("%u px · 复位","%u px · Reset"),f.title_size);
            const char *lbls[3]={"-",sz,"+"};
            for (int i=0;i<3;i++) {
                mogo_rect_t r=title_size_rect(sy,i);
                rounded(p,r.x,r.y,r.w,r.h,16,5);
                rounded(p,r.x+2,r.y+2,r.w-4,r.h-4,14,14);
                ui_line(p.c,r.x+r.w/2,r.y+r.h/2,r.w-16,r.h-10,i==1?21:31,lbls[i],ALIGN_CENTER,0,14);
            }
            char cur[64];
            snprintf(cur,sizeof cur,T("当前样式 · %s","Current · %s"),title_style_name(f.title_style,v->english));
            ui_line(p.c,42,sy+175,380,30,19,cur,ALIGN_LEFT,5,15);
            ui_line(p.c,642,sy+175,200,30,19,T("上滑或点箭头翻看","Scroll or tap arrows"),ALIGN_RIGHT,5,15);
            continue;
        }
        if (slot>READER_TITLE_COUNT) break;
        unsigned st=k_title_order[slot-1];
        bool active=f.title_style==st;
        int b=active?3:2;
        int ir=20-b;
        mogo_rect_t card={36,sy,612,TITLE_CARD_H};
        rounded(p,card.x,card.y,card.w,card.h,20,active?0:8);
        rounded(p,card.x+b,card.y+b,card.w-2*b,card.h-2*b,ir,active?14:15);
        ui_line(p.c,card.x+20,card.y+21,card.w-70,34,21,title_style_name(st,v->english),ALIGN_LEFT,0,active?14:15);
        if (active) rounded(p,card.x+card.w-34,card.y+12,14,14,7,0);
        mogo_rect_t win={card.x+b,card.y+40,card.w-2*b,card.h-40-b};
        rounded(p,win.x,win.y,win.w,win.h,ir,15);
        box(p,win.x,win.y,win.w,ir,15);
        box(p,win.x,win.y,win.w,1,11);
        draw_heading_preview(p,win,st,v->title,v->english);
    }
    /* Right scroll thumb matching E4P viewport track. */
    int th=674*3/7;
    int ty=TITLE_VIEW_TOP+8+(674-th)*scroll/4;
    rounded(p,660,TITLE_VIEW_TOP+8,4,674,2,13);
    rounded(p,660,ty,4,th,2,7);
}

static void book_display_sheet(painter_t p,const rc_state_t *s,const rc_view_t *v)
{
    reader_format_t f=effective_format(s,v);
    rc_sheet(p,BOOK_DISPLAY_TOP,T("精排设置","Rich layout"),true);
    const char *titles[5]={T("书内样式","Book styles"),T("书内字体","Embedded fonts"),
        T("紧凑标点","Compact punctuation"),T("正文黑度优化","Darker body ink"),T("隐藏插图","Hide illustrations")};
    const char *details[5]={T("关闭后使用统一排版","Use uniform reader layout when off"),
        T("使用书中自带的字体","Use fonts bundled inside the book"),
        T("减少中文标点占用的空白","Trim extra whitespace around CJK marks"),
        T("加深书内样式中的灰色文字","Darken gray prose from book styles"),
        T("跳过正文图片，保留原书文件","Skip body images without editing the file")};
    bool vals[5]={f.book_styles!=0,f.book_fonts!=0,f.compact_punct!=0,f.text_ink!=0,v->dark || f.hide_images!=0};
    for (int i=0;i<5;i++) {
        int y=BOOK_DISPLAY_ROW_Y+i*BOOK_DISPLAY_STEP;
        int cy=y+(BOOK_DISPLAY_STEP-8)/2;
        bool locked=v->dark && i==4;
        ui_line(p.c,56,cy-22,478,42,27,titles[i],ALIGN_LEFT,0,15);
        ui_line(p.c,56,cy+22,478,36,21,locked?T("夜间模式已自动隐藏插图","Locked on in night mode"):details[i],ALIGN_LEFT,5,15);
        rc_switch(p,558,cy,vals[i],locked);
        box(p,56,y+BOOK_DISPLAY_STEP-9,572,1,10);
    }
}

static void spacing_sheet(painter_t p,const rc_state_t *s,const rc_view_t *v)
{
    reader_format_t f=effective_format(s,v);
    rc_sheet(p,SPACING_TOP,T("排版设置","Layout settings"),true);
    int vals[7]={f.margin_left,f.margin_right,f.margin_top,f.margin_bottom,f.line_pct,f.para_pct,f.tracking};
    if (s->dragging && s->slider_drag>=2 && s->slider_drag<=8)
        vals[s->slider_drag-2]=s->slider_val;
    for (unsigned i=0;i<7;i++) draw_slider_num(p,i+1,vals[i],v->english);
    ui_line(p.c,42,992,154,80,24,T("首行缩进","Indent"),ALIGN_LEFT,0,15);
    const char *indents[]={T("无","0"),T("1字","1"),T("2字","2"),T("3字","3")};
    for (int i=0;i<4;i++) {
        int x=214+i*108;
        bool sel=f.indent==i;
        rounded(p,x,952,100,80,16,sel?0:9);
        if (!sel) rounded(p,x+2,954,96,76,14,14);
        ui_line(p.c,x+50,992,84,60,23,indents[i],ALIGN_CENTER,sel?15:0,sel?0:14);
    }
    ui_line(p.c,42,1112,154,96,24,T("缩进微调","Fine indent"),ALIGN_LEFT,0,15);
    char adj[28];
    snprintf(adj,sizeof adj,T("%+d px · 复位","%+d px · Reset"),f.indent_adjust);
    const mogo_rect_t ctrl[]={{214,1064,100,96},{322,1064,208,96},{538,1064,100,96}};
    const char *lbls[]={"-",adj,"+"};
    for (int i=0;i<3;i++) {
        rounded(p,ctrl[i].x,ctrl[i].y,ctrl[i].w,ctrl[i].h,16,5);
        rounded(p,ctrl[i].x+2,ctrl[i].y+2,ctrl[i].w-4,ctrl[i].h-4,14,14);
        ui_line(p.c,ctrl[i].x+ctrl[i].w/2,ctrl[i].y+ctrl[i].h/2,ctrl[i].w-16,ctrl[i].h-12,i==1?21:31,lbls[i],ALIGN_CENTER,0,14);
    }
}

void rc_paint(mogo_canvas_t *c,const rc_state_t *s,const rc_view_t *v,mogo_glyph_fn draw)
{
    painter_t p={c,draw};
    if (rc_input_panel(s->panel)) rc_input_draw(p,s,v);
    else if (s->panel==RC_TOOLS || s->panel==RC_SEEK) chapter(p,s,v);
    else if (s->panel==RC_GRID) grid(p,s,v);
    else if (s->panel==RC_MORE || s->panel==RC_STATS || s->panel==RC_DAYS || s->panel==RC_PAPER) more(p,s,v);
    else if (s->panel==RC_TOC || rc_marks(s->panel) || rc_highlights(s->panel) || rc_jumping(s->panel)) contents(p,s,v);
    else if (s->panel==RC_LAYOUT) layout_sheet(p,s,v);
    else if (s->panel==RC_SPACING) spacing_sheet(p,s,v);
    else if (s->panel==RC_TITLE_STYLE) title_style_sheet(p,s,v);
    else if (s->panel==RC_BOOK_DISPLAY) book_display_sheet(p,s,v);
}
