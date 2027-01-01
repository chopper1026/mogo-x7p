// SPDX-License-Identifier: GPL-3.0-only
/* Secondary TF file manager, long-press action sheet, rename editor and move picker aligned with E4P app_files. */
#include "file_manager.h"
#include "../services/tts_private.h"
#include "chart_paint.h"
#include "mogo_memory.h"
#include "reader_input.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define TR(zh,en) (english?(en):(zh))
enum { FM_ROWS=9, FM_MOVE_ROWS=7, FM_KEYS_Y=560, FM_LIMIT=4096 };
enum {
    FH_NONE=0, FH_BACK, FH_SAVE, FH_FIELD, FH_KEY,
    FH_CLOSE_SHEET, FH_ACT0, FH_ACT1, FH_ACT2, FH_ACT3,
    FH_DEL_CANCEL, FH_DEL_OK, FH_MOVE_CANCEL, FH_MOVE_HERE,
    FH_PAGER=32, FH_ROW=40
};

static bool inside(mogo_rect_t r,int x,int y) {
    return r.w>0 && r.h>0 && x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}
static void copy_utf8(char *dst,size_t cap,const char *src) {
    if (!cap) return;
    if (!src) { dst[0]=0; return; }
    size_t n=strlen(src);
    if (n>=cap) {
        n=cap-1;
        while (n && ((unsigned char)src[n]&0xc0u)==0x80u) --n;
    }
    memcpy(dst,src,n);
    dst[n]=0;
}
static int visible_rows(const file_manager_t *fm) {
    return fm->view==FM_MOVE?FM_MOVE_ROWS:FM_ROWS;
}
static int total_pages(const file_manager_t *fm) {
    int rows=visible_rows(fm);
    return fm->count?(int)(1+(fm->count-1)/(unsigned)rows):1;
}
static mogo_rect_t row_rect(const file_manager_t *fm,int row) {
    if (fm->view==FM_MOVE) return (mogo_rect_t){36,214+row*88,612,88};
    return (mogo_rect_t){36,215+row*86,612,86};
}
static mogo_rect_t pager_rect(int i) {
    static const int xs[]={36,116,480,576},ws[]={72,88,88,72};
    return (mogo_rect_t){xs[i],1006,ws[i],50};
}
static mogo_rect_t rename_field_rect(void) { return (mogo_rect_t){36,242,612,82}; }

static void frame_box(painter_t p,mogo_rect_t r,int radius,int border,int fill) {
    rounded(p,r.x,r.y,r.w,r.h,radius,border);
    if (r.w>4 && r.h>4) rounded(p,r.x+2,r.y+2,r.w-4,r.h-4,radius>2?radius-2:0,fill);
}

void fm_release(file_manager_t *fm) {
    if (fm->view==FM_RENAME) ui_keyboard_end();
    mogo_free(fm->items);
    fm->items=NULL;
    fm->count=fm->capacity=0;
    fm->page=0;
    fm->view=FM_LIST;
    fm->delete_confirm=false;
    fm->message[0]=0;
}

static bool alloc_items(file_manager_t *fm,unsigned needed) {
    if (needed<=fm->capacity) return true;
    if (needed>FM_LIMIT) return false;
    unsigned cap=fm->capacity?fm->capacity*2:32;
    if (cap<needed) cap=needed;
    if (cap>FM_LIMIT) cap=FM_LIMIT;
    fm_item_t *next=mogo_realloc(fm->items,(size_t)cap*sizeof *next);
    if (!next && cap!=needed) {
        cap=needed;
        next=mogo_realloc(fm->items,(size_t)cap*sizeof *next);
    }
    if (!next) return false;
    fm->items=next;
    fm->capacity=cap;
    return true;
}

static bool is_image_name(const char *name) {
    const char *ext=name?strrchr(name,'.'):NULL;
    return ext && (!strcasecmp(ext,".jpg") || !strcasecmp(ext,".jpeg") || !strcasecmp(ext,".png"));
}
static int compare_items(const void *a,const void *b) {
    const fm_item_t *x=a,*y=b;
    if (x->is_dir!=y->is_dir) return x->is_dir?-1:1;
    return strcasecmp(x->name,y->name);
}

void fm_open(file_manager_t *fm,const char *sd_root,hub_action_t shortcut) {
    if (fm->view==FM_RENAME) ui_keyboard_end();
    copy_utf8(fm->sd_root,sizeof fm->sd_root,sd_root?sd_root:"/sdcard");
    fm->shortcut=shortcut>=HUB_BOOKS && shortcut<=HUB_ALL?shortcut:HUB_ALL;
    const char *rel=file_hub_directory(fm->shortcut);
    if (rel && *rel) snprintf(fm->entry_root,sizeof fm->entry_root,"%s/%s",fm->sd_root,rel);
    else copy_utf8(fm->entry_root,sizeof fm->entry_root,fm->sd_root);
    copy_utf8(fm->dir,sizeof fm->dir,fm->entry_root);
    fm->view=FM_LIST;
    fm->page=0;
    fm->delete_confirm=false;
    fm->message[0]=0;
}

void fm_open_focus(file_manager_t *fm,const char *sd_root,const char *file_path,bool open_actions) {
    fm_open(fm,sd_root,HUB_BOOKS);
    if (tts_private_path(file_path) || !file_path || !*file_path) return;
    const char *slash=strrchr(file_path,'/');
    if (slash && slash>file_path) {
        size_t dir_len=(size_t)(slash-file_path);
        if (dir_len<sizeof fm->dir) {
            memcpy(fm->dir,file_path,dir_len);
            fm->dir[dir_len]=0;
        }
        if (!file_tree_same_or_below(fm->dir,fm->entry_root)) {
            fm->shortcut=HUB_ALL;
            copy_utf8(fm->entry_root,sizeof fm->entry_root,fm->sd_root);
        }
        if (open_actions) {
            memset(&fm->selected,0,sizeof fm->selected);
            copy_utf8(fm->selected.path,sizeof fm->selected.path,file_path);
            copy_utf8(fm->selected.name,sizeof fm->selected.name,slash+1);
            struct stat st;
            if (!stat(file_path,&st)) {
                fm->selected.is_dir=S_ISDIR(st.st_mode);
                fm->selected.size=st.st_size>0?(uint64_t)st.st_size:0;
            }
            fm->view=FM_ACTIONS;
            fm->delete_confirm=false;
            fm->message[0]=0;
        }
    }
}

void fm_scan(file_manager_t *fm,bool available,bool english) {
    fm->count=0;
    fm->page=0;
    if (!available) {
        copy_utf8(fm->message,sizeof fm->message,TR("TF 卡尚未挂载","TF card not mounted"));
        return;
    }
    errno=0;
    DIR *d=opendir(fm->dir);
    if (!d) {
        /* Missing shortcuts are empty until the first upload, as in the web portal. */
        bool missing=errno==ENOENT || errno==-ENOENT;
        if (missing && fm->view==FM_LIST && fm->shortcut!=HUB_ALL &&
            !strcmp(fm->dir,fm->entry_root)) return;
        if (missing || errno==ENOTDIR || errno==-ENOTDIR)
            snprintf(fm->message,sizeof fm->message,TR("目录不存在：%.60s","Missing folder: %.60s"),fm->dir);
        else
            copy_utf8(fm->message,sizeof fm->message,TR("TF 卡读取失败，请稍后重试","TF card read failed"));
        return;
    }
    for (;;) {
        errno=0;
        struct dirent *e=readdir(d);
        if (!e) break;
        if (!e->d_name[0] || e->d_name[0]=='.' || !strncmp(e->d_name,"._",2)) continue;
        if (strchr(e->d_name,'/') || strchr(e->d_name,'\\')) continue;
        fm_item_t item={0};
        int n=snprintf(item.path,sizeof item.path,"%s/%s",fm->dir,e->d_name);
        if (n<=0 || n>=STORAGE_PATH_MAX || strlen(e->d_name)>=sizeof item.name) continue;
        struct stat st;
        if (tts_private_path(item.path) || stat(item.path,&st)) continue;
        bool is_dir=S_ISDIR(st.st_mode),is_reg=S_ISREG(st.st_mode);
        if (!is_dir && !is_reg) continue;
        if (fm->view==FM_MOVE && !is_dir) continue;
        strcpy(item.name,e->d_name);
        item.is_dir=is_dir;
        item.size=is_reg && st.st_size>0?(uint64_t)st.st_size:0;
        if (!alloc_items(fm,fm->count+1)) {
            copy_utf8(fm->message,sizeof fm->message,TR("内存不足，仅显示部分文件","Out of memory; partial list"));
            break;
        }
        fm->items[fm->count++]=item;
    }
    closedir(d);
    if (fm->count>1) qsort(fm->items,fm->count,sizeof fm->items[0],compare_items);
}

int fm_keyboard_top(const file_manager_t *fm) {
    return fm->view==FM_RENAME?FM_KEYS_Y:0;
}

void fm_turn(file_manager_t *fm,int delta) {
    if (fm->view!=FM_LIST && fm->view!=FM_MOVE) return;
    int pages=total_pages(fm);
    int next=fm->page+delta;
    if (next<0) next=0;
    if (next>=pages) next=pages-1;
    fm->page=next;
}

static void start_rename(file_manager_t *fm,bool english) {
    if (strlen(fm->selected.name)>=sizeof fm->editor) {
        copy_utf8(fm->message,sizeof fm->message,TR("名称过长，无法在设备上编辑","Name too long to edit"));
        return;
    }
    copy_utf8(fm->editor,sizeof fm->editor,fm->selected.name);
    fm->editor_ext[0]=0;
    char *dot=strrchr(fm->editor,'.');
    if (!fm->selected.is_dir && dot && dot!=fm->editor && strlen(dot)<sizeof fm->editor_ext) {
        copy_utf8(fm->editor_ext,sizeof fm->editor_ext,dot);
        *dot=0;
    }
    ui_text_edit_init(&fm->edit,fm->editor,sizeof fm->editor);
    fm->editor_notice[0]=0;
    ui_keyboard_begin(&fm->edit,false);
    fm->view=FM_RENAME;
}

static void start_move(file_manager_t *fm) {
    fm->move_origin_shortcut=fm->shortcut;
    fm->move_origin_page=fm->page;
    copy_utf8(fm->move_origin_dir,sizeof fm->move_origin_dir,fm->dir);
    copy_utf8(fm->move_origin_root,sizeof fm->move_origin_root,fm->entry_root);
    copy_utf8(fm->dir,sizeof fm->dir,fm->sd_root);
    copy_utf8(fm->entry_root,sizeof fm->entry_root,fm->sd_root);
    fm->shortcut=HUB_ALL;
    fm->view=FM_MOVE;
    fm->page=0;
    fm->message[0]=0;
}

static void leave_move(file_manager_t *fm) {
    fm->shortcut=fm->move_origin_shortcut;
    copy_utf8(fm->dir,sizeof fm->dir,fm->move_origin_dir);
    copy_utf8(fm->entry_root,sizeof fm->entry_root,fm->move_origin_root);
    fm->view=FM_LIST;
    fm->page=fm->move_origin_page;
}

fm_action_t fm_back(file_manager_t *fm) {
    if (fm->view==FM_RENAME) {
        ui_keyboard_end();
        fm->view=FM_ACTIONS;
        return FM_STAY;
    }
    if (fm->view==FM_ACTIONS) {
        if (fm->delete_confirm) { fm->delete_confirm=false; return FM_STAY; }
        fm->view=FM_LIST;
        fm->message[0]=0;
        return FM_RESCAN;
    }
    if (fm->view==FM_MOVE) {
        if (strcmp(fm->dir,fm->sd_root)) {
            char *slash=strrchr(fm->dir,'/');
            if (slash && slash>fm->dir) *slash=0;
            fm->page=0;
            return FM_RESCAN;
        }
        leave_move(fm);
        return FM_RESCAN;
    }
    if (strcmp(fm->dir,fm->entry_root)) {
        char *slash=strrchr(fm->dir,'/');
        if (slash && slash>fm->dir) {
            *slash=0;
            if (file_tree_same_or_below(fm->dir,fm->entry_root)) {
                fm->page=0; fm->message[0]=0;
                return FM_RESCAN;
            }
        }
    }
    fm_release(fm);
    return FM_EXIT_HUB;
}

static bool tap_rename_field(file_manager_t *fm,int x,int y) {
    mogo_rect_t r=rename_field_rect();
    if (!inside(r,x,y)) return false;
    int px=ui_px(29);
    if (px>r.h-20) px=r.h-20;
    int rel=x-(r.x+16);
    if (rel<=0) { ui_text_edit_place(&fm->edit,0); return true; }
    size_t len=strlen(fm->editor),best=0;
    int best_dist=rel;
    for (size_t pos=0;pos<len;) {
        size_t next=ui_text_edit_next(fm->editor,pos);
        int w=ui_fixed_run_n(NULL,0,0,px,fm->editor,next,0,15,false);
        int d=w>rel?w-rel:rel-w;
        if (d<=best_dist) { best_dist=d; best=next; }
        pos=next;
    }
    ui_text_edit_place(&fm->edit,best);
    return true;
}

static fm_action_t prepare_rename_commit(file_manager_t *fm,bool english) {
    if (ui_keyboard_pending()) {
        copy_utf8(fm->editor_notice,sizeof fm->editor_notice,TR("请先选择候选字","Pick a candidate first"));
        return FM_STAY;
    }
    char *start=fm->editor;
    while (*start==' ') ++start;
    if (start!=fm->editor) memmove(fm->editor,start,strlen(start)+1);
    size_t len=strlen(fm->editor);
    while (len && (fm->editor[len-1]==' ' || fm->editor[len-1]=='.')) fm->editor[--len]=0;
    if (!len || strchr(fm->editor,'/') || strchr(fm->editor,'\\') || strchr(fm->editor,':')) {
        copy_utf8(fm->editor_notice,sizeof fm->editor_notice,TR("请输入有效文件名","Enter a valid name"));
        return FM_STAY;
    }
    char full_name[256];
    if (snprintf(full_name,sizeof full_name,"%s%s",fm->editor,fm->editor_ext)>=(int)sizeof full_name) {
        copy_utf8(fm->editor_notice,sizeof fm->editor_notice,TR("文件名过长","Filename too long"));
        return FM_STAY;
    }
    const char *slash=strrchr(fm->selected.path,'/');
    if (!slash) return FM_STAY;
    size_t dir_len=(size_t)(slash-fm->selected.path);
    if (dir_len+1+strlen(full_name)>=sizeof fm->target_path) {
        copy_utf8(fm->editor_notice,sizeof fm->editor_notice,TR("文件名过长","Filename too long"));
        return FM_STAY;
    }
    memcpy(fm->target_path,fm->selected.path,dir_len);
    fm->target_path[dir_len]='/';
    strcpy(fm->target_path+dir_len+1,full_name);
    strcpy(fm->target_name,full_name);
    if (!strcmp(fm->target_path,fm->selected.path)) {
        ui_keyboard_end();
        fm->view=FM_ACTIONS;
        return FM_STAY;
    }
    return FM_RENAME_COMMIT;
}

int fm_hit(const file_manager_t *fm,int x,int y) {
    if (fm->view==FM_RENAME) {
        if (y>=FM_KEYS_Y) return FH_KEY;
        if (y<160 && x<160) return FH_BACK;
        if (y<160 && x>510) return FH_SAVE;
        if (inside(rename_field_rect(),x,y)) return FH_FIELD;
        return FH_NONE;
    }
    if (fm->view==FM_ACTIONS) {
        if (y<430 || (x>=596 && y<510) || y>=918) return FH_CLOSE_SHEET;
        if (fm->delete_confirm) {
            if (y>=788 && y<864) return x<342?FH_DEL_CANCEL:FH_DEL_OK;
            return FH_NONE;
        }
        if (y>=648 && y<870) {
            int idx=(y>=770?2:0)+(x>=352?1:0);
            return FH_ACT0+idx;
        }
        return FH_NONE;
    }
    if (y<185) return FH_BACK;
    for (int i=0;i<4;i++) if (inside(pager_rect(i),x,y)) return FH_PAGER+i;
    if (fm->view==FM_MOVE && y>=875 && y<951)
        return x<342?FH_MOVE_CANCEL:FH_MOVE_HERE;
    int rows=visible_rows(fm);
    for (int r=0;r<rows;r++)
        if (inside(row_rect(fm,r),x,y)) return FH_ROW+r;
    return FH_NONE;
}

fm_action_t fm_tap(file_manager_t *fm,int x,int y,bool hold,uint32_t now,bool english) {
    int id=fm_hit(fm,x,y);
    if (fm->view==FM_RENAME) {
        if (hold) return FM_STAY;
        if (id==FH_BACK) return fm_back(fm);
        if (id==FH_SAVE) return prepare_rename_commit(fm,english);
        if (id==FH_FIELD) { tap_rename_field(fm,x,y); return FM_STAY; }
        if (id==FH_KEY && ui_keyboard_tap(x,y,FM_KEYS_Y,now)==UI_KEYBOARD_DONE)
            return prepare_rename_commit(fm,english);
        return FM_STAY;
    }
    if (fm->view==FM_ACTIONS) {
        if (hold) return FM_STAY;
        if (id==FH_CLOSE_SHEET) {
            fm->view=FM_LIST; fm->delete_confirm=false; fm->message[0]=0;
            return FM_RESCAN;
        }
        if (id==FH_DEL_CANCEL) { fm->delete_confirm=false; return FM_STAY; }
        if (id==FH_DEL_OK) return FM_DELETE_COMMIT;
        if (id==FH_ACT0) { start_rename(fm,english); return FM_STAY; }
        if (id==FH_ACT1) return FM_COPY;
        if (id==FH_ACT2) { start_move(fm); return FM_RESCAN; }
        if (id==FH_ACT3) { fm->delete_confirm=true; fm->message[0]=0; return FM_STAY; }
        return FM_STAY;
    }
    if (hold) {
        if (fm->view==FM_LIST && id>=FH_ROW && id<FH_ROW+FM_ROWS) {
            unsigned idx=(unsigned)fm->page*FM_ROWS+(unsigned)(id-FH_ROW);
            if (idx<fm->count) {
                fm->selected=fm->items[idx];
                fm->view=FM_ACTIONS;
                fm->delete_confirm=false;
                fm->message[0]=0;
            }
        }
        return FM_STAY;
    }
    if (id==FH_BACK) return fm_back(fm);
    if (id>=FH_PAGER && id<FH_PAGER+4) {
        static const int delta[]={-8192,-1,1,8192};
        fm_turn(fm,delta[id-FH_PAGER]);
        return FM_STAY;
    }
    if (fm->view==FM_MOVE) {
        if (id==FH_MOVE_CANCEL) { leave_move(fm); return FM_RESCAN; }
        if (id==FH_MOVE_HERE) {
            if (snprintf(fm->target_path,sizeof fm->target_path,"%s/%s",fm->dir,fm->selected.name)>=STORAGE_PATH_MAX) {
                copy_utf8(fm->message,sizeof fm->message,TR("目标路径过长","Target path too long"));
                return FM_STAY;
            }
            if (!strcmp(fm->target_path,fm->selected.path)) {
                copy_utf8(fm->message,sizeof fm->message,TR("已在此文件夹","Already in this folder"));
                return FM_STAY;
            }
            return FM_MOVE_COMMIT;
        }
        if (id>=FH_ROW && id<FH_ROW+FM_MOVE_ROWS) {
            unsigned idx=(unsigned)fm->page*FM_MOVE_ROWS+(unsigned)(id-FH_ROW);
            if (idx<fm->count && fm->items[idx].is_dir) {
                copy_utf8(fm->dir,sizeof fm->dir,fm->items[idx].path);
                fm->page=0; fm->message[0]=0;
                return FM_RESCAN;
            }
        }
        return FM_STAY;
    }
    if (id>=FH_ROW && id<FH_ROW+FM_ROWS) {
        unsigned idx=(unsigned)fm->page*FM_ROWS+(unsigned)(id-FH_ROW);
        if (idx>=fm->count) return FM_STAY;
        const fm_item_t *it=fm->items+idx;
        if (it->is_dir) {
            copy_utf8(fm->dir,sizeof fm->dir,it->path);
            fm->page=0; fm->message[0]=0;
            return FM_RESCAN;
        }
        fm->selected=*it;
        if (file_tree_is_book_path(it->name)) return FM_OPEN_BOOK;
        if (is_image_name(it->name)) return FM_OPEN_IMAGE;
        const char *ext=strrchr(it->name,'.');
        if (ext && (!strcasecmp(ext,".ttf") || !strcasecmp(ext,".otf"))) return FM_SET_FONT;
        copy_utf8(fm->message,sizeof fm->message,TR("没有可用的打开方式","No supported viewer"));
    }
    return FM_STAY;
}

void fm_finish_copy(file_manager_t *fm,file_tree_err_t err,const char *copied_name,bool english) {
    if (err==FT_OK)
        snprintf(fm->message,sizeof fm->message,TR("已复制：%.74s","Copied: %.74s"),copied_name?copied_name:"");
    else if (err==FT_ERR_NO_MEM)
        copy_utf8(fm->message,sizeof fm->message,TR("内存不足，复制失败","Out of memory"));
    else
        copy_utf8(fm->message,sizeof fm->message,TR("复制失败，请检查空间","Copy failed; check free space"));
}
void fm_finish_rename(file_manager_t *fm,file_tree_err_t err,bool meta_ok,bool english) {
    if (err!=FT_OK) {
        copy_utf8(fm->editor_notice,sizeof fm->editor_notice,
                  err==FT_ERR_EXISTS?TR("同名文件已经存在","Name already exists"):
                  TR("重命名失败，请检查 TF 卡","Rename failed; check TF card"));
        return;
    }
    copy_utf8(fm->selected.path,sizeof fm->selected.path,fm->target_path);
    copy_utf8(fm->selected.name,sizeof fm->selected.name,fm->target_name);
    ui_keyboard_end();
    fm->view=FM_ACTIONS;
    copy_utf8(fm->message,sizeof fm->message,meta_ok?TR("重命名完成","Renamed"):
              TR("文件已改名，但部分关联记录未更新","Renamed; some metadata skipped"));
}
void fm_finish_move(file_manager_t *fm,file_tree_err_t err,bool meta_ok,bool english) {
    if (err!=FT_OK) {
        copy_utf8(fm->message,sizeof fm->message,
                  err==FT_ERR_EXISTS?TR("目标已有同名项目","Target already exists"):
                  err==FT_ERR_ARG?TR("不能移入自身文件夹","Cannot move into itself"):
                  TR("移动失败，请检查 TF 卡","Move failed; check TF card"));
        return;
    }
    leave_move(fm);
    fm->page=0;
    copy_utf8(fm->message,sizeof fm->message,meta_ok?TR("移动完成","Moved"):
              TR("文件已移动，但部分关联记录未更新","Moved; some metadata skipped"));
}
void fm_finish_delete(file_manager_t *fm,file_tree_err_t err,bool english) {
    fm->delete_confirm=false;
    if (err!=FT_OK) {
        copy_utf8(fm->message,sizeof fm->message,TR("删除未完成，请检查 TF 卡","Delete failed; check TF card"));
        return;
    }
    fm->view=FM_LIST;
    copy_utf8(fm->message,sizeof fm->message,fm->selected.is_dir?TR("文件夹已删除","Folder deleted"):
              TR("文件已删除","File deleted"));
}

/* ---- Drawing (aligned with E4P app_files.c) ---- */

static void format_detail(const fm_item_t *it,char *out,size_t cap,bool english) {
    if (it->is_dir) snprintf(out,cap,"%s",TR("文件夹","Folder"));
    else if (it->size>=1048576ULL) snprintf(out,cap,"%.1f MB",(double)it->size/1048576.0);
    else if (it->size>=1024ULL) snprintf(out,cap,"%.1f KB",(double)it->size/1024.0);
    else snprintf(out,cap,"%llu B",(unsigned long long)it->size);
}

static void format_list_name(char out[192],const fm_item_t *it,int px,int width) {
    copy_utf8(out,192,it->name);
    if (ui_fixed_run(NULL,0,0,px,out,0,15,false)<=width) return;
    char stem[160],suffix[16]="";
    copy_utf8(stem,sizeof stem,it->name);
    char *dot=it->is_dir?NULL:strrchr(stem,'.');
    if (dot && dot!=stem && strlen(dot)<sizeof suffix) {
        copy_utf8(suffix,sizeof suffix,dot);
        *dot=0;
    }
    snprintf(out,192,"…%s",suffix);
    if (ui_fixed_run(NULL,0,0,px,out,0,15,false)>width) {
        suffix[0]=0;
        copy_utf8(stem,sizeof stem,it->name);
    }
    do {
        size_t n=strlen(stem);
        if (n) {
            --n;
            while (n && ((unsigned char)stem[n]&0xc0u)==0x80u) --n;
            stem[n]=0;
        }
        snprintf(out,192,"%s…%s",stem,suffix);
    } while (*stem && ui_fixed_run(NULL,0,0,px,out,0,15,false)>width);
}

static const char *dir_tag(const file_manager_t *fm,const char *path,bool english) {
    size_t n=strlen(fm->sd_root);
    if (strncmp(path,fm->sd_root,n) || path[n]!='/') return NULL;
    const char *rel=path+n+1;
    if (!strcmp(rel,"books")) return TR("书籍目录","Books");
    if (!strcmp(rel,"fonts")) return TR("字体目录","Fonts");
    if (!strcmp(rel,"pictures")) return TR("图片总目录","Pictures");
    if (!strcmp(rel,"pictures/wallpapers")) return TR("常规壁纸","Wallpapers");
    if (!strcmp(rel,"pictures/covers")) return TR("透明书封","Book covers");
    if (!strcmp(rel,"pictures/backgrounds")) return TR("阅读背景","Page backgrounds");
    return NULL;
}

static const char *shortcut_title(hub_action_t sc,bool english) {
    switch (sc) {
    case HUB_BOOKS: return TR("书籍","Books");
    case HUB_FONTS: return TR("字体","Fonts");
    case HUB_WALLS: return TR("常规壁纸","Wallpapers");
    case HUB_COVERS: return TR("透明书封","Book covers");
    case HUB_BACKGROUNDS: return TR("阅读背景","Page backgrounds");
    case HUB_IMAGES: return TR("图片总目录","Pictures");
    default: return TR("全部文件","All files");
    }
}

static void draw_row(painter_t p,const file_manager_t *fm,int row,unsigned index,bool english) {
    const fm_item_t *it=fm->items+index;
    mogo_rect_t r=row_rect(fm,row);
    int cy=r.y+r.h/2;
    file_icon_draw(p.c,it->is_dir?FILE_IC_FOLDER:FILE_IC_FILE,58,cy,40,0);
    const char *tag=it->is_dir?dir_tag(fm,it->path,english):NULL;
    bool two_lines=!it->is_dir || tag!=NULL;
    char name[192],detail[48];
    int name_px=ui_px(23);
    if (name_px>(two_lines?34:40)) name_px=two_lines?34:40;
    format_list_name(name,it,name_px,492);
    ui_line_px(p.c,100,two_lines?cy-15:cy,492,two_lines?34:40,name_px,name,ALIGN_LEFT,0,15,UI_VALUE);
    if (two_lines) {
        format_detail(it,detail,sizeof detail,english);
        ui_line_px(p.c,100,cy+20,492,28,ui_px(16),tag?tag:detail,ALIGN_LEFT,5,15,UI_VALUE);
    }
    file_icon_draw(p.c,FILE_IC_RIGHT,630,cy,26,5);
    if (row+1<visible_rows(fm)) box(p,100,r.y+r.h-2,548,2,12);
}

static void draw_pager(painter_t p,const file_manager_t *fm,bool english) {
    int pages=total_pages(fm);
    int page=fm->page;
    if (page>=pages) page=pages-1;
    if (page<0) page=0;
    char lbl[48];
    snprintf(lbl,sizeof lbl,TR("第 %d 页 · 共 %d 页","Page %d / %d"),page+1,pages);
    ui_line_px(p.c,342,1031,260,44,ui_px(21),lbl,ALIGN_CENTER,0,15,UI_FIT);
    const unsigned icons[]={FILE_IC_PAGER_FIRST,FILE_IC_LEFT,FILE_IC_RIGHT,FILE_IC_PAGER_LAST};
    for (int i=0;i<4;i++) {
        mogo_rect_t r=pager_rect(i);
        bool en=i<2?page>0:page+1<pages;
        file_icon_draw(p.c,icons[i],r.x+r.w/2,r.y+r.h/2,36,en?0:9);
    }
}

static void draw_actions_sheet(painter_t p,const file_manager_t *fm,bool english) {
    mogo_rect_t sheet={20,430,644,626};
    frame_box(p,sheet,28,5,15);
    rounded(p,604,454,38,38,19,14);
    ui_line_px(p.c,623,473,34,34,24,"×",ALIGN_CENTER,0,14,UI_FIT);
    file_icon_draw(p.c,fm->selected.is_dir?FILE_IC_FOLDER:FILE_IC_FILE,69,488,46,0);
    ui_line_px(p.c,102,476,488,40,ui_px(28),fm->selected.name,ALIGN_LEFT,0,15,UI_VALUE);
    char detail[48];
    format_detail(&fm->selected,detail,sizeof detail,english);
    ui_line_px(p.c,102,517,488,30,ui_px(20),detail,ALIGN_LEFT,4,15,UI_VALUE);
    ui_line_px(p.c,50,562,585,30,ui_px(19),fm->selected.path,ALIGN_LEFT,5,15,UI_VALUE);
    box(p,42,590,600,2,6);
    if (fm->message[0])
        ui_line_px(p.c,50,620,584,32,ui_px(20),fm->message,ALIGN_LEFT,0,15,UI_VALUE);

    if (fm->delete_confirm) {
        const char *warn=fm->selected.is_dir?TR("将删除文件夹内所有内容，无法恢复","Deletes folder and all contents permanently"):
                                             TR("删除后无法恢复，是否继续？","Cannot be undone. Delete?");
        ui_line_px(p.c,342,712,592,76,ui_px(fm->selected.is_dir?23:28),warn,ALIGN_CENTER,0,15,UI_FIT);
        frame_box(p,(mogo_rect_t){50,788,278,76},16,0,15);
        ui_line_px(p.c,189,826,250,60,ui_px(24),TR("取消","Cancel"),ALIGN_CENTER,0,15,UI_FIT);
        rounded(p,356,788,278,76,16,0);
        ui_line_px(p.c,495,826,250,60,ui_px(24),TR("确认删除","Delete"),ALIGN_CENTER,15,0,UI_FIT);
    } else {
        const char *labels[4]={TR("重命名","Rename"),TR("复制","Copy"),TR("移动","Move"),TR("删除","Delete")};
        for (int i=0;i<4;i++) {
            mogo_rect_t btn={40+(i%2)*312,648+(i/2)*122,292,100};
            frame_box(p,btn,20,6,14);
            ui_line_px(p.c,btn.x+btn.w/2,btn.y+btn.h/2,btn.w-20,84,ui_px(25),labels[i],ALIGN_CENTER,0,14,UI_FIT);
        }
        ui_line_px(p.c,342,900,588,56,ui_px(20),TR("长按文件或文件夹打开操作","Long press a file or folder for actions"),
                   ALIGN_CENTER,5,15,UI_FIT);
        rounded(p,40,930,604,76,26,14);
        ui_line_px(p.c,342,968,580,60,ui_px(23),TR("取消","Cancel"),ALIGN_CENTER,0,14,UI_FIT);
    }
}

static void draw_rename_page(painter_t p,const file_manager_t *fm,bool english) {
    page_back_icon(p.c);
    ui_line_px(p.c,342,107,360,56,ui_px(34),TR("重命名","Rename"),ALIGN_CENTER,0,15,UI_FIT);
    ui_line_px(p.c,646,107,120,48,ui_px(25),TR("完成","Done"),ALIGN_RIGHT,ui_keyboard_pending()?9:0,15,UI_FIT);
    box(p,36,157,612,2,6);
    ui_line_px(p.c,36,214,612,34,ui_px(22),TR("文件名","Filename"),ALIGN_LEFT,0,15,UI_FIT);
    mogo_rect_t r=rename_field_rect();
    frame_box(p,r,10,0,15);
    int px=ui_px(29);
    if (px>r.h-20) px=r.h-20;
    int ext_w=fm->editor_ext[0]?ui_fixed_run(NULL,0,0,px,fm->editor_ext,5,15,false)+12:0;
    int stem_w=r.w-32-ext_w;
    if (stem_w<80) stem_w=80;
    char shown[128];
    size_t cur=fm->edit.cursor,len=strlen(fm->editor);
    if (cur>len) cur=len;
    if (len+2>sizeof shown) len=sizeof shown-2;
    if (cur>len) cur=len;
    memcpy(shown,fm->editor,cur);
    shown[cur]='|';
    memcpy(shown+cur+1,fm->editor+cur,len-cur+1);
    size_t start=cur;
    while (start>0) {
        size_t prev=start-1;
        while (prev && ((unsigned char)shown[prev]&0xc0u)==0x80u) --prev;
        if (ui_fixed_run(NULL,0,0,px,shown+prev,0,15,false)>stem_w) break;
        start=prev;
    }
    ui_line_px(p.c,r.x+16,r.y+r.h/2,stem_w,r.h-14,px,shown+start,ALIGN_LEFT,0,15,UI_VALUE);
    if (fm->editor_ext[0])
        ui_line_px(p.c,r.x+r.w-16,r.y+r.h/2,ext_w,r.h-14,px,fm->editor_ext,ALIGN_RIGHT,5,15,UI_FIT);
    if (fm->editor_notice[0])
        ui_line_px(p.c,36,510,612,36,ui_px(22),fm->editor_notice,ALIGN_LEFT,0,15,UI_VALUE);
    ui_keyboard_draw(&p,FM_KEYS_Y);
}

static void draw_list_page(painter_t p,const file_manager_t *fm,bool available,bool english) {
    page_back_icon(p.c);
    const char *title=shortcut_title(fm->shortcut,english);
    if (fm->view==FM_MOVE) title=TR("选择目标文件夹","Select target folder");
    else if (strcmp(fm->dir,fm->entry_root)) {
        const char *slash=strrchr(fm->dir,'/');
        if (slash && slash[1]) title=slash+1;
    }
    ui_line_px(p.c,112,114,fm->view==FM_MOVE?536:270,48,ui_px(28),title,ALIGN_LEFT,0,15,UI_VALUE);
    if (fm->view!=FM_MOVE) {
        unsigned folders=0,files=0;
        for (unsigned i=0;i<fm->count;i++) fm->items[i].is_dir?++folders:++files;
        char summary[64];
        if (folders) snprintf(summary,sizeof summary,TR("%u 个文件夹 · %u 个文件","%u folders · %u files"),folders,files);
        else snprintf(summary,sizeof summary,TR("%u 个文件","%u files"),files);
        ui_line_px(p.c,648,114,250,40,ui_px(18),summary,ALIGN_RIGHT,4,15,UI_FIT);
    }
    char path_disp[160];
    size_t rlen=strlen(fm->sd_root);
    const char *rel=!strncmp(fm->dir,fm->sd_root,rlen)?fm->dir+rlen:"";
    snprintf(path_disp,sizeof path_disp,TR("TF卡%s","TF%s"),*rel?rel:"/");
    ui_line_px(p.c,36,180,612,40,ui_px(18),fm->message[0]?fm->message:path_disp,ALIGN_LEFT,4,15,UI_VALUE);
    box(p,36,211,612,2,12);

    if (!fm->count && !fm->message[0])
        ui_line_px(p.c,342,366,612,48,ui_px(20),
                   available?TR("此目录还没有文件","This folder is empty"):TR("请插入 TF 卡","Insert a TF card"),
                   ALIGN_CENTER,5,15,UI_FIT);
    int rows=visible_rows(fm);
    int pages=total_pages(fm);
    int page=fm->page>=pages?pages-1:fm->page<0?0:fm->page;
    for (int r=0;r<rows;r++) {
        unsigned idx=(unsigned)page*(unsigned)rows+(unsigned)r;
        if (idx>=fm->count) break;
        draw_row(p,fm,r,idx,english);
    }
    if (fm->view==FM_MOVE) {
        frame_box(p,(mogo_rect_t){36,875,293,76},8,0,15);
        frame_box(p,(mogo_rect_t){355,875,293,76},8,0,15);
        ui_line_px(p.c,182,913,272,60,ui_px(24),TR("取消移动","Cancel"),ALIGN_CENTER,0,15,UI_FIT);
        ui_line_px(p.c,501,913,272,60,ui_px(24),TR("移动到此处","Move here"),ALIGN_CENTER,0,15,UI_FIT);
    }
    draw_pager(p,fm,english);
}

void fm_draw(painter_t p,const file_manager_t *fm,bool available,bool english) {
    if (fm->view==FM_RENAME) {
        draw_rename_page(p,fm,english);
        return;
    }
    draw_list_page(p,fm,available,english);
    if (fm->view==FM_ACTIONS) draw_actions_sheet(p,fm,english);
}
