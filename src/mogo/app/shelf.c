// SPDX-License-Identifier: GPL-3.0-only
/* Shelf grid, list, notepad, category dropdown, selection and management UI on the native canvas. */
#include "shelf_internal.h"
#include "reader_input.h"
#include "cover/thumbnail.h"
#include "book_cover_auto.h"
#include "book/book_shelf_categories.h"
#include "book/book_search.h"
#include "ui/ui_nav_layout.h"
#include <stdio.h>
#include <string.h>
#define T(zh,en) (english?(en):(zh))

enum { ROWS=9, BULK_ROWS=7, CAT_ROWS=7, EDIT_TOP=688, CAT_KEYS_Y=560, FURNITURE_BOTTOM=226 };
enum {
    NONE, DISMISS, CATEGORY, SEARCH, SELECT, MANAGE, SORT, ALL, CLEAR_SEL, RESCAN,
    FAV, HIDE, CLEAR_PROG, DELETE_BOOK, CLASSIFY, SEL_REVIEW, SEL_MORE,
    CAT_NEW, CAT_MANAGE, OPEN_FILE_MGR,
    APPLY, KEY, SUBMIT, ERASE, LEFT, RIGHT, PAGER=32, CELL=40, INITIAL=60
};

int shelf_rows(const shelf_t *s) {
    return s->bulk?BULK_ROWS:s->prefs.style==SH_LIST?4:s->prefs.style==SH_NOTEPAD?10:ROWS;
}
int shelf_keyboard_top(const shelf_t *s) {
    if (s->panel==SH_SEARCH) return EDIT_TOP;
    if (s->panel==SH_CAT_EDIT) return CAT_KEYS_Y;
    return 0;
}
static int selected(const shelf_t *s) { return (int)book_shelf_selected_count(s->store.items,s->store.count); }
static bool filtering(const shelf_t *s) { return *s->prefix || *s->query; }
static const char *filter(const shelf_t *s) { return *s->prefix?s->prefix:s->query; }
static bool all_favorite(const shelf_t *s) {
    for (int i=0;i<s->store.count;i++) if (s->store.items[i].selected && !s->store.items[i].favorite) return false;
    return selected(s)>0;
}
static bool page_selected(const shelf_t *s) {
    int first=s->page*shelf_rows(s),end=first+shelf_rows(s);
    if (first>=s->visible) return false;
    if (end>s->visible) end=s->visible;
    for (int i=first;i<end;i++) if (!s->store.items[i].selected) return false;
    return true;
}
static bool bulk_toggle_is_clear(const shelf_t *s) {
    return selected(s)>0 && (!s->visible || page_selected(s));
}
void shelf_select_folder_by_name(shelf_t *s,const char *folder_name,bool uncategorized) {
    s->hidden=false;
    s->uncategorized=uncategorized;
    s->category[0]=0;
    if (!uncategorized && folder_name && *folder_name && s->store.root) {
        int n=snprintf(s->category,sizeof s->category,"%s/%s",s->store.root,folder_name);
        if (n<0 || (size_t)n>=sizeof s->category) s->category[0]=0;
    }
    s->page=0;
    shelf_filter(s);
}
void shelf_filter(shelf_t *s) {
    book_shelf_query_t q={.root=s->store.root,.category_path=*s->category?s->category:NULL,
        .uncategorized=s->uncategorized,.sort_mode=(uint8_t)s->sort};
    s->mask=0;
    for (int i=0;i<s->store.count;i++) {
        book_shelf_entry_t *item=s->store.items+i;
        item->search_match=false;
        if (item->hidden!=s->hidden || !book_shelf_scope_matches(&q,item)) continue;
        uint32_t mask=0;
        bool match=book_search_initials_prefix(item->name,s->prefix,&mask);
        if (match) s->mask|=mask;
        item->search_match=*s->prefix?match:(!*s->query || book_search_match(item->name,s->query));
    }
    s->visible=book_shelf_sort(s->store.items,s->store.count,&q);
    s->page=book_shelf_saved_page(s->page,s->visible,shelf_rows(s));
    s->category_page=book_shelf_saved_page(s->category_page,s->store.folder_count+3,CAT_ROWS);
}
void shelf_cancel(shelf_t *s) {
    if (s->panel==SH_SEARCH || s->panel==SH_CAT_EDIT) ui_keyboard_end();
    shelf_plan_clear(&s->cat_plan);
    s->panel=SH_BOOKS;
    s->bulk=s->selecting=s->failed=false;
    book_shelf_clear_selection(s->store.items,s->store.count);
}
void shelf_turn(shelf_t *s,int delta) {
    if (shelf_is_category_panel(s)) shelf_cat_turn(s,delta);
    else if (s->panel==SH_FOLDERS)
        s->category_page=book_shelf_saved_page(s->category_page+delta,s->store.folder_count+3,CAT_ROWS);
    else if (s->panel==SH_BOOKS)
        s->page=book_shelf_saved_page(s->page+delta,s->visible,shelf_rows(s));
}
shelf_action_t shelf_back(shelf_t *s) {
    if (shelf_is_category_panel(s)) return shelf_cat_back(s);
    if (s->panel==SH_SEARCH) {
        ui_keyboard_end();
        s->panel=s->search_parent==SH_CAT_BOOKS?SH_CAT_BOOKS:SH_BOOKS;
        s->search_parent=SH_BOOKS;
        s->failed=false;
        return SH_STAY;
    }
    if (s->panel!=SH_BOOKS) {
        if (!s->selecting) book_shelf_clear_selection(s->store.items,s->store.count);
        s->panel=SH_BOOKS;
        s->failed=false;
    } else if (s->selecting) {
        int first=s->page*shelf_rows(s);
        shelf_cancel(s);
        s->page=first/shelf_rows(s);
    } else if (filtering(s)) {
        s->prefix[0]=s->query[0]=0; shelf_filter(s);
    } else if (s->hidden || *s->category || s->uncategorized) {
        s->hidden=s->uncategorized=false; s->category[0]=0; s->page=0; shelf_filter(s);
    } else return SH_EXIT;
    return SH_STAY;
}

static int bulk_list_top(const shelf_t *s) { return filtering(s)?276:224; }
static int bulk_row_h(const shelf_t *s) { return (1004-bulk_list_top(s))/BULK_ROWS; }

static mogo_rect_t category_box(const shelf_t *s) {
    int total=s->store.folder_count+3;
    int count=total-s->category_page*CAT_ROWS;
    if (count>CAT_ROWS) count=CAT_ROWS;
    if (count<1) count=1;
    int top=s->bulk?218:s->selecting?272:158;
    int extra_actions=s->bulk?0:128;
    int h=16+count*83+extra_actions+(total>CAT_ROWS?56:0);
    return (mogo_rect_t){36,top,400,h};
}
static mogo_rect_t cell(const shelf_t *s,int i) {
    if (s->bulk) {
        int h=bulk_row_h(s);
        return (mogo_rect_t){36,bulk_list_top(s)+i*h,612,h};
    }
    if (s->prefs.style==SH_LIST)
        return (mogo_rect_t){36,s->selecting?280+180*i:184+197*i,612,s->selecting?180:197};
    if (s->prefs.style==SH_NOTEPAD)
        return (mogo_rect_t){36,(s->selecting?312:306)+68*i,612,68};
    return (mogo_rect_t){36+i%3*208,(s->selecting?280:192)+i/3*(s->selecting?244:282),
                         196,s->selecting?240:260};
}
static mogo_rect_t detail_panel_rect(void) { return (mogo_rect_t){20,256,644,648}; }
static mogo_rect_t detail_btn_rect(int i) {
    mogo_rect_t panel=detail_panel_rect();
    return (mogo_rect_t){36+i*156,panel.y+panel.h-94,144,76};
}
static mogo_rect_t detail_cat_rect(void) {
    mogo_rect_t panel=detail_panel_rect();
    return (mogo_rect_t){36,panel.y+panel.h-258,612,58};
}
static mogo_rect_t detail_files_rect(void) {
    mogo_rect_t panel=detail_panel_rect();
    return (mogo_rect_t){36,panel.y+panel.h-190,612,68};
}
static mogo_rect_t initial(int i) {
    if (i<28) return (mogo_rect_t){24+i%7*92,858+i/7*84,84,74};
    if (i==28) return (mogo_rect_t){364,778,82,56};
    if (i==29) return (mogo_rect_t){456,778,120,56};
    return (mogo_rect_t){586,778,70,56};
}
static mogo_rect_t pager(const shelf_t *s,int i) {
    if (s->selecting) {
        static const int xs[]={36,124,488,576};
        return (mogo_rect_t){xs[i],1020,72,64};
    }
    static const int xs[]={36,116,480,576},ws[]={72,88,88,72};
    return (mogo_rect_t){xs[i],1006,ws[i],50};
}
static void filter_label(const shelf_t *s,bool english,char *out,size_t cap) {
    if (*s->prefix) snprintf(out,cap,T("首字母：%s","Initials: %s"),s->prefix);
    else if (*s->query) snprintf(out,cap,T("搜索：“%s”","Search: \"%s\""),s->query);
    else if (cap) out[0]=0;
}
static mogo_rect_t filter_pill_rect(const shelf_t *s,bool english) {
    if (!filtering(s)) return (mogo_rect_t){0};
    char text[128];
    filter_label(s,english,text,sizeof text);
    int max_w=s->bulk?612:460;
    int px=ui_fit_px(ui_px(19),max_w-64,34,text);
    if (px<12) px=12;
    int w=ui_fixed_run(NULL,0,0,px,text,0,15,false)+64;
    if (w<160) w=160;
    if (w>max_w) w=max_w;
    return s->bulk?(mogo_rect_t){36,228,w,40}:(mogo_rect_t){(MOGO_WIDTH-w)/2,1060,w,40};
}
static bool hit(mogo_rect_t r,int x,int y) {
    return r.w>0 && r.h>0 && x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}

int shelf_hit(const shelf_t *s,int x,int y) {
    if (shelf_is_category_panel(s)) return shelf_cat_hit(s,x,y);
    if (s->panel==SH_FOLDERS) {
        mogo_rect_t box=category_box(s);
        if (!hit(box,x,y)) return DISMISS;
        int extra=s->bulk?0:128;
        if (extra && y>=box.y+box.h-128)
            return y<box.y+box.h-64?CAT_NEW:CAT_MANAGE;
        int total=s->store.folder_count+3;
        if (total>CAT_ROWS && y>=box.y+box.h-extra-56)
            return x<box.x+box.w/2?PAGER+1:PAGER+2;
        int row=(y-box.y-8)/83;
        int visible=total-s->category_page*CAT_ROWS;
        if (visible>CAT_ROWS) visible=CAT_ROWS;
        return (y>=box.y+8 && row>=0 && row<visible)?CELL+row:NONE;
    }
    if (s->panel==SH_INITIALS) {
        for (int i=0;i<=30;i++) if (hit(initial(i),x,y)) return INITIAL+i;
        return y<752?DISMISS:NONE;
    }
    if (s->panel==SH_SEARCH) {
        if (y>=EDIT_TOP) return KEY;
        if (y>=80 && y<162) return x<180?DISMISS:x>=490?SUBMIT:NONE;
        if (y>=200 && y<288 && x>=536 && x<648) return x<592?LEFT:RIGHT;
        if (hit((mogo_rect_t){36,392,180,66},x,y)) return ERASE;
        return NONE;
    }
    if (s->panel==SH_CONFIRM) {
        if (!hit((mogo_rect_t){24,836,636,356},x,y)) return DISMISS;
        if (hit((mogo_rect_t){56,1076,274,78},x,y)) return DISMISS;
        if (hit((mogo_rect_t){354,1076,274,78},x,y)) return APPLY;
        return NONE;
    }
    if (s->panel==SH_DETAIL) {
        if (!hit(detail_panel_rect(),x,y)) return DISMISS;
        if (hit(detail_cat_rect(),x,y)) return CLASSIFY;
        if (hit(detail_files_rect(),x,y)) return OPEN_FILE_MGR;
        if (hit(detail_btn_rect(0),x,y)) return DISMISS;
        if (hit(detail_btn_rect(1),x,y)) return FAV;
        if (hit(detail_btn_rect(2),x,y)) return s->hidden?HIDE:CLEAR_PROG;
        if (hit(detail_btn_rect(3),x,y)) return DELETE_BOOK;
        return NONE;
    }
    if (s->bulk) {
        if (y>=78 && y<146) return x<120?DISMISS:x>=580?RESCAN:x>=512?SEARCH:NONE;
        if (y>=154 && y<212) {
            if (x>=36 && x<210) return CATEGORY;
            if (x>=224 && x<436) return SORT;
            bool clear_sep=selected(s)>0 && !bulk_toggle_is_clear(s);
            if (clear_sep && x>=444 && x<522) return CLEAR_SEL;
            if (x>=(clear_sep?526:516) && x<648) return ALL;
            return NONE;
        }
        if (filtering(s) && y>=220 && y<274) {
            mogo_rect_t pill=filter_pill_rect(s,false);
            if (hit((mogo_rect_t){pill.x+pill.w-52,220,56,54},x,y)) return ERASE;
            if (hit(pill,x,y)) return SEARCH;
        }
        if (y>=1094 && y<1198 && x>=36 && x<648) {
            int col=(x-36)/153;
            if (col==0) return CLASSIFY;
            if (col==1) return CLEAR_PROG;
            if (col==2) return HIDE;
            return DELETE_BOOK;
        }
    } else if (s->selecting) {
        if (y>=80 && y<160) {
            if (x>=524) return DISMISS;
            if (x>=420 && x<500) return SEARCH;
            if (*s->category && x>=316 && x<396) return SEL_MORE;
            return NONE;
        }
        if (y>=184 && y<260) return x>=36 && x<392?CATEGORY:x>=416 && x<648?ALL:NONE;
        if (y>=1100 && y<1196 && x>=36 && x<648) return x<314?SEL_REVIEW:x>=338?CLASSIFY:NONE;
    } else {
        if (y>=80 && y<160) {
            if (x>=36 && x<372) return CATEGORY;
            for (int i=0;i<3;i++) if (x>=384+i*92 && x<464+i*92) return SEARCH+i;
        }
        if (filtering(s) && y>=1056 && y<1104) {
            mogo_rect_t pill=filter_pill_rect(s,false);
            if (hit((mogo_rect_t){pill.x+pill.w-54,1056,58,48},x,y)) return ERASE;
            if (hit(pill,x,y)) return SEARCH;
        }
    }
    for (int i=0;i<4;i++) if (hit(pager(s,i),x,y)) return PAGER+i;
    int n=shelf_rows(s);
    for (int i=0;i<n;i++) if (hit(cell(s,i),x,y)) return CELL+i;
    return NONE;
}
bool shelf_point_on_book(const shelf_t *s,int x,int y) {
    if (!s || s->panel!=SH_BOOKS || s->selecting) return false;
    int n=shelf_rows(s);
    for (int i=0;i<n && s->page*n+i<s->visible;i++)
        if (hit(cell(s,i),x,y)) return true;
    return false;
}
bool shelf_at_root(const shelf_t *s) {
    return s && s->panel==SH_BOOKS && !s->selecting &&
           !filtering(s) && !s->hidden && !*s->category && !s->uncategorized;
}

static void choose(shelf_t *s,int i) {
    if (i>=s->store.folder_count+3) return;
    if (s->hidden!=(i==2)) {
        s->hidden=i==2;
        book_shelf_clear_selection(s->store.items,s->store.count);
    } else s->hidden=false;
    s->uncategorized=i==1; s->category[0]=0;
    if (i>=3) {
        int n=snprintf(s->category,sizeof s->category,"%s/%s",s->store.root,s->store.folders[i-3]);
        if (n<0 || (size_t)n>=sizeof s->category) s->category[0]=0;
    }
    s->panel=SH_BOOKS; s->page=0; shelf_filter(s);
}
static void type_initial(shelf_t *s,int i) {
    size_t n=strlen(s->prefix);
    if (i==30) { s->panel=SH_BOOKS; return; }
    if (i==29) {
        s->search_parent=SH_BOOKS;
        strcpy(s->draft,filter(s));
        ui_text_edit_init(&s->edit,s->draft,sizeof s->draft);
        ui_keyboard_begin(&s->edit,false);
        s->panel=SH_SEARCH;
        return;
    }
    if (i==27 || (i==28 && !n)) s->prefix[0]=s->query[0]=0;
    else if (i==28) s->prefix[n-1]=0;
    else if (n<sizeof s->prefix-1 && (s->mask&(1u<<i))) {
        s->prefix[n]=i==26?'#':(char)('A'+i);
        s->prefix[n+1]=s->query[0]=0;
    } else return;
    s->page=0; shelf_filter(s);
}
shelf_action_t shelf_tap(shelf_t *s,int x,int y,bool hold,uint32_t now) {
    if (shelf_is_category_panel(s)) return shelf_cat_tap(s,x,y,hold,now);
    int id=shelf_hit(s,x,y);
    if (hold && (s->panel!=SH_BOOKS || s->selecting || id<CELL || id>=CELL+shelf_rows(s))) return SH_STAY;
    if (id==DISMISS) return shelf_back(s);
    if (id>=INITIAL) type_initial(s,id-INITIAL);
    else if (s->panel==SH_SEARCH) {
        if (id==LEFT || id==RIGHT) ui_text_edit_move(&s->edit,id==LEFT?-1:1);
        if (id==ERASE) { s->draft[0]=0; s->edit.cursor=0; ui_keyboard_begin(&s->edit,false); }
        if (id==KEY && ui_keyboard_tap(x,y,EDIT_TOP,now)==UI_KEYBOARD_DONE) id=SUBMIT;
        if (id==SUBMIT && !ui_keyboard_pending()) {
            ui_keyboard_end();
            if (s->search_parent==SH_CAT_BOOKS) {
                strcpy(s->cat_query,s->draft);
                s->cat_review=false; s->cat_page=0;
                s->panel=SH_CAT_BOOKS;
                s->search_parent=SH_BOOKS;
            } else {
                strcpy(s->query,s->draft); s->prefix[0]=0;
                s->panel=SH_BOOKS; s->page=0; shelf_filter(s);
            }
        }
    } else if (id>=CELL) {
        if (s->panel==SH_FOLDERS) choose(s,s->category_page*CAT_ROWS+id-CELL);
        else {
            int index=s->page*shelf_rows(s)+id-CELL;
            if (index>=s->visible) return SH_STAY;
            if (s->selecting) book_shelf_toggle_selection(s->store.items,s->visible,index);
            else {
                s->index=index;
                if (!hold) return SH_OPEN;
                book_shelf_clear_selection(s->store.items,s->store.count);
                s->store.items[index].selected=true;
                s->panel=SH_DETAIL;
            }
        }
    } else if (id>=PAGER) {
        static const int delta[]={-8192,-1,1,8192};
        shelf_turn(s,delta[id-PAGER]);
    } else if (id==CAT_NEW) {
        shelf_cat_open(s,false,s->bulk,true);
    } else if (id==CAT_MANAGE) {
        shelf_cat_open(s,false,s->bulk,false);
    } else if (id==SEARCH) s->panel=SH_INITIALS;
    else if (id==CATEGORY) s->panel=SH_FOLDERS;
    else if (id==SELECT || id==MANAGE) {
        book_shelf_clear_selection(s->store.items,s->store.count);
        s->bulk=id==MANAGE; s->selecting=true;
        if (s->bulk) s->page=0;
    } else if (id==RESCAN) return SH_RESCAN;
    else if (id==SORT) {
        s->sort=(s->sort+1)%BOOK_SHELF_SORT_COUNT;
        s->page=0; shelf_filter(s);
    } else if (id==ERASE) {
        s->query[0]=s->prefix[0]=0; s->page=0; shelf_filter(s);
    } else if (id==CLEAR_SEL) {
        book_shelf_clear_selection(s->store.items,s->store.count);
    } else if (id==ALL) {
        if (s->bulk?bulk_toggle_is_clear(s):page_selected(s))
            book_shelf_clear_selection(s->store.items,s->store.count);
        else book_shelf_select_page(s->store.items,s->visible,s->page,shelf_rows(s));
    } else if (id==SEL_REVIEW) {
        shelf_cat_open(s,false,true,false);
        shelf_cat_open_books(s,"",true);
    } else if (id==SEL_MORE && *s->category && selected(s)>0) {
        shelf_cat_open(s,true,true,false);
        const char *slash=strrchr(s->category,'/');
        snprintf(s->cat_source,sizeof s->cat_source,"%s",slash?slash+1:s->category);
        s->panel=SH_CAT_SEL_ACTIONS;
    } else if (id==CLASSIFY && selected(s)>0) {
        shelf_cat_open(s,true,s->bulk || s->selecting,false);
    } else if (id==OPEN_FILE_MGR && s->panel==SH_DETAIL) {
        book_shelf_clear_selection(s->store.items,s->store.count);
        s->panel=SH_BOOKS;
        return SH_OPEN_FILE_MGR;
    } else if (id==FAV && selected(s)) {
        s->failed=false;
        s->flag=SHELF_FAVORITE;
        s->value=!all_favorite(s);
        return SH_WRITE;
    } else if (id==HIDE && selected(s)) {
        s->failed=false;
        s->flag=SHELF_HIDDEN;
        s->value=!s->hidden;
        s->confirm_kind=SH_CONF_HIDE;
        s->panel=SH_CONFIRM;
    } else if (id==CLEAR_PROG && selected(s)) {
        s->failed=false;
        s->confirm_kind=SH_CONF_CLEAR;
        s->panel=SH_CONFIRM;
    } else if (id==DELETE_BOOK && selected(s)) {
        s->failed=false;
        s->confirm_kind=SH_CONF_DELETE;
        s->panel=SH_CONFIRM;
    } else if (id==APPLY) {
        if (s->confirm_kind==SH_CONF_CLEAR) return SH_CLEAR_PROGRESS;
        if (s->confirm_kind==SH_CONF_DELETE) return SH_DELETE_BOOKS;
        return SH_WRITE;
    }
    return SH_STAY;
}
void shelf_written(shelf_t *s,bool ok) {
    s->failed=!ok;
    if (ok) {
        if (!s->selecting) book_shelf_clear_selection(s->store.items,s->store.count);
        s->panel=SH_BOOKS;
        shelf_filter(s);
    }
}

#include "../../../assets/mogo/shelf.inc"

/* Resample the 34x34 shelf mask to any size and alpha-blend with ink (0..15). */
void shelf_icon_draw(painter_t p,int i,int cx,int cy,int size,int ink) {
    if (size<1) return;
    int left=cx-size/2,top=cy-size/2;
    const unsigned char *mask=mogo_shelf_icons+(size_t)i*(34*34/2);
    for (int y=0;y<size;y++) {
        int sy=y*34/size;
        for (int x=0;x<size;x++) {
            int sx=x*34/size;
            int idx=sy*34+sx;
            int pair=mask[idx/2];
            int alpha=15-((idx&1)?pair&15:pair>>4);
            if (!alpha) continue;
            int bg=mogo_gray(p.c,left+x,top+y);
            mogo_pixel(p.c,left+x,top+y,(uint8_t)((bg*(15-alpha)+ink*alpha+7)/15));
        }
    }
}
void shelf_control_frame(painter_t p,mogo_rect_t r,int radius,int border,int fill_gray) {
    rounded(p,r.x,r.y,r.w,r.h,radius,border);
    if (r.w>4 && r.h>4) rounded(p,r.x+2,r.y+2,r.w-4,r.h-4,radius>2?radius-2:0,fill_gray);
}
void shelf_thin_frame(painter_t p,mogo_rect_t r,int radius,int border,int fill_gray) {
    rounded(p,r.x,r.y,r.w,r.h,radius,border);
    if (r.w>2 && r.h>2) rounded(p,r.x+1,r.y+1,r.w-2,r.h-2,radius>1?radius-1:0,fill_gray);
}
static const char *category(const shelf_t *s,bool english) {
    if (s->hidden) return T("已隐藏","Hidden");
    if (s->uncategorized) return T("未分类","Uncategorized");
    return *s->category?strrchr(s->category,'/')+1:T("全部书籍","All books");
}
static int current_category_index(const shelf_t *s) {
    if (s->hidden) return 2;
    if (s->uncategorized) return 1;
    if (*s->category) {
        const char *name=strrchr(s->category,'/');
        if (name) for (int i=0;i<s->store.folder_count;i++)
            if (!strcmp(s->store.folders[i],name+1)) return 3+i;
    }
    return 0;
}
int shelf_category_book_count(const shelf_t *s,int idx) {
    int n=0;
    if (idx==2) {
        for (int i=0;i<s->store.count;i++) if (s->store.items[i].hidden) ++n;
        return n;
    }
    char path[STORAGE_PATH_MAX]="";
    if (idx>=3 && idx-3<s->store.folder_count)
        snprintf(path,sizeof path,"%s/%s",s->store.root,s->store.folders[idx-3]);
    book_shelf_query_t q={.root=s->store.root,.category_path=idx>=3?path:NULL,.uncategorized=idx==1};
    for (int i=0;i<s->store.count;i++)
        if (!s->store.items[i].hidden && book_shelf_scope_matches(&q,&s->store.items[i])) ++n;
    return n;
}
void shelf_selection_button(painter_t p,mogo_rect_t r,int base_px,const char *text,bool enabled,bool primary) {
    shelf_control_frame(p,r,8,enabled?(primary?0:5):9,15);
    int px=ui_px(base_px);
    if (px>r.h-24) px=r.h-24;
    ui_line_px(p.c,r.x+r.w/2,r.y+r.h/2,r.w-32,r.h-12,px,text,ALIGN_CENTER,enabled?0:9,15,UI_FIT);
}

static void draw_search_page(painter_t p,const shelf_t *s,bool english) {
    page_back_icon(p.c);
    ui_line(p.c,342,107,380,68,34,T("搜索图书","Search books"),ALIGN_CENTER,0,15);
    ui_line(p.c,646,107,110,48,25,T("应用","Apply"),ALIGN_RIGHT,ui_keyboard_pending()?9:0,15);
    shelf_control_frame(p,(mogo_rect_t){36,200,612,88},10,0,15);
    char draft[66];
    size_t n=s->edit.cursor;
    memcpy(draft,s->draft,n);
    draft[n]='|'; strcpy(draft+n+1,s->draft+n);
    int input_px=ui_px(28); if (input_px>50) input_px=50;
    size_t start=n;
    while (start>0) {
        size_t prev=start-1;
        while (prev && (draft[prev]&0xc0)==0x80) --prev;
        if (ui_fixed_run(NULL,0,0,input_px,draft+prev,0,15,false)>466) break;
        start=prev;
    }
    ui_line_px(p.c,53,244,466,64,input_px,draft+start,ALIGN_LEFT,0,15,UI_VALUE);
    box(p,536,215,1,58,0);
    shelf_icon_draw(p,SH_IC_LEFT,564,244,24,0);
    shelf_icon_draw(p,SH_IC_RIGHT,620,244,24,0);
    ui_line(p.c,36,337,612,40,23,T("可输入中文、完整拼音、首字母或英文","Enter Chinese, pinyin, initials or English"),ALIGN_LEFT,0,15);
    shelf_control_frame(p,(mogo_rect_t){36,392,180,66},14,0,15);
    ui_line(p.c,126,425,156,48,24,T("清空","Clear"),ALIGN_CENTER,0,15);
    ui_keyboard_draw(&p,EDIT_TOP);
}

static void draw_initials_drawer(painter_t p,const shelf_t *s,bool english) {
    mogo_rect_t sheet={0,752,684,464+28};
    rounded(p,sheet.x,sheet.y,sheet.w,sheet.h,28,5);
    rounded(p,sheet.x+2,sheet.y+2,sheet.w-4,sheet.h-4,26,15);
    rounded(p,292,762,100,5,2,8);
    char status[96];
    if (*s->prefix) snprintf(status,sizeof status,T("首字母：%s · %d本","Initials: %s · %d"),s->prefix,s->visible);
    else if (*s->query) snprintf(status,sizeof status,T("搜索：“%s”","Search: \"%s\""),s->query);
    else snprintf(status,sizeof status,"%s",T("首字母检索","Initials"));
    ui_line_px(p.c,28,806,328,52,ui_px(24),status,ALIGN_LEFT,0,15,UI_VALUE);
    box(p,24,846,636,1,11);
    for (int i=0;i<=30;i++) {
        mogo_rect_t r=initial(i);
        bool enabled=i<27?(s->mask&(1u<<i))!=0:i>=29 || filtering(s);
        if (enabled) shelf_control_frame(p,r,12,0,15);
        else shelf_thin_frame(p,r,12,11,15);
        int cx=r.x+r.w/2,cy=r.y+r.h/2;
        if (i==30) { shelf_icon_draw(p,SH_IC_DOWN,cx,cy,30,0); continue; }
        char letter[]={(char)('A'+i),0};
        const char *name=i<26?letter:i==26?"#":i==27?T("清空","Clear"):
            i==28?T("退格","Delete"):T("全键盘","QWERTY");
        int base=i<27?28:21;
        ui_line_px(p.c,cx,cy,r.w-10,r.h-12,ui_px(base),name,ALIGN_CENTER,enabled?0:11,15,UI_FIT);
    }
}

static void draw_filter_pill(painter_t p,const shelf_t *s,bool english) {
    if (!filtering(s)) return;
    mogo_rect_t pill=filter_pill_rect(s,english);
    if (!pill.w) return;
    shelf_control_frame(p,pill,20,0,15);
    char text[128];
    filter_label(s,english,text,sizeof text);
    ui_line_px(p.c,pill.x+16,pill.y+pill.h/2,pill.w-64,34,ui_px(19),text,ALIGN_LEFT,0,15,UI_VALUE);
    ui_line_px(p.c,pill.x+pill.w-22,pill.y+pill.h/2,28,34,22,"×",ALIGN_CENTER,0,15,UI_FIT);
}

/* Only the bookmark silhouette gets a white outline on dark artwork. */
static void favorite_tab(painter_t p,int left,int top) {
    unsigned dark=0;
    for (int y=0;y<32;y+=3) for (int x=0;x<25;x+=3)
        dark+=mogo_gray(p.c,left+x,top+y)<9;
    for (int edge=dark>20?2:0;edge>=0;edge-=2) {
        for (int y=0;y<=31;y++) {
            int arm=y<=22?12:12*(31-y)/9;
            box(p,left-edge,top+y-edge,arm+1+2*edge,1+2*edge,edge?15:0);
            box(p,left+24-arm-edge,top+y-edge,arm+1+2*edge,1+2*edge,edge?15:0);
        }
    }
}

static bool corner_tab_inside(int x,int y,int x0,int y1,int cx,int cy,int r) {
    if (x<x0 || y>y1) return false;
    if (x<cx && y>cy) {
        int dx=cx-x,dy=y-cy;
        return dx*dx+dy*dy<=r*r+r/2;
    }
    return true;
}

/* Flush top-right corner tab with bottom-left quarter arc: hidden when unread,
 * white with 1px black border while reading, solid black with 1px white rim when finished. */
static void draw_progress_badge(painter_t p,int left,int top,int w,int h,const book_shelf_entry_t *e,bool english) {
    if (!e || !e->has_progress || w<96 || h<48) return;
    unsigned pct=e->pct>100?100:e->pct;
    bool finished=pct>=100;
    char pct_text[8];
    if (!finished) snprintf(pct_text,sizeof pct_text,"%u%%",pct);
    const char *text=finished?T("已读","Read"):pct_text;
    int pad_x=9,tab_h=32,r=10,max_w=w-52,px=20;
    int text_w=ui_fixed_run(NULL,0,0,px,text,0,15,false);
    while (px>14 && text_w+2*pad_x>max_w) {
        --px;
        text_w=ui_fixed_run(NULL,0,0,px,text,0,15,false);
    }
    int tab_w=text_w+2*pad_x;
    if (tab_w<54) tab_w=54;
    if (tab_w>max_w) tab_w=max_w;
    int x1=left+w-1,x0=x1-tab_w+1,y0=top,y1=y0+tab_h-1;
    int cx=x0+r,cy=y1-r;
    int start_x=finished?x0-1:x0,end_y=finished?y1+1:y1;
    for (int y=y0+1;y<=end_y;y++) {
        for (int x=start_x;x<x1;x++) {
            if (finished) {
                if (corner_tab_inside(x,y,x0,y1,cx,cy,r)) mogo_pixel(p.c,x,y,0);
                else if (corner_tab_inside(x,y,x0-1,y1+1,cx,cy,r+1)) mogo_pixel(p.c,x,y,15);
            } else if (corner_tab_inside(x,y,x0,y1,cx,cy,r)) {
                bool inner=corner_tab_inside(x,y,x0+1,y1-1,cx,cy,r-1);
                mogo_pixel(p.c,x,y,inner?15:0);
            }
        }
    }
    ui_line_px(p.c,(x0+x1)/2,(y0+y1)/2,tab_w-4,tab_h-4,px,text,ALIGN_CENTER,
               finished?15:0,finished?0:15,UI_FIT|UI_BOLD);
}

#if defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("O2")))
#endif
static void grid_cover(mogo_canvas_t *c,int x,int y,const uint8_t *pixels) {
    for (int k=0;k<COVER_W;k+=2) {
        uint8_t *a=c->bits+((x+k)*MOGO_HEIGHT+y)/2,*b=a+MOGO_HEIGHT/2;
        const uint8_t *src=pixels+k/2;
        for (int j=0;j<COVER_H/2;j++) {
            unsigned lo=src[j*COVER_W],hi=src[j*COVER_W+COVER_W/2];
            a[j]=(uint8_t)((lo>>4)|(hi&240));
            b[j]=(uint8_t)((lo&15)|(hi<<4));
        }
    }
}

static void format_ext(const char *path,char *out,size_t cap) {
    const char *dot=path?strrchr(path,'.'):NULL;
    if (!dot || !dot[1] || strchr(dot,'/')) { if (cap) out[0]=0; return; }
    size_t i=0;
    for (const char *q=dot+1;*q && i+1<cap;++q) {
        char c=*q;
        if (c>='a' && c<='z') c=(char)(c-'a'+'A');
        out[i++]=c;
    }
    out[i]=0;
}
static void format_size(uint32_t bytes,char *out,size_t cap) {
    if (bytes>=1048576u) snprintf(out,cap,"%.1f MB",(double)bytes/1048576.0);
    else if (bytes>=1024u) snprintf(out,cap,"%u KB",(unsigned)((bytes+512u)/1024u));
    else snprintf(out,cap,"<1 KB");
}
void shelf_book_folder_name(const shelf_t *s,const char *path,char *out,size_t cap) {
    if (cap) out[0]=0;
    if (!s->store.root || !path) return;
    size_t n=strlen(s->store.root);
    if (strncmp(path,s->store.root,n) || path[n]!='/') return;
    const char *sub=path+n+1,*slash=strchr(sub,'/');
    if (!slash || slash==sub) return;
    size_t len=(size_t)(slash-sub);
    if (len>=cap) len=cap-1;
    memcpy(out,sub,len); out[len]=0;
}

static void draw_bulk_row(painter_t p,const shelf_t *s,int row,int page_items,const book_shelf_entry_t *e,bool english) {
    mogo_rect_t r=cell(s,row);
    int cy=r.y+r.h/2;
    if (e->selected) rounded(p,r.x,r.y+16,5,r.h-32,2,0);
    mogo_rect_t check={r.x+18,cy-18,36,36};
    if (e->selected) {
        rounded(p,check.x,check.y,check.w,check.h,8,0);
        shelf_icon_draw(p,SH_IC_CHECK,check.x+18,check.y+18,22,15);
    } else {
        shelf_control_frame(p,check,8,8,15);
    }
    char prog[24];
    if (e->has_progress) snprintf(prog,sizeof prog,"%u%%",(unsigned)(e->pct>100?100:e->pct));
    else snprintf(prog,sizeof prog,"%s",T("未读","Unread"));
    ui_line_px(p.c,r.x+r.w-4,cy,84,34,ui_px(21),prog,ALIGN_RIGHT,e->has_progress?0:8,15,UI_FIT);
    int text_x=r.x+72,text_w=r.w-172,title_w=e->favorite?text_w-26:text_w;
    int title_px=ui_px(25); if (title_px>r.h*38/100) title_px=r.h*38/100;
    int title_cy=r.y+r.h*35/100;
    int tw=ui_line_px(p.c,text_x,title_cy,title_w,r.h*44/100,title_px,e->name,ALIGN_LEFT,0,15,UI_VALUE);
    if (e->favorite) shelf_icon_draw(p,SH_IC_BM_CHECK,text_x+tw+14,title_cy,18,0);
    char ext[12],size_s[20],cat[64],detail[128];
    format_ext(e->path,ext,sizeof ext);
    format_size(e->size,size_s,sizeof size_s);
    shelf_book_folder_name(s,e->path,cat,sizeof cat);
    const char *src=T("TF 卡","TF card");
    if (*ext && *cat) snprintf(detail,sizeof detail,"%s · %s · %s · %s",ext,size_s,src,cat);
    else if (*ext) snprintf(detail,sizeof detail,"%s · %s · %s",ext,size_s,src);
    else if (*cat) snprintf(detail,sizeof detail,"%s · %s · %s",size_s,src,cat);
    else snprintf(detail,sizeof detail,"%s · %s",size_s,src);
    int meta_px=ui_px(18); if (meta_px>r.h*26/100) meta_px=r.h*26/100;
    ui_line_px(p.c,text_x,r.y+r.h*71/100,text_w,r.h*32/100,meta_px,detail,ALIGN_LEFT,6,15,UI_VALUE);
    if (row+1<page_items) box(p,36,r.y+r.h-1,612,1,13);
}

static void book(painter_t p,const shelf_t *s,int row,const book_shelf_entry_t *e,bool english) {
    mogo_rect_t r=cell(s,row);
    int x=r.x+r.w/2,y=r.y;
    if (s->prefs.style==SH_NOTEPAD) {
        int cy=y+r.h/2;
        if (s->selecting) {
            mogo_rect_t ck={48,cy-15,30,30};
            shelf_control_frame(p,ck,4,0,15);
            if (e->selected) shelf_icon_draw(p,SH_IC_CHECK,63,cy,25,0);
        }
        int title_x=s->selecting?94:52;
        int title_px=ui_px(28); if (title_px>37) title_px=37;
        int meta_px=ui_px(22); if (meta_px>30) meta_px=30;
        ui_line_px(p.c,title_x,cy,390-title_x-18,r.h-8,title_px,e->name,ALIGN_LEFT,0,15,UI_VALUE);
        const char *author=e->author_checked?(*e->author?e->author:T("未知","Unknown")):(*e->author?e->author:"…");
        ui_line_px(p.c,390,cy,153,r.h-8,meta_px,author,ALIGN_LEFT,4,15,UI_VALUE);
        char pct[8];
        snprintf(pct,sizeof pct,"%u%%",(unsigned)(e->has_progress?(e->pct>100?100:e->pct):0));
        ui_line_px(p.c,628,cy,77,r.h-8,meta_px,pct,ALIGN_RIGHT,0,15,UI_FIT);
        return;
    }
    bool list=s->prefs.style==SH_LIST;
    int w=list?120:COVER_W,h=list?156:COVER_H;
    int left=list?71:x-w/2,top=list?y+(r.h-h)/2:y;
    const shelf_cover_t *slot=s->store.covers+row;
    if (slot->pixels && slot->id==e->art_id) {
        if (!list && !(top&1) && shelf_direct(p.c,left,top,w,h))
            grid_cover(p.c,left,top,slot->pixels);
        else for (int j=0;j<h;j++) for (int k=0;k<w;k++) {
            int at=(j*COVER_H/h)*COVER_W+k*COVER_W/w;
            int gray=(slot->pixels[at/2]>>((at&1)?0:4))&15;
            mogo_pixel(p.c,left+k,top+j,(uint8_t)gray);
        }
    } else {
        box(p,left,top,w,h,11);
        shelf_icon_draw(p,SH_IC_BOOK_OPEN,left+w/2,top+h/2,42,0);
    }
    box(p,left,top,w,1,0);
    box(p,left,top+h-1,w,1,0);
    box(p,left,top,1,h,0);
    box(p,left+w-1,top,1,h,0);
    if (e->favorite) {
        bool split=!slot->embedded && book_auto_cover_template(e->path,e->name,e->author)==2;
        favorite_tab(p,left+10,top+(split?h/2:8));
    }
    if (list) {
        int title_top=y+(s->selecting?18:24);
        bool two_lines=ui_fixed_run(NULL,0,0,27,e->name,0,15,false)>378;
        ui_wrap(p.c,(mogo_rect_t){244,title_top,378,70},25,e->name,2,ALIGN_LEFT,0);
        const char *author=e->author_checked?(*e->author?e->author:T("未知","Unknown")):(*e->author?e->author:"");
        if (*author)
            ui_line_px(p.c,244,y+(two_lines?(s->selecting?98:106):(s->selecting?75:83)),
                       378,28,21,author,ALIGN_LEFT,6,15,UI_VALUE);
        unsigned pct=e->has_progress?(e->pct>100?100:e->pct):0;
        char prog[48];
        snprintf(prog,sizeof prog,pct==100?T("已读完 · %u%%","Finished · %u%%"):
                 pct?T("已读 %u%%","%u%% read"):T("未开始 · %u%%","Not started · %u%%"),pct);
        ui_line_px(p.c,244,y+(s->selecting?133:143),378,26,19,prog,ALIGN_LEFT,0,15,UI_FIT);
        mogo_rect_t bar={244,y+(s->selecting?153:163),378,11};
        shelf_thin_frame(p,bar,5,5,13);
        if (pct) {
            int fw=bar.w*(int)pct/100;
            if (fw<6) fw=6;
            rounded(p,bar.x+1,bar.y+1,fw-2>0?fw-2:1,bar.h-2,4,4);
        }
        if (row<3) box(p,50,y+r.h-1,584,1,6);
    } else if (s->prefs.progress&s->prefs.style) {
        draw_progress_badge(p,left,top,w,h,e,english);
    }
}

static void furniture(painter_t p,const shelf_t *s) {
    if (s->prefs.style==SH_NOTEPAD || s->prefs.style==SH_LIST) return;
    for (int i=0;i<3;i++) shelf_rail(p,s->prefs.style==SH_RAIL,cell(s,i*3).y);
    if (s->prefs.titles&s->prefs.style) {
        int h=s->selecting?18:24;
        int px=ui_px(s->selecting?16:20);
        if (px>h-2) px=h-2;
        for (int i=0;i<9 && s->page*9+i<s->visible;i++) {
            mogo_rect_t r=cell(s,i);
            ui_line_px(p.c,r.x+r.w/2,r.y+FURNITURE_BOTTOM+h/2,r.w-12,h,px,
                       s->store.items[s->page*9+i].name,ALIGN_CENTER,0,15,UI_VALUE);
        }
    }
}

static void draw_category_menu(painter_t p,const shelf_t *s,bool english) {
    mogo_rect_t b=category_box(s);
    shelf_control_frame(p,b,23,5,15);
    int total=s->store.folder_count+3;
    int selected_idx=current_category_index(s);
    for (int row=0;row<CAT_ROWS;row++) {
        int idx=s->category_page*CAT_ROWS+row;
        if (idx>=total) break;
        int y=b.y+8+row*83,cy=y+40;
        bool active=idx==selected_idx;
        if (active) shelf_control_frame(p,(mogo_rect_t){b.x+8,y,b.w-16,79},16,0,15);
        shelf_icon_draw(p,idx<3?SH_IC_LIBRARY:SH_IC_FOLDER_OPEN,b.x+35,cy,27,0);
        char count_s[24];
        snprintf(count_s,sizeof count_s,"%d",shelf_category_book_count(s,idx));
        int count_w=ui_line_px(p.c,b.x+b.w-38,cy,80,44,ui_px(22),count_s,ALIGN_RIGHT,0,15,UI_FIT);
        int name_w=290-count_w;
        if (name_w>228) name_w=228;
        if (name_w<60) name_w=60;
        const char *name=idx==0?T("全部书籍","All books"):idx==1?T("未分类","Uncategorized"):
            idx==2?T("已隐藏","Hidden"):s->store.folders[idx-3];
        ui_line_px(p.c,b.x+62,cy,name_w,52,ui_px(28),name,ALIGN_LEFT,0,15,UI_VALUE);
        if (active) rounded(p,b.x+b.w-24,cy-4,8,8,4,0);
    }
    int extra=s->bulk?0:128;
    if (total>CAT_ROWS) {
        int pages=(total+CAT_ROWS-1)/CAT_ROWS;
        int y=b.y+b.h-extra-28;
        shelf_icon_draw(p,SH_IC_LEFT,b.x+48,y,28,s->category_page?0:9);
        char pg[24];
        snprintf(pg,sizeof pg,"%d / %d",s->category_page+1,pages);
        ui_line_px(p.c,b.x+b.w/2,y,160,36,ui_px(22),pg,ALIGN_CENTER,0,15,UI_FIT);
        shelf_icon_draw(p,SH_IC_RIGHT,b.x+b.w-48,y,28,s->category_page+1<pages?0:9);
    }
    if (extra) {
        box(p,b.x+16,b.y+b.h-128,b.w-32,1,11);
        ui_line_px(p.c,b.x+b.w/2,b.y+b.h-96,b.w-32,64,ui_px(26),T("新建分类","New category"),ALIGN_CENTER,0,15,UI_FIT);
        ui_line_px(p.c,b.x+b.w/2,b.y+b.h-32,b.w-32,64,ui_px(26),T("管理分类","Manage categories"),ALIGN_CENTER,0,15,UI_FIT);
    }
}

static void draw_confirm_sheet(painter_t p,const shelf_t *s,int total,bool english) {
    mogo_rect_t sheet={24,836,636,356};
    shelf_control_frame(p,sheet,26,0,15);
    rounded(p,sheet.x+(sheet.w-56)/2,sheet.y+22,56,5,2,9);
    char title[96];
    const char *note,*cta;
    if (s->confirm_kind==SH_CONF_DELETE) {
        snprintf(title,sizeof title,T("删除所选 %d 本图书？","Delete %d books?"),total);
        note=T("删除后文件无法恢复，请确认","Deleted files cannot be recovered");
        cta=T("确认删除","Delete");
    } else if (s->confirm_kind==SH_CONF_CLEAR) {
        snprintf(title,sizeof title,T("清除 %d 本阅读进度？","Clear progress for %d books?"),total);
        note=T("仅清阅读进度，所有文件保留","Only reading progress is cleared");
        cta=T("确认清除","Clear");
    } else {
        snprintf(title,sizeof title,s->hidden?T("恢复显示 %d 本图书？","Restore %d books?"):
                 T("移出书架 %d 本图书？","Hide %d books?"),total);
        note=T("只移出书架，文件与阅读进度都保留","Files and reading progress are kept");
        cta=s->hidden?T("确认恢复","Restore"):T("确认移出","Hide");
    }
    ui_line_px(p.c,342,sheet.y+84,sheet.w-64,44,ui_px(28),title,ALIGN_CENTER,0,15,UI_FIT);
    ui_line_px(p.c,342,sheet.y+144,sheet.w-64,40,ui_px(20),note,ALIGN_CENTER,6,15,UI_FIT);
    const char *cancel=T("取消","Cancel");
    int btn_px=ui_fit_px(ui_px(25),250,62,cancel);
    btn_px=ui_fit_px(btn_px,250,62,cta);
    shelf_control_frame(p,(mogo_rect_t){56,1076,274,78},16,0,15);
    ui_line_px(p.c,193,1115,250,62,btn_px,cancel,ALIGN_CENTER,0,15,UI_FIT);
    rounded(p,354,1076,274,78,16,0);
    ui_line_px(p.c,491,1115,250,62,btn_px,cta,ALIGN_CENTER,15,0,UI_FIT);
}

static void draw_detail_card(painter_t p,const shelf_t *s,const char *favorite,bool english) {
    mogo_rect_t card=detail_panel_rect();
    shelf_control_frame(p,card,14,0,15);
    const book_shelf_entry_t *e=s->store.items+s->index;
    ui_line_px(p.c,36,card.y+36,580,44,ui_px(28),T("图书详情","Book details"),ALIGN_LEFT,0,15,UI_FIT);
    ui_wrap(p.c,(mogo_rect_t){36,card.y+74,612,108},26,e->name,3,ALIGN_LEFT,0);
    char ext[12],size_s[20],cat[64],info[128];
    format_ext(e->path,ext,sizeof ext);
    format_size(e->size,size_s,sizeof size_s);
    if (*ext) snprintf(info,sizeof info,"%s · %s · %s",T("TF 卡","TF card"),ext,size_s);
    else snprintf(info,sizeof info,"%s · %s",T("TF 卡","TF card"),size_s);
    ui_line_px(p.c,36,card.y+210,612,34,ui_px(22),info,ALIGN_LEFT,4,15,UI_VALUE);
    if (e->has_progress) snprintf(info,sizeof info,T("阅读进度 %u%%","Progress %u%%"),(unsigned)(e->pct>100?100:e->pct));
    else snprintf(info,sizeof info,"%s",T("尚无阅读进度","Not started"));
    ui_line_px(p.c,36,card.y+254,612,34,ui_px(22),info,ALIGN_LEFT,4,15,UI_VALUE);
    ui_line_px(p.c,36,card.y+298,612,34,ui_px(20),s->store.root?s->store.root:"/sdcard/books",ALIGN_LEFT,6,15,UI_VALUE);

    shelf_book_folder_name(s,e->path,cat,sizeof cat);
    char cat_btn[128];
    snprintf(cat_btn,sizeof cat_btn,T("分类：%s","Category: %s"),*cat?cat:T("未分类","Uncategorized"));
    mogo_rect_t cr=detail_cat_rect();
    shelf_control_frame(p,cr,10,0,15);
    ui_line_px(p.c,cr.x+cr.w/2,cr.y+cr.h/2,cr.w-24,42,ui_px(22),cat_btn,ALIGN_CENTER,0,15,UI_VALUE);

    mogo_rect_t fr=detail_files_rect();
    shelf_control_frame(p,fr,10,0,15);
    ui_line_px(p.c,fr.x+fr.w/2,fr.y+fr.h/2,fr.w-24,48,ui_px(24),T("前往文件管理重命名","Rename in File Manager"),ALIGN_CENTER,0,15,UI_FIT);

    const char *btns[4]={
        T("关闭","Close"),
        favorite,
        s->hidden?T("恢复显示","Restore"):T("清进度","Clear"),
        T("删除文件","Delete")
    };
    int bpx=ui_px(22);
    for (int i=0;i<4;i++) bpx=ui_fit_px(bpx,128,52,btns[i]);
    for (int i=0;i<4;i++) {
        mogo_rect_t br=detail_btn_rect(i);
        shelf_control_frame(p,br,10,0,15);
        ui_line_px(p.c,br.x+br.w/2,br.y+br.h/2,br.w-16,52,bpx,btns[i],ALIGN_CENTER,0,15,UI_FIT);
    }
}

static void draw_pager(painter_t p,const shelf_t *s,int count,int page,int pages,bool english) {
    char line[64];
    snprintf(line,sizeof line,T("%d本书 · %02d/%02d","%d books · %02d/%02d"),count,page+1,pages);
    int cy=s->selecting?1052:1031;
    int icon_sz=s->selecting?34:36;
    ui_line_px(p.c,342,cy,s->selecting?264:260,s->selecting?52:44,ui_px(s->selecting?24:21),line,ALIGN_CENTER,0,15,UI_FIT);
    for (int i=0;i<4;i++) {
        mogo_rect_t r=pager(s,i);
        bool enabled=i<2?page>0:page+1<pages;
        shelf_icon_draw(p,i,r.x+r.w/2,r.y+r.h/2,icon_sz,enabled?0:9);
    }
}

void shelf_draw(painter_t p,const shelf_t *s,bool available,bool english) {
    if (shelf_is_category_panel(s)) { shelf_cat_draw(p,s,english); return; }
    if (s->panel==SH_SEARCH) { draw_search_page(p,s,english); return; }
    char line[128];
    int n=shelf_rows(s),count=s->visible;
    int page=s->page,pages=count?(count+n-1)/n:1;
    int total=selected(s);
    const char *favorite=all_favorite(s)?T("取消收藏","Unfavorite"):T("收藏","Favorite");
    const char *hide=s->hidden?T("恢复","Restore"):T("移出","Hide");

    if (s->bulk) {
        page_back_icon(p.c);
        if (total>0) snprintf(line,sizeof line,T("已选 %d 本","Selected %d"),total);
        else snprintf(line,sizeof line,"%s",T("管理书架","Manage shelf"));
        ui_line_px(p.c,108,114,392,56,ui_px(32),line,ALIGN_LEFT,0,15,UI_FIT);
        shelf_icon_draw(p,SH_IC_SEARCH,546,112,32,0);
        if (filtering(s)) rounded(p,561,89,8,8,4,0);
        shelf_icon_draw(p,SH_IC_REFRESH,614,112,30,0);

        const char *cat_lbl=category(s,english);
        const char *sort_lbl=s->sort==1?T("按最近阅读","Last read"):
            s->sort==2?T("按最近添加","Added"):T("按名称","Name");
        int strip_px=ui_fit_px(ui_px(21),146,40,cat_lbl);
        strip_px=ui_fit_px(strip_px,184,40,sort_lbl);
        if (strip_px<12) strip_px=12;
        int w0=ui_line_px(p.c,36,183,146,40,strip_px,cat_lbl,ALIGN_LEFT,0,15,UI_VALUE);
        shelf_icon_draw(p,s->panel==SH_FOLDERS?SH_IC_UP:SH_IC_DOWN,36+w0+14,183,20,4);
        box(p,216,173,1,20,11);
        int w1=ui_line_px(p.c,224,183,184,40,strip_px,sort_lbl,ALIGN_LEFT,0,15,UI_VALUE);
        shelf_icon_draw(p,SH_IC_DOWN,224+w1+14,183,20,4);
        bool toggle_clear=bulk_toggle_is_clear(s);
        if (total>0 && !toggle_clear) {
            ui_line_px(p.c,522,183,74,40,strip_px,T("清空","Clear"),ALIGN_RIGHT,6,15,UI_FIT);
            ui_line_px(p.c,648,183,118,40,strip_px,T("本页全选","Select page"),ALIGN_RIGHT,0,15,UI_FIT);
        } else {
            const char *sel_lbl=toggle_clear?T("清空已选","Clear"):T("本页全选","Select page");
            ui_line_px(p.c,648,183,128,40,strip_px,sel_lbl,ALIGN_RIGHT,
                       (!toggle_clear && !s->visible)?9:0,15,UI_FIT);
        }
        box(p,36,216,612,2,0);
        if (filtering(s)) draw_filter_pill(p,s,english);
        int page_start=page*BULK_ROWS;
        int page_items=count>page_start?count-page_start:0;
        if (page_items>BULK_ROWS) page_items=BULK_ROWS;
        for (int i=0;i<page_items;i++)
            draw_bulk_row(p,s,i,page_items,s->store.items+page_start+i,english);
        if (!count)
            ui_line_px(p.c,342,570,580,48,ui_px(25),!available?T("请插入 TF 卡","Insert a TF card"):
                       filtering(s)?T("当前筛选没有图书","No matches"):T("暂无书籍","No books"),
                       ALIGN_CENTER,0,15,UI_FIT);
        if (s->panel!=SH_INITIALS) {
            draw_pager(p,s,count,page,pages,english);
            box(p,36,1092,612,2,0);
            int dock_ink=total>0?0:9;
            const char *acts[4]={T("归类","Classify"),T("清进度","Clear"),hide,T("删除","Delete")};
            const int icons[4]={SH_IC_FOLDER_INPUT,SH_IC_UNDO,SH_IC_EYE_CLOSED,SH_IC_TRASH};
            int act_px=ui_px(20);
            for (int i=0;i<4;i++) act_px=ui_fit_px(act_px,140,32,acts[i]);
            for (int i=0;i<4;i++) {
                int cx=36+i*153+76;
                shelf_icon_draw(p,icons[i],cx,1130,30,dock_ink);
                ui_line_px(p.c,cx,1172,144,32,act_px,acts[i],ALIGN_CENTER,dock_ink,15,UI_FIT);
            }
        }
    } else {
        if (s->selecting) {
            snprintf(line,sizeof line,T("已选 %d 本","Selected %d"),total);
            ui_line_px(p.c,36,120,256,64,ui_px(34),line,ALIGN_LEFT,0,15,UI_FIT);
            if (*s->category) {
                shelf_control_frame(p,(mogo_rect_t){316,80,80,80},8,total>0?5:9,15);
                shelf_icon_draw(p,SH_IC_ELLIPSIS,356,120,34,total>0?0:9);
            }
            shelf_control_frame(p,(mogo_rect_t){420,80,80,80},8,5,15);
            shelf_icon_draw(p,SH_IC_SEARCH,460,120,34,0);
            if (filtering(s)) rounded(p,478,94,8,8,4,0);
            shelf_control_frame(p,(mogo_rect_t){524,80,124,80},8,5,15);
            ui_line_px(p.c,586,120,116,64,ui_px(24),T("取消","Cancel"),ALIGN_CENTER,0,15,UI_FIT);
            shelf_control_frame(p,(mogo_rect_t){36,184,356,76},8,5,15);
            ui_line_px(p.c,52,222,280,58,ui_px(24),category(s,english),ALIGN_LEFT,0,15,UI_VALUE);
            shelf_icon_draw(p,s->panel==SH_FOLDERS?SH_IC_UP:SH_IC_DOWN,360,222,26,0);
            shelf_selection_button(p,(mogo_rect_t){416,184,232,76},22,
                                   page_selected(s)?T("清空","Clear"):T("全选本页","Select page"),count>0,false);
        } else {
            const char *cat_name=category(s,english);
            bool builtin=s->hidden || s->uncategorized || !*s->category;
            int tw=ui_line_px(p.c,36,120,282,64,ui_px(34),cat_name,ALIGN_LEFT,0,15,builtin?UI_FIT:UI_VALUE);
            shelf_icon_draw(p,s->panel==SH_FOLDERS?SH_IC_UP:SH_IC_DOWN,36+tw+27,120,26,0);
            shelf_icon_draw(p,SH_IC_SEARCH,424,120,34,0);
            if (filtering(s)) rounded(p,442,94,8,8,4,0);
            const char *sel_l=T("选择","Select"),*mgr_l=T("管理","Manage");
            int act_px=ui_fit_px(ui_px(24),76,72,sel_l);
            act_px=ui_fit_px(act_px,76,72,mgr_l);
            ui_line_px(p.c,516,120,76,72,act_px,sel_l,ALIGN_CENTER,0,15,UI_FIT);
            ui_line_px(p.c,608,120,76,72,act_px,mgr_l,ALIGN_CENTER,0,15,UI_FIT);
        }
        if (s->prefs.style==SH_NOTEPAD) shelf_paper(p,s->selecting,english);
        if (s->prefs.style==SH_LIST)
            shelf_control_frame(p,(mogo_rect_t){36,s->selecting?280:184,612,s->selecting?720:788},20,5,15);
        for (int i=0;i<n && page*n+i<count;i++)
            book(p,s,i,s->store.items+page*n+i,english);
        if (count) furniture(p,s);
        if (s->selecting && s->prefs.style!=SH_NOTEPAD) {
            for (int i=0;i<n && page*n+i<count;i++) {
                mogo_rect_t card=cell(s,i);
                if (s->panel==SH_INITIALS && card.y>=752) continue;
                mogo_rect_t check={card.x+12,card.y+10,38,38};
                shelf_control_frame(p,check,5,0,15);
                if (s->store.items[page*n+i].selected)
                    shelf_icon_draw(p,SH_IC_CHECK,check.x+19,check.y+19,32,0);
            }
        }
        if (!count)
            ui_line_px(p.c,342,s->panel==SH_INITIALS?470:540,580,48,ui_px(25),
                       !available?T("请插入 TF 卡","Insert a TF card"):
                       filtering(s)?T("当前筛选没有图书","No matches"):T("暂无书籍","No books"),
                       ALIGN_CENTER,0,15,UI_FIT);
        if (s->panel!=SH_INITIALS) {
            draw_pager(p,s,count,page,pages,english);
            if (s->selecting) {
                char rev[64],cls[64];
                snprintf(rev,sizeof rev,T("查看已选 (%d)","Review (%d)"),total);
                snprintf(cls,sizeof cls,T("归类 %d 本","Classify %d"),total);
                shelf_selection_button(p,(mogo_rect_t){36,1100,278,96},26,rev,true,false);
                shelf_selection_button(p,(mogo_rect_t){338,1100,310,96},28,cls,total>0,true);
            } else {
                draw_filter_pill(p,s,english);
            }
        }
    }

    if (s->failed || s->store.damaged || s->store.incomplete) {
        box(p,24,901,636,86,0);
        ui_line_px(p.c,342,944,610,52,ui_px(22),
                   s->store.damaged?T("书架记录异常，仅可浏览","Damaged shelf data. Read only"):
                   s->store.incomplete?T("扫描不完整，仅可浏览","Partial scan. Read only"):
                   T("未能确认保存，请重试或重新扫描","Save unconfirmed. Retry or rescan"),
                   ALIGN_CENTER,15,0,UI_FIT);
    }
    if (s->panel==SH_INITIALS) draw_initials_drawer(p,s,english);
    if (s->panel==SH_FOLDERS) draw_category_menu(p,s,english);
    if (s->panel==SH_DETAIL) draw_detail_card(p,s,favorite,english);
    if (s->panel==SH_CONFIRM) draw_confirm_sheet(p,s,total,english);
}
