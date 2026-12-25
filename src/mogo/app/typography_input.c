// SPDX-License-Identifier: GPL-3.0-only
#include "typography_layout.h"
enum { NONE, BACK, FOLLOW, UP, RESET, DOWN, REPLACE, RENAME, DELETE_SLOT, YES, CLEAR, SAVE_NAME, KEY, RETRY,
       STYLE=20,SLOT=30,OPTIONS=40,LEVEL=50 };
static int hit(const typography_t *t,bool dark,int x,int y) {
    unsigned line=t->current.line;
    if (t->panel==TYPE_NAME) {
        if (y<146 && x<160) return BACK;
        if (y<146 && x>=524) return SAVE_NAME;
        if (inside((mogo_rect_t){536,336,112,46},x,y)) return CLEAR;
        return ui_keyboard_contains(x,y,TYPE_KEY_TOP)?KEY:NONE;
    }
    if (t->panel==TYPE_ACTIONS) {
        for (int j=0;j<3;j++) if (inside(action(j),x,y)) return REPLACE+j;
        return BACK;
    }
    if (t->panel==TYPE_REPLACE || t->panel==TYPE_DELETE) {
        if (inside(confirm(true),x,y)) return YES;
        return inside(confirm(false),x,y)?BACK:NONE;
    }
    int y0=t->panel==TYPE_GUIDE?top(line):380;
    if (y<y0 || (y<y0+96 && x>=32 && x<130)) return BACK;
    if (t->panel==TYPE_GUIDE) {
        for (int i=0;i<4;i++) if (inside(line_card(line,i),x,y)) return STYLE+i;
        if (!line) return NONE;
        if (inside((mogo_rect_t){36,978,612,108},x,y)) return FOLLOW;
        for (int i=0;i<3;i++) if (inside(moves[i],x,y)) return UP+i;
        for (int row=line==3?2:0;row<3;row++) {
            int k=field(line,row);
            if (dark && k==BOOK_GUIDE_INK) continue;
            for (int i=0;i<5;i++) if (inside(level_card(row,i),x,y)) return LEVEL+k*5+i;
        }
    } else if (!t->store.loaded) {
        if (inside((mogo_rect_t){222,750,240,78},x,y)) return RETRY;
    } else for (int i=0;i<PRESET_SLOTS;i++) {
        if (t->store.slots[i].used && inside(more(i),x,y)) return OPTIONS+i;
        if (inside(slot_card(i),x,y)) return SLOT+i;
    }
    return NONE;
}
void typography_close(typography_t *t) {
    if (t->panel==TYPE_NAME) ui_keyboard_end();
    t->panel=TYPE_CLOSED;
    t->error=t->repeated=false;
    memset(&t->store,0,sizeof(t->store));
}
static bool parent(typography_t *t) {
    if (t->panel==TYPE_NAME) ui_keyboard_end();
    if (t->panel==TYPE_REPLACE || t->panel==TYPE_DELETE) t->panel=TYPE_ACTIONS;
    else if (t->panel==TYPE_SLOTS || t->panel==TYPE_GUIDE) typography_close(t);
    else t->panel=TYPE_SLOTS;
    return t->panel==TYPE_CLOSED;
}
static bool apply(typography_t *t,const reader_format_t *next,bool (*save)(const reader_format_t *)) {
    if (!memcmp(&t->current,next,sizeof(*next))) return true;
    if (!save(next)) { t->error=true; return false; }
    t->current=*next;
    return true;
}
bool typography_input(typography_t *t,bool dark,int x,int y,int sx,int sy,bool back,uint32_t ms,
                      bool (*save)(const reader_format_t *),bool (*restore)(const preset_slot_t *)) {
    int id=back?BACK:hit(t,dark,x,y);
    if (!back && (!id || id!=hit(t,dark,sx,sy))) return false;
    t->error=false;
    if (id==BACK) return parent(t);
    reader_format_t next=t->current;
    if (t->panel==TYPE_GUIDE) {
        if (id>=LEVEL) next.guide.level[(id-LEVEL)/5]=(id-LEVEL)%5;
        else if (id>=STYLE) next.line=id-STYLE;
        else if (id==FOLLOW) next.follow^=1;
        else if (id==RESET) next.offset=0;
        else if (id==UP && next.offset>-8) next.offset-=2;
        else if (id==DOWN && next.offset<8) next.offset+=2;
        apply(t,&next,save);
        return false;
    }
    preset_store_t *store=&t->store;
    if (id==RETRY) {
        presets_open(store,store->root,store->session);
        return false;
    }
    if (!presets_current(store)) {
        if (t->panel==TYPE_NAME) ui_keyboard_end();
        store->loaded=false;
        t->panel=TYPE_SLOTS;
        return false;
    }
    if (id>=OPTIONS) {
        t->slot=id-OPTIONS;
        t->panel=TYPE_ACTIONS;
        return false;
    }
    if (id>=SLOT) t->slot=id-SLOT;
    preset_slot_t slot=store->slots[t->slot];
    if (id==REPLACE || id==DELETE_SLOT) {
        t->panel=id==REPLACE?TYPE_REPLACE:TYPE_DELETE;
        return false;
    }
    if (id==RENAME || id==CLEAR) {
        strcpy(t->draft,id==CLEAR?"":slot.name);
        ui_text_edit_init(&t->edit,t->draft,sizeof(t->draft));
        ui_keyboard_begin(&t->edit,false);
        t->panel=TYPE_NAME;
        return false;
    }
    if (id==KEY) {
        if (ui_keyboard_tap(x,y,TYPE_KEY_TOP,ms)!=UI_KEYBOARD_DONE) return false;
        id=SAVE_NAME;
    }
    if (id==SAVE_NAME) {
        if (ui_keyboard_pending()) { t->error=true; return false; }
        char *start=t->draft;
        while (*start==' ') ++start;
        size_t n=strlen(start);
        while (n && start[n-1]==' ') n--;
        memset(slot.name,0,sizeof(slot.name));
        memcpy(slot.name,start,n);
    } else if (id==YES && t->panel==TYPE_DELETE) memset(&slot,0,sizeof(slot));
    else if ((id>=SLOT && !slot.used) || (id==YES && t->panel==TYPE_REPLACE)) {
        char name[PRESET_NAME];
        strcpy(name,slot.name);
        memset(&slot,0,sizeof(slot));
        strcpy(slot.name,name);
        slot.used=1;
        slot.format=next;
        slot.face=t->face;
    } else {
        if (!restore(&slot)) { t->error=true; return false; }
        typography_close(t);
        return true;
    }
    if (!presets_change(store,t->slot,&slot)) { t->error=true; return false; }
    if (t->panel==TYPE_NAME) ui_keyboard_end();
    t->panel=TYPE_SLOTS;
    return false;
}
