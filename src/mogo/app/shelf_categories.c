// SPDX-License-Identifier: GPL-3.0-only
/* Category management, book picking, reordering and delete-preview screens aligned with E4P book_category_ui. */
#include "shelf_internal.h"
#include "cover/thumbnail.h"
#include "reader_input.h"
#include "book/book_shelf_categories.h"
#include "book/book_search.h"
#include <stdio.h>
#include <string.h>
#define T(zh,en) (english?(en):(zh))
#define CAT_KEYS_Y 560

static bool hit(mogo_rect_t r,int x,int y) {
    return r.w>0 && r.h>0 && x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}
static int cat_rows(bool books) {
    int px=ui_px(28);
    return books?(px>44?3:px>32?4:5):(px>44?4:px>32?5:7);
}
static mogo_rect_t cat_row_rect(int row) {
    int h=728/cat_rows(false);
    return (mogo_rect_t){36,224+h*row,612,h};
}
static mogo_rect_t cat_book_rect(const shelf_t *s,int row) {
    int top=s->cat_notice[0]?452:380;
    int h=(1004-top)/cat_rows(true);
    return (mogo_rect_t){36,top+h*row,612,h};
}
static mogo_rect_t cat_select_rect(bool results) {
    return results?(mogo_rect_t){338,284,310,76}:(mogo_rect_t){36,284,278,76};
}
static mogo_rect_t cat_field_rect(void) { return (mogo_rect_t){36,294,612,88}; }
static mogo_rect_t cat_pager_rect(int i) {
    static const int xs[]={36,124,488,576};
    return (mogo_rect_t){xs[i],1020,72,64};
}

static void copy_utf8(char *out,size_t cap,const char *src) {
    if (!cap) return;
    if (!src) { out[0]=0; return; }
    size_t n=strlen(src);
    if (n>=cap) {
        n=cap-1;
        while (n && ((unsigned char)src[n]&0xc0u)==0x80u) --n;
    }
    memcpy(out,src,n);
    out[n]=0;
}

static int cat_list_total(const shelf_t *s) {
    if (s->panel==SH_CAT_FILTER) return s->store.folder_count+2; /* All + Uncategorized + folders */
    if (s->cat_picker) return s->store.folder_count+1;           /* Uncategorized + folders */
    return s->store.folder_count;                                /* folders only */
}
/* Map list ordinal to folder index: -2 = All, -1 = Uncategorized, >=0 = store.folders[idx]. */
static int cat_list_entry(const shelf_t *s,int ordinal) {
    if (ordinal<0 || ordinal>=cat_list_total(s)) return -3;
    if (s->panel==SH_CAT_FILTER) return ordinal-2;
    if (s->cat_picker) return ordinal-1;
    return ordinal;
}
static int cat_list_pages(const shelf_t *s) {
    int total=cat_list_total(s),rows=cat_rows(false);
    return total?(total+rows-1)/rows:1;
}

static bool cat_book_matches(const shelf_t *s,int i) {
    const book_shelf_entry_t *b=s->store.items+i;
    if (b->hidden) return false;
    if (s->cat_review) return b->selected;
    char folder[97];
    shelf_book_folder_name(s,b->path,folder,sizeof folder);
    if (!s->cat_selecting_only && s->cat_dest[0] && !strcmp(folder,s->cat_dest)) return false;
    if (s->cat_filter==0 && folder[0]) return false;
    if (s->cat_filter>=1) {
        int fi=s->cat_filter-1;
        if (fi>=s->store.folder_count || strcmp(folder,s->store.folders[fi])) return false;
    }
    if (s->cat_query[0] && !book_search_match(b->name,s->cat_query)) return false;
    return true;
}
static int cat_book_count(const shelf_t *s) {
    int n=0;
    for (int i=0;i<s->store.count;i++) if (cat_book_matches(s,i)) ++n;
    return n;
}
static int cat_book_at(const shelf_t *s,int ordinal) {
    for (int i=0;i<s->store.count;i++) if (cat_book_matches(s,i) && ordinal--==0) return i;
    return -1;
}
int shelf_cat_visible_item(const shelf_t *s,int row) {
    if (!s || s->panel!=SH_CAT_BOOKS || row<0) return -1;
    int rows=cat_rows(true),n=cat_book_count(s);
    if (row>=rows) return -1;
    int page=book_shelf_saved_page(s->cat_page,n,rows);
    return cat_book_at(s,page*rows+row);
}
static int cat_folder_index(const shelf_t *s,const char *name) {
    if (!name || !*name) return -1;
    for (int i=0;i<s->store.folder_count;i++)
        if (!strcmp(s->store.folders[i],name)) return i;
    return -1;
}
static const char *cat_error_text(file_tree_err_t err,bool english) {
    switch (err) {
    case FT_ERR_ARG: return T("名称须为 1 至 24 字，且不能重复系统分类","Use 1-24 valid characters, not reserved names");
    case FT_ERR_EXISTS: return T("同名分类或目标文件已存在","Target name or file already exists");
    case FT_ERR_NOT_FOUND: return T("原书或目标目录不存在，请重扫","Source or folder missing; rescan");
    case FT_ERR_UNSUPPORTED: return T("含其他文件或子目录，无法删除","Contains subfolders or non-book files");
    case FT_ERR_SIZE: return T("路径或项目数超过上限","Path or item limit exceeded");
    case FT_ERR_NO_MEM: return T("内存不足，请减少本次选择","Not enough memory");
    default: return T("读写失败，请检查 TF 卡","Read/write failed; check TF card");
    }
}

bool shelf_is_category_panel(const shelf_t *s) {
    return s->panel>=SH_CAT_LIST && s->panel<=SH_CAT_PREVIEW;
}

void shelf_cat_open(shelf_t *s,bool picker,bool from_bulk,bool start_create) {
    shelf_plan_clear(&s->cat_plan);
    s->cat_parent=SH_BOOKS;
    s->cat_bulk_parent=from_bulk;
    s->cat_picker=picker;
    s->cat_renaming=false;
    s->cat_review=false;
    s->cat_selecting_only=false;
    s->cat_page=0;
    s->cat_notice[0]=0;
    s->cat_query[0]=0;
    s->cat_source[0]=0;
    s->cat_dest[0]=0;
    s->panel=SH_CAT_LIST;
    if (start_create) {
        s->cat_edit_parent=SH_CAT_LIST;
        s->cat_renaming=false;
        s->cat_draft[0]=0;
        ui_text_edit_init(&s->cat_input,s->cat_draft,sizeof s->cat_draft);
        ui_keyboard_begin(&s->cat_input,false);
        s->panel=SH_CAT_EDIT;
    }
}

void shelf_cat_open_books(shelf_t *s,const char *dest_folder,bool selecting_only) {
    shelf_plan_clear(&s->cat_plan);
    copy_utf8(s->cat_dest,sizeof s->cat_dest,dest_folder?dest_folder:"");
    s->cat_selecting_only=selecting_only;
    s->cat_picker=false;
    s->cat_review=selecting_only;
    s->cat_filter=selecting_only?-1:0; /* Review: All; Add: Uncategorized first like E4P */
    s->cat_page=0;
    s->cat_query[0]=0;
    s->cat_notice[0]=0;
    s->panel=SH_CAT_BOOKS;
}

static void cat_open_edit(shelf_t *s,bool rename) {
    s->cat_edit_parent=s->panel;
    s->cat_renaming=rename;
    copy_utf8(s->cat_draft,sizeof s->cat_draft,rename?s->cat_source:"");
    ui_text_edit_init(&s->cat_input,s->cat_draft,sizeof s->cat_draft);
    ui_keyboard_begin(&s->cat_input,false);
    s->cat_notice[0]=0;
    s->panel=SH_CAT_EDIT;
}

static void draw_button(painter_t p,mogo_rect_t r,const char *text) {
    shelf_control_frame(p,r,8,0,15);
    int px=ui_px(28);
    if (px>r.h-24) px=r.h-24;
    ui_line_px(p.c,r.x+r.w/2,r.y+r.h/2,r.w-24,r.h-12,px,text,ALIGN_CENTER,0,15,UI_FIT);
}

static void draw_simple_pager(painter_t p,int page,int pages,int y) {
    char pg[32];
    snprintf(pg,sizeof pg,"%d / %d",page+1,pages>0?pages:1);
    ui_line_px(p.c,342,y+29,264,58,ui_px(24),pg,ALIGN_CENTER,0,15,UI_FIT);
    shelf_icon_draw(p,SH_IC_LEFT,86,y+29,36,page>0?0:11);
    shelf_icon_draw(p,SH_IC_RIGHT,598,y+29,36,page+1<pages?0:11);
}

static void draw_input_field(painter_t p,const ui_text_edit_t *edit,mogo_rect_t r) {
    shelf_control_frame(p,r,10,0,15);
    char shown[128];
    size_t cur=edit->cursor;
    size_t len=strlen(edit->text);
    if (cur>len) cur=len;
    if (len+2>sizeof shown) len=sizeof shown-2;
    if (cur>len) cur=len;
    memcpy(shown,edit->text,cur);
    shown[cur]='|';
    memcpy(shown+cur+1,edit->text+cur,len-cur+1);
    int px=ui_px(30);
    if (px>r.h-22) px=r.h-22;
    size_t start=cur;
    while (start>0) {
        size_t prev=start-1;
        while (prev && ((unsigned char)shown[prev]&0xc0u)==0x80u) --prev;
        if (ui_fixed_run(NULL,0,0,px,shown+prev,0,15,false)>r.w-32) break;
        start=prev;
    }
    ui_line_px(p.c,r.x+16,r.y+r.h/2,r.w-32,r.h-14,px,shown+start,ALIGN_LEFT,0,15,UI_VALUE);
}

static bool tap_input_field(ui_text_edit_t *edit,mogo_rect_t r,int x,int y) {
    if (!hit(r,x,y)) return false;
    int px=ui_px(30);
    if (px>r.h-22) px=r.h-22;
    int rel=x-(r.x+16);
    if (rel<=0) { ui_text_edit_place(edit,0); return true; }
    size_t len=strlen(edit->text),best=0;
    int best_dist=rel;
    for (size_t pos=0;pos<len;) {
        size_t next=ui_text_edit_next(edit->text,pos);
        int w=ui_fixed_run_n(NULL,0,0,px,edit->text,next,0,15,false);
        int d=w>rel?w-rel:rel-w;
        if (d<=best_dist) { best_dist=d; best=next; }
        pos=next;
    }
    ui_text_edit_place(edit,best);
    return true;
}

static void draw_cat_books(painter_t p,const shelf_t *s,bool english) {
    char title[160];
    if (s->cat_review) copy_utf8(title,sizeof title,T("已选图书","Selected books"));
    else snprintf(title,sizeof title,T("添加到「%s」","Add to \"%s\""),s->cat_dest);
    ui_line_px(p.c,112,120,432,80,ui_px(34),title,ALIGN_LEFT,0,15,UI_VALUE);
    shelf_control_frame(p,(mogo_rect_t){568,80,80,80},8,5,15);
    shelf_icon_draw(p,SH_IC_SEARCH,608,120,34,0);
    if (s->cat_query[0]) rounded(p,626,94,8,8,4,0);

    int rows=cat_rows(true),n=cat_book_count(s);
    mogo_rect_t filter_r={36,184,356,76};
    if (!s->cat_review) shelf_control_frame(p,filter_r,8,5,15);
    const char *filter_name=s->cat_review?T("全部已选","All selected"):
        s->cat_filter<0?T("全部书籍","All books"):
        s->cat_filter==0?T("未分类","Uncategorized"):
        (s->cat_filter-1<s->store.folder_count?s->store.folders[s->cat_filter-1]:T("全部书籍","All books"));
    ui_line_px(p.c,52,222,280,76,ui_px(26),filter_name,ALIGN_LEFT,0,15,UI_VALUE);
    if (!s->cat_review) shelf_icon_draw(p,SH_IC_DOWN,360,222,26,0);
    if (s->cat_query[0] && !s->cat_review)
        ui_line_px(p.c,416,222,232,76,ui_px(24),s->cat_query,ALIGN_LEFT,0,15,UI_VALUE);

    shelf_selection_button(p,cat_select_rect(false),22,T("全选本页","Select page"),n>0,false);
    char res_lbl[64];
    snprintf(res_lbl,sizeof res_lbl,T("全选结果 (%d)","Select all (%d)"),n);
    shelf_selection_button(p,cat_select_rect(true),22,res_lbl,n>0,false);
    if (s->cat_notice[0])
        ui_line_px(p.c,36,408,612,56,ui_px(22),s->cat_notice,ALIGN_LEFT,0,15,UI_VALUE);

    int page=book_shelf_saved_page(s->cat_page,n,rows);
    int pages=n?(n+rows-1)/rows:1;
    for (int row=0;row<rows;row++) {
        int index=cat_book_at(s,page*rows+row);
        if (index<0) break;
        const book_shelf_entry_t *b=s->store.items+index;
        mogo_rect_t r=cat_book_rect(s,row);
        int cy=r.y+r.h/2;
        mogo_rect_t ck={36,cy-17,34,34};
        shelf_control_frame(p,ck,5,5,15);
        if (b->selected) shelf_icon_draw(p,SH_IC_CHECK,53,cy,30,0);
        mogo_rect_t cov={92,r.y+(r.h-88)/2,64,88};
        const shelf_cover_t *slot=s->store.covers+row;
        if (slot->pixels && slot->id==b->art_id) {
            for (int j=0;j<cov.h;j++) for (int k=0;k<cov.w;k++) {
                int at=(j*COVER_H/cov.h)*COVER_W+k*COVER_W/cov.w;
                int gray=(slot->pixels[at/2]>>((at&1)?0:4))&15;
                mogo_pixel(p.c,cov.x+k,cov.y+j,(uint8_t)gray);
            }
            box(p,cov.x,cov.y,cov.w,1,0);
            box(p,cov.x,cov.y+cov.h-1,cov.w,1,0);
            box(p,cov.x,cov.y,1,cov.h,0);
            box(p,cov.x+cov.w-1,cov.y,1,cov.h,0);
        } else {
            shelf_thin_frame(p,cov,0,7,15);
            shelf_icon_draw(p,SH_IC_BOOK_OPEN,cov.x+32,cov.y+44,28,7);
        }
        ui_line_px(p.c,182,r.y+r.h*3/10,400,r.h*3/5-4,ui_px(27),b->name,ALIGN_LEFT,0,15,UI_VALUE);
        shelf_icon_draw(p,SH_IC_ELLIPSIS,620,cy,28,0);
        char folder[97];
        shelf_book_folder_name(s,b->path,folder,sizeof folder);
        ui_line_px(p.c,182,r.y+r.h*4/5,466,r.h*2/5-4,ui_px(21),
                   folder[0]?folder:T("未分类","Uncategorized"),ALIGN_LEFT,5,15,UI_VALUE);
        box(p,36,r.y+r.h-1,612,1,11);
    }
    if (!n) {
        ui_line_px(p.c,342,532,612,80,ui_px(28),
                   s->cat_review?T("尚未选择图书","No books selected"):T("当前筛选没有可添加图书","No books to add"),
                   ALIGN_CENTER,0,15,UI_FIT);
        if (!s->cat_review) draw_button(p,(mogo_rect_t){180,610,324,76},T("全部书籍","All books"));
    }

    unsigned sel=(unsigned)book_shelf_selected_count(s->store.items,s->store.count);
    char pg[32];
    snprintf(pg,sizeof pg,"%d / %d",page+1,pages);
    ui_line_px(p.c,342,1052,264,64,ui_px(24),pg,ALIGN_CENTER,0,15,UI_FIT);
    for (int i=0;i<4;i++) {
        mogo_rect_t pr=cat_pager_rect(i);
        bool en=i<2?page>0:page+1<pages;
        shelf_icon_draw(p,i,pr.x+pr.w/2,pr.y+pr.h/2,34,en?0:9);
    }
    char left_lbl[64],right_lbl[64];
    snprintf(left_lbl,sizeof left_lbl,T("%s %u 本","%s %u"),
             s->cat_review?T("返回选书","Back"):T("已选","Selected"),sel);
    snprintf(right_lbl,sizeof right_lbl,T("%s %u 本","%s %u"),
             s->cat_selecting_only?T("归类","Classify"):T("添加","Add"),sel);
    shelf_selection_button(p,(mogo_rect_t){36,1100,278,96},26,left_lbl,true,false);
    shelf_selection_button(p,(mogo_rect_t){338,1100,310,96},28,right_lbl,sel>0,true);
}

void shelf_cat_draw(painter_t p,const shelf_t *s,bool english) {
    page_back_icon(p.c);
    if (s->panel==SH_CAT_BOOKS) { draw_cat_books(p,s,english); return; }

    if (s->panel==SH_CAT_PREVIEW) {
        const shelf_plan_t *pl=&s->cat_plan;
        const char *labels[]={
            T("移动原书","Move book"),
            T("删除空文件夹","Remove empty folder"),
            T("冲突：不会执行","Conflict: blocked")
        };
        ui_line_px(p.c,336,112,448,65,ui_px(32),
                   pl->error!=FT_OK?T("整理冲突","Conflict"):T("删除分类预览","Delete category preview"),
                   ALIGN_CENTER,0,15,UI_FIT);
        char summary[110];
        snprintf(summary,sizeof summary,T("移动 %u 本 · %s","Move %u books · %s"),
                 pl->moves,pl->error!=FT_OK?T("预检未通过","Blocked"):T("未写入","Preview"));
        ui_line_px(p.c,342,198,620,64,ui_px(26),summary,ALIGN_CENTER,0,15,UI_FIT);
        if (pl->count && s->cat_page>=0 && (unsigned)s->cat_page<pl->count) {
            const shelf_plan_item_t *it=pl->items+s->cat_page;
            ui_line_px(p.c,342,280,620,64,ui_px(28),labels[it->action],ALIGN_CENTER,0,15,UI_FIT);
            ui_wrap(p.c,(mogo_rect_t){36,322,612,200},26,it->from,6,ALIGN_LEFT,0);
            if (it->to[0]) ui_wrap(p.c,(mogo_rect_t){36,545,612,205},26,it->to,6,ALIGN_LEFT,0);
        }
        if (s->cat_notice[0])
            ui_line_px(p.c,36,790,620,64,ui_px(22),s->cat_notice,ALIGN_LEFT,0,15,UI_VALUE);
        draw_button(p,(mogo_rect_t){36,850,274,82},T("返回","Back"));
        if (pl->error==FT_OK)
            draw_button(p,(mogo_rect_t){338,850,310,82},T("移回并删除","Move & Delete"));
        draw_simple_pager(p,s->cat_page,pl->count?(int)pl->count:1,982);
        return;
    }

    if (s->panel==SH_CAT_BOOK_INFO) {
        ui_line_px(p.c,339,109,446,60,ui_px(34),T("图书信息","Book info"),ALIGN_CENTER,0,15,UI_FIT);
        if (s->cat_book_info>=0 && s->cat_book_info<s->store.count) {
            const book_shelf_entry_t *b=s->store.items+s->cat_book_info;
            ui_wrap(p.c,(mogo_rect_t){36,210,612,590},32,b->name,12,ALIGN_LEFT,0);
            char folder[97];
            shelf_book_folder_name(s,b->path,folder,sizeof folder);
            ui_wrap(p.c,(mogo_rect_t){36,822,612,150},26,folder[0]?folder:T("未分类","Uncategorized"),3,ALIGN_LEFT,0);
            draw_button(p,(mogo_rect_t){180,1004,324,80},
                        b->selected?T("取消选择","Unselect"):T("选择图书","Select book"));
        }
        return;
    }

    const char *title=s->panel==SH_CAT_EDIT?(s->cat_renaming?T("修改分类","Rename category"):T("新增分类","New category")):
        s->panel==SH_CAT_ACTIONS?T("分类操作","Category actions"):
        s->panel==SH_CAT_ORDER?T("调整顺序","Reorder"):
        s->panel==SH_CAT_FILTER?T("筛选分类","Filter category"):
        s->panel==SH_CAT_SEL_ACTIONS?T("已选操作","Selected actions"):
        s->cat_picker?T("归入分类","Assign category"):T("管理分类","Manage categories");
    ui_line_px(p.c,339,109,446,60,ui_px(34),title,ALIGN_CENTER,0,15,UI_FIT);
    box(p,36,200,612,1,7);
    if (s->cat_notice[0])
        ui_line_px(p.c,36,172,612,44,ui_px(22),s->cat_notice,ALIGN_LEFT,0,15,UI_VALUE);

    if (s->panel==SH_CAT_SEL_ACTIONS) {
        ui_line_px(p.c,342,260,612,76,ui_px(34),s->cat_source,ALIGN_CENTER,0,15,UI_VALUE);
        draw_button(p,(mogo_rect_t){36,332,612,88},T("移出本类","Remove from category"));
        draw_button(p,(mogo_rect_t){36,444,612,88},T("归类","Classify"));
        return;
    }

    if (s->panel==SH_CAT_EDIT) {
        shelf_icon_draw(p,SH_IC_CHECK,620,108,36,ui_keyboard_pending()?9:0);
        ui_line_px(p.c,36,248,612,56,ui_px(28),T("分类名称","Category name"),ALIGN_LEFT,0,15,UI_FIT);
        draw_input_field(p,&s->cat_input,cat_field_rect());
        ui_keyboard_draw(&p,CAT_KEYS_Y);
        return;
    }

    if (s->panel==SH_CAT_ACTIONS || s->panel==SH_CAT_ORDER) {
        ui_line_px(p.c,342,260,612,76,ui_px(34),s->cat_source,ALIGN_CENTER,0,15,UI_VALUE);
        if (s->panel==SH_CAT_ACTIONS) {
            const char *labels[]={
                T("添加图书","Add books"),
                T("修改名称","Rename"),
                T("调整顺序","Reorder"),
                T("删除分类","Delete category")
            };
            for (int i=0;i<4;i++)
                draw_button(p,(mogo_rect_t){36,332+i*112,612,88},labels[i]);
        } else {
            int pos=cat_folder_index(s,s->cat_source);
            shelf_icon_draw(p,SH_IC_UP,342,412,46,pos>0?0:9);
            shelf_icon_draw(p,SH_IC_DOWN,342,572,46,pos>=0 && pos+1<s->store.folder_count?0:9);
            char pos_s[64];
            snprintf(pos_s,sizeof pos_s,"%d / %d",pos>=0?pos+1:0,s->store.folder_count);
            ui_line_px(p.c,342,708,612,72,ui_px(28),pos_s,ALIGN_CENTER,0,15,UI_FIT);
        }
        return;
    }

    if (s->panel!=SH_CAT_FILTER)
        shelf_icon_draw(p,SH_IC_PLUS,620,108,36,0);
    int rows=cat_rows(false);
    int total=cat_list_total(s);
    int pages=cat_list_pages(s);
    int page=s->cat_page;
    if (page>=pages) page=pages-1;
    if (page<0) page=0;
    for (int row=0;row<rows;row++) {
        int entry=cat_list_entry(s,page*rows+row);
        if (entry<-2) break;
        mogo_rect_t r=cat_row_rect(row);
        int cy=r.y+r.h/2;
        bool builtin=entry<0;
        shelf_icon_draw(p,builtin?SH_IC_LIBRARY:SH_IC_FOLDER,60,cy,30,0);
        const char *name=entry==-2?T("全部书籍","All books"):
            entry==-1?T("未分类","Uncategorized"):s->store.folders[entry];
        int count_idx=entry==-2?0:entry==-1?1:entry+3;
        ui_line_px(p.c,96,cy,402,r.h,ui_px(28),name,ALIGN_LEFT,0,15,UI_VALUE);
        char cnt[20];
        snprintf(cnt,sizeof cnt,"%d",shelf_category_book_count(s,count_idx));
        ui_line_px(p.c,548,cy,72,r.h,ui_px(22),cnt,ALIGN_CENTER,0,15,UI_FIT);
        if (!s->cat_picker && s->panel!=SH_CAT_FILTER)
            shelf_icon_draw(p,SH_IC_ELLIPSIS,620,cy,28,0);
        box(p,36,r.y+r.h-1,612,1,11);
    }
    if (!s->cat_picker && s->panel==SH_CAT_LIST && total==0)
        ui_line_px(p.c,342,470,612,100,ui_px(28),T("暂无分类","No categories"),ALIGN_CENTER,0,15,UI_FIT);
    draw_simple_pager(p,page,pages,982);
}

enum {
    CATH_NONE=0, CATH_BACK, CATH_TOP_RIGHT, CATH_KEY, CATH_FIELD,
    CATH_BTN0, CATH_BTN1, CATH_BTN2, CATH_BTN3,
    CATH_UP, CATH_DOWN, CATH_PREV, CATH_NEXT,
    CATH_FILTER, CATH_SEL_PAGE, CATH_SEL_ALL, CATH_RESET_FILTER, CATH_REVIEW, CATH_SUBMIT,
    CATH_PAGER=40, CATH_ROW=50, CATH_ROW_MORE=70
};

int shelf_cat_hit(const shelf_t *s,int x,int y) {
    if (y<145 && x<120) return CATH_BACK;
    if (s->panel==SH_CAT_EDIT) {
        if (y>=CAT_KEYS_Y) return CATH_KEY;
        if (y<145 && x>568) return CATH_TOP_RIGHT;
        if (hit(cat_field_rect(),x,y)) return CATH_FIELD;
        return CATH_NONE;
    }
    if (s->panel==SH_CAT_BOOK_INFO) {
        return hit((mogo_rect_t){180,1004,324,80},x,y)?CATH_BTN0:CATH_NONE;
    }
    if (s->panel==SH_CAT_SEL_ACTIONS) {
        if (hit((mogo_rect_t){36,332,612,88},x,y)) return CATH_BTN0;
        if (hit((mogo_rect_t){36,444,612,88},x,y)) return CATH_BTN1;
        return CATH_NONE;
    }
    if (s->panel==SH_CAT_PREVIEW) {
        if (hit((mogo_rect_t){36,850,274,82},x,y)) return CATH_BTN0;
        if (s->cat_plan.error==FT_OK && hit((mogo_rect_t){338,850,310,82},x,y)) return CATH_BTN1;
        if (y>=982 && y<1040) return x<180?CATH_PREV:x>504?CATH_NEXT:CATH_NONE;
        return CATH_NONE;
    }
    if (s->panel==SH_CAT_ACTIONS) {
        for (int i=0;i<4;i++)
            if (hit((mogo_rect_t){36,332+i*112,612,88},x,y)) return CATH_BTN0+i;
        return CATH_NONE;
    }
    if (s->panel==SH_CAT_ORDER) {
        if (hit((mogo_rect_t){180,350,324,120},x,y)) return CATH_UP;
        if (hit((mogo_rect_t){180,510,324,120},x,y)) return CATH_DOWN;
        return CATH_NONE;
    }
    if (s->panel==SH_CAT_BOOKS) {
        if (hit((mogo_rect_t){568,80,80,80},x,y)) return CATH_TOP_RIGHT;
        if (!s->cat_review && hit((mogo_rect_t){36,184,356,76},x,y)) return CATH_FILTER;
        if (hit(cat_select_rect(false),x,y)) return CATH_SEL_PAGE;
        if (hit(cat_select_rect(true),x,y)) return CATH_SEL_ALL;
        if (hit((mogo_rect_t){36,1100,278,96},x,y)) return CATH_REVIEW;
        if (hit((mogo_rect_t){338,1100,310,96},x,y)) return CATH_SUBMIT;
        for (int i=0;i<4;i++) if (hit(cat_pager_rect(i),x,y)) return CATH_PAGER+i;
        int n=cat_book_count(s);
        if (!n && !s->cat_review && hit((mogo_rect_t){180,610,324,76},x,y)) return CATH_RESET_FILTER;
        int rows=cat_rows(true);
        for (int row=0;row<rows;row++)
            if (hit(cat_book_rect(s,row),x,y)) return x>=584?CATH_ROW_MORE+row:CATH_ROW+row;
        return CATH_NONE;
    }
    if (s->panel==SH_CAT_LIST || s->panel==SH_CAT_FILTER) {
        if (s->panel!=SH_CAT_FILTER && y<145 && x>568) return CATH_TOP_RIGHT;
        if (y>=982 && y<1040) return x<180?CATH_PREV:x>504?CATH_NEXT:CATH_NONE;
        int rows=cat_rows(false);
        for (int row=0;row<rows;row++)
            if (hit(cat_row_rect(row),x,y))
                return (!s->cat_picker && s->panel!=SH_CAT_FILTER && x>=584)?CATH_ROW_MORE+row:CATH_ROW+row;
    }
    return CATH_NONE;
}

shelf_action_t shelf_cat_back(shelf_t *s) {
    s->cat_notice[0]=0;
    if (s->panel==SH_CAT_EDIT) {
        ui_keyboard_end();
        s->panel=s->cat_edit_parent;
        return SH_STAY;
    }
    if (s->panel==SH_CAT_PREVIEW) {
        shelf_plan_clear(&s->cat_plan);
        s->panel=s->cat_preview_parent;
        s->cat_page=s->cat_preview_parent_page;
        return SH_STAY;
    }
    if (s->panel==SH_CAT_BOOK_INFO) { s->panel=SH_CAT_BOOKS; return SH_STAY; }
    if (s->panel==SH_CAT_FILTER) { s->panel=SH_CAT_BOOKS; s->cat_page=s->cat_book_page; return SH_STAY; }
    if (s->panel==SH_CAT_BOOKS) {
        if (s->cat_review && !s->cat_selecting_only) { s->cat_review=false; s->cat_page=0; return SH_STAY; }
        bool adding=!s->cat_selecting_only && s->cat_dest[0];
        if (!s->cat_bulk_parent || adding) book_shelf_clear_selection(s->store.items,s->store.count);
        if (adding) {
            s->selecting=false; s->bulk=false;
            shelf_select_folder_by_name(s,s->cat_dest,false);
        }
        s->panel=SH_BOOKS;
        return SH_STAY;
    }
    if (s->panel==SH_CAT_ORDER) { s->panel=SH_CAT_ACTIONS; return SH_STAY; }
    if (s->panel==SH_CAT_ACTIONS) { s->panel=SH_CAT_LIST; return SH_STAY; }
    if (!s->cat_bulk_parent) book_shelf_clear_selection(s->store.items,s->store.count);
    s->panel=SH_BOOKS;
    return SH_STAY;
}

void shelf_cat_turn(shelf_t *s,int delta) {
    if (s->panel==SH_CAT_PREVIEW) {
        int next=s->cat_page+delta;
        if (next>=0 && (unsigned)next<s->cat_plan.count) s->cat_page=next;
    } else if (s->panel==SH_CAT_BOOKS) {
        int rows=cat_rows(true),n=cat_book_count(s);
        s->cat_page=book_shelf_saved_page(s->cat_page+delta,n,rows);
    } else if (s->panel==SH_CAT_LIST || s->panel==SH_CAT_FILTER) {
        int pages=cat_list_pages(s);
        int next=s->cat_page+delta;
        if (next>=0 && next<pages) s->cat_page=next;
    }
}

static shelf_action_t submit_cat_name(shelf_t *s) {
    if (ui_keyboard_pending()) {
        copy_utf8(s->cat_notice,sizeof s->cat_notice,"请先选择候选字");
        return SH_STAY;
    }
    char clean[97];
    if (!file_tree_trim_name(s->cat_draft,clean,sizeof clean) || !file_tree_category_name_valid(clean)) {
        copy_utf8(s->cat_notice,sizeof s->cat_notice,"名称须为1至24字，且不能重复系统分类");
        return SH_STAY;
    }
    copy_utf8(s->cat_draft,sizeof s->cat_draft,clean);
    return s->cat_renaming?SH_CAT_RENAME:SH_CAT_CREATE;
}

shelf_action_t shelf_cat_tap(shelf_t *s,int x,int y,bool hold,uint32_t now) {
    int id=shelf_cat_hit(s,x,y);
    if (hold) {
        if (s->panel==SH_CAT_BOOKS && (id>=CATH_ROW && id<CATH_ROW+10)) {
            int rows=cat_rows(true),n=cat_book_count(s);
            int page=book_shelf_saved_page(s->cat_page,n,rows);
            int idx=cat_book_at(s,page*rows+(id-CATH_ROW));
            if (idx>=0) { s->cat_book_info=idx; s->panel=SH_CAT_BOOK_INFO; }
        }
        return SH_STAY;
    }
    if (id==CATH_BACK) return shelf_cat_back(s);

    if (s->panel==SH_CAT_EDIT) {
        if (id==CATH_TOP_RIGHT) return submit_cat_name(s);
        if (id==CATH_FIELD) { tap_input_field(&s->cat_input,cat_field_rect(),x,y); return SH_STAY; }
        if (id==CATH_KEY && ui_keyboard_tap(x,y,CAT_KEYS_Y,now)==UI_KEYBOARD_DONE) return submit_cat_name(s);
        return SH_STAY;
    }
    if (s->panel==SH_CAT_BOOK_INFO) {
        if (id==CATH_BTN0 && s->cat_book_info>=0 && s->cat_book_info<s->store.count) {
            s->store.items[s->cat_book_info].selected=!s->store.items[s->cat_book_info].selected;
            s->panel=SH_CAT_BOOKS;
        }
        return SH_STAY;
    }
    if (s->panel==SH_CAT_SEL_ACTIONS) {
        if (!book_shelf_selected_count(s->store.items,s->store.count)) return SH_STAY;
        if (id==CATH_BTN0) return SH_CAT_UNCLASSIFY;
        if (id==CATH_BTN1) { s->panel=SH_CAT_LIST; s->cat_picker=true; s->cat_page=0; }
        return SH_STAY;
    }
    if (s->panel==SH_CAT_PREVIEW) {
        if (id==CATH_BTN0) return shelf_cat_back(s);
        if (id==CATH_BTN1 && s->cat_plan.error==FT_OK) return SH_CAT_EXEC_DELETE;
        if (id==CATH_PREV || id==CATH_NEXT) shelf_cat_turn(s,id==CATH_NEXT?1:-1);
        return SH_STAY;
    }
    if (s->panel==SH_CAT_ACTIONS) {
        if (id==CATH_BTN0) {
            book_shelf_clear_selection(s->store.items,s->store.count);
            shelf_cat_open_books(s,s->cat_source,false);
            return SH_STAY;
        }
        if (id==CATH_BTN1) { cat_open_edit(s,true); return SH_STAY; }
        if (id==CATH_BTN2) { s->panel=SH_CAT_ORDER; s->cat_notice[0]=0; return SH_STAY; }
        if (id==CATH_BTN3) {
            s->cat_preview_parent=SH_CAT_ACTIONS;
            s->cat_preview_parent_page=s->cat_page;
            return SH_CAT_PREP_DELETE;
        }
        return SH_STAY;
    }
    if (s->panel==SH_CAT_ORDER) {
        if (id==CATH_UP || id==CATH_DOWN) {
            s->cat_order_delta=id==CATH_UP?-1:1;
            return SH_CAT_REORDER;
        }
        return SH_STAY;
    }
    if (s->panel==SH_CAT_BOOKS) {
        int rows=cat_rows(true),n=cat_book_count(s);
        s->cat_page=book_shelf_saved_page(s->cat_page,n,rows);
        if (id==CATH_TOP_RIGHT) {
            s->search_parent=SH_CAT_BOOKS;
            copy_utf8(s->draft,sizeof s->draft,s->cat_query);
            ui_text_edit_init(&s->edit,s->draft,sizeof s->draft);
            ui_keyboard_begin(&s->edit,false);
            s->panel=SH_SEARCH;
            return SH_STAY;
        }
        if (id==CATH_FILTER && !s->cat_review) {
            s->cat_book_page=s->cat_page; s->cat_page=0; s->panel=SH_CAT_FILTER;
            return SH_STAY;
        }
        if ((id==CATH_SEL_PAGE || id==CATH_SEL_ALL) && n>0) {
            int first=id==CATH_SEL_PAGE?s->cat_page*rows:0;
            int end=id==CATH_SEL_PAGE?first+rows:n;
            if (end>n) end=n;
            bool all=true;
            for (int ord=first;ord<end;ord++) {
                int idx=cat_book_at(s,ord);
                if (idx>=0 && !s->store.items[idx].selected) all=false;
            }
            for (int ord=first;ord<end;ord++) {
                int idx=cat_book_at(s,ord);
                if (idx>=0) s->store.items[idx].selected=!all;
            }
            return SH_STAY;
        }
        if (id==CATH_RESET_FILTER) { s->cat_filter=-1; s->cat_query[0]=0; s->cat_page=0; return SH_STAY; }
        if (id==CATH_REVIEW) { s->cat_review=!s->cat_review; s->cat_page=0; return SH_STAY; }
        if (id==CATH_SUBMIT && book_shelf_selected_count(s->store.items,s->store.count)>0) {
            if (s->cat_selecting_only) { s->panel=SH_CAT_LIST; s->cat_picker=true; s->cat_page=0; return SH_STAY; }
            return SH_CAT_MOVE;
        }
        if (id>=CATH_PAGER && id<CATH_PAGER+4) {
            static const int delta[]={-8192,-1,1,8192};
            shelf_cat_turn(s,delta[id-CATH_PAGER]);
            return SH_STAY;
        }
        if (id>=CATH_ROW_MORE && id<CATH_ROW_MORE+10) {
            int idx=cat_book_at(s,s->cat_page*rows+(id-CATH_ROW_MORE));
            if (idx>=0) { s->cat_book_info=idx; s->panel=SH_CAT_BOOK_INFO; }
            return SH_STAY;
        }
        if (id>=CATH_ROW && id<CATH_ROW+10) {
            int idx=cat_book_at(s,s->cat_page*rows+(id-CATH_ROW));
            if (idx>=0) s->store.items[idx].selected=!s->store.items[idx].selected;
            return SH_STAY;
        }
        return SH_STAY;
    }
    if (s->panel==SH_CAT_LIST || s->panel==SH_CAT_FILTER) {
        if (id==CATH_TOP_RIGHT && s->panel!=SH_CAT_FILTER) { cat_open_edit(s,false); return SH_STAY; }
        if (id==CATH_PREV || id==CATH_NEXT) { shelf_cat_turn(s,id==CATH_NEXT?1:-1); return SH_STAY; }
        int rows=cat_rows(false);
        if (id>=CATH_ROW_MORE && id<CATH_ROW_MORE+10) {
            int entry=cat_list_entry(s,s->cat_page*rows+(id-CATH_ROW_MORE));
            if (entry>=0 && entry<s->store.folder_count) {
                copy_utf8(s->cat_source,sizeof s->cat_source,s->store.folders[entry]);
                s->cat_notice[0]=0;
                s->panel=SH_CAT_ACTIONS;
            }
            return SH_STAY;
        }
        if (id>=CATH_ROW && id<CATH_ROW+10) {
            int entry=cat_list_entry(s,s->cat_page*rows+(id-CATH_ROW));
            if (entry<-2) return SH_STAY;
            if (s->panel==SH_CAT_FILTER) {
                s->cat_filter=entry==-2?-1:entry==-1?0:entry+1;
                s->panel=SH_CAT_BOOKS; s->cat_page=0;
                return SH_STAY;
            }
            if (s->cat_picker) {
                copy_utf8(s->cat_dest,sizeof s->cat_dest,entry>=0?s->store.folders[entry]:"");
                return SH_CAT_MOVE;
            }
            if (entry>=0 && entry<s->store.folder_count) {
                s->selecting=false; s->bulk=false;
                book_shelf_clear_selection(s->store.items,s->store.count);
                shelf_select_folder_by_name(s,s->store.folders[entry],false);
                s->panel=SH_BOOKS;
            }
        }
    }
    return SH_STAY;
}

void shelf_cat_finish(shelf_t *s,shelf_action_t cmd,file_tree_err_t err,unsigned changed,bool english) {
    if (err!=FT_OK) {
        copy_utf8(s->cat_notice,sizeof s->cat_notice,cat_error_text(err,english));
        return;
    }
    if (s->panel==SH_CAT_EDIT) ui_keyboard_end();
    if (cmd==SH_CAT_PREP_DELETE) {
        s->panel=SH_CAT_PREVIEW;
        s->cat_page=0;
        for (unsigned i=0;s->cat_plan.error!=FT_OK && i<s->cat_plan.count;i++) {
            if (s->cat_plan.items[i].error!=FT_OK) { s->cat_page=(int)i; break; }
        }
        copy_utf8(s->cat_notice,sizeof s->cat_notice,
                  s->cat_plan.error!=FT_OK?cat_error_text(s->cat_plan.error,english):
                  T("可翻页核对每项路径","Page through items to review"));
        return;
    }
    if (cmd==SH_CAT_CREATE) {
        if (s->cat_picker) {
            s->selecting=s->bulk?true:false;
            book_shelf_clear_selection(s->store.items,s->store.count);
            shelf_select_folder_by_name(s,s->cat_draft,false);
            s->panel=SH_BOOKS;
        } else {
            book_shelf_clear_selection(s->store.items,s->store.count);
            shelf_cat_open_books(s,s->cat_draft,false);
        }
        return;
    }
    if (cmd==SH_CAT_MOVE || cmd==SH_CAT_UNCLASSIFY) {
        bool adding=s->panel==SH_CAT_BOOKS && !s->cat_selecting_only;
        bool was_bulk=s->cat_bulk_parent && !adding;
        s->selecting=was_bulk;
        s->bulk=was_bulk;
        book_shelf_clear_selection(s->store.items,s->store.count);
        if (adding) shelf_select_folder_by_name(s,s->cat_dest,false);
        else shelf_filter(s);
        s->panel=SH_BOOKS;
        (void)changed;
        return;
    }
    if (cmd==SH_CAT_RENAME) {
        copy_utf8(s->cat_source,sizeof s->cat_source,s->cat_draft);
        s->panel=SH_CAT_LIST;
        copy_utf8(s->cat_notice,sizeof s->cat_notice,T("分类名称已保存","Category renamed"));
        return;
    }
    if (cmd==SH_CAT_EXEC_DELETE) {
        shelf_plan_clear(&s->cat_plan);
        if (s->category[0]) {
            const char *slash=strrchr(s->category,'/');
            if (slash && !strcmp(slash+1,s->cat_source)) s->category[0]=0;
        }
        s->panel=SH_CAT_LIST;
        s->cat_page=book_shelf_saved_page(s->cat_page,cat_list_total(s),cat_rows(false));
        copy_utf8(s->cat_notice,sizeof s->cat_notice,T("书籍已移回 books，空目录已删除","Books moved to /books; folder removed"));
        shelf_filter(s);
        return;
    }
    if (cmd==SH_CAT_REORDER) {
        copy_utf8(s->cat_notice,sizeof s->cat_notice,T("分类顺序已保存","Order saved"));
        return;
    }
}
