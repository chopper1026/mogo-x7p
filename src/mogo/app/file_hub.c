// SPDX-License-Identifier: GPL-3.0-only
#include "file_hub.h"
#include "book_cover_auto.h"
#include "book/book_txt_codec.h"
#include <errno.h>
#include "chart_paint.h"
#include "storage.h"
#include "../../../assets/mogo/files.inc"
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#define TR(z,e) (english?(e):(z))

static const char *const paths[]={"books","fonts","pictures/wallpapers","pictures/covers",
                                  "pictures/backgrounds","pictures",""};
static const char *const short_dirs[]={"books","fonts","wallpapers","covers","backgrounds","pictures"};

const char *file_hub_directory(hub_action_t choice) {
    return choice>=HUB_BOOKS && choice<=HUB_ALL?paths[choice-HUB_BOOKS]:NULL;
}

static mogo_rect_t transfer(int i) {
    const int w=(612-24)/3;
    return (mogo_rect_t){36+i*(w+12),248,w,116};
}
static mogo_rect_t entry(int i) {
    if (i<0) return (mogo_rect_t){36,376,612,86};
    if (i==6) return (mogo_rect_t){36,982,612,86};
    return (mogo_rect_t){36+i%2*314,532+i/2*148,298,134};
}
static bool inside(mogo_rect_t r,int x,int y) {
    return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}
hub_action_t file_hub_hit(int x,int y) {
    for (int i=0;i<3;i++)
        if (inside(transfer(i),x,y)) return (hub_action_t)(HUB_WIFI+i);
    for (int i=-1;i<=6;i++) if (inside(entry(i),x,y)) return (hub_action_t)(HUB_BOOKS+i);
    return HUB_NONE;
}

void file_icon_draw(mogo_canvas_t *c,unsigned k,int cx,int cy,int size,int ink) {
    if (!c || size<1) return;
    int left=cx-size/2,top=cy-size/2;
    const unsigned char *icon=mogo_file_icons+(size_t)k*648u;
    for (int y=0;y<size;y++) {
        int sy=y*36/size;
        for (int x=0;x<size;x++) {
            int sx=x*36/size;
            int idx=sy*36+sx;
            int pair=icon[idx/2];
            int alpha=15-((idx&1)?pair&15:pair>>4);
            if (!alpha) continue;
            int bg=mogo_gray(c,left+x,top+y);
            mogo_pixel(c,left+x,top+y,(uint8_t)((bg*(15-alpha)+ink*alpha+7)/15));
        }
    }
}
static void symbol(mogo_canvas_t *c,unsigned k,int cx,int cy,bool active) {
    file_icon_draw(c,k,cx,cy,36,active?0:8);
}
void file_sync_icon(mogo_canvas_t *c,int x,int y,bool join) {
    symbol(c,join?FILE_IC_FOLDER_INPUT:FILE_IC_FOLDER_SYNC,x,y,true);
}

static bool supported_for_shortcut(int slot,const char *name) {
    if (!name || !name[0] || name[0]=='.' || !strncmp(name,"._",2)) return false;
    const char *ext=strrchr(name,'.');
    if (!ext) return false;
    if (slot==0)
        return !strcasecmp(ext,".epub") || !strcasecmp(ext,".txt") ||
               !strcasecmp(ext,".mobi") || !strcasecmp(ext,".azw3");
    if (slot==1)
        return !strcasecmp(ext,".ttf") || !strcasecmp(ext,".otf");
    return !strcasecmp(ext,".jpg") || !strcasecmp(ext,".jpeg") || !strcasecmp(ext,".png");
}

/* A single glyph per step, through the same system face, size and mask
 * cache as ui_line. The clipped L8 destination never touches the UI. */
bool file_hub_warm_glyph(hub_warm_t *cursor,bool english) {
    static const struct { int base; const char *zh,*en; } runs[]={
        {22,"书籍字体常规壁纸透明书封阅读背景图片总目录全部文件同步","BooksFontsWallpapersCoversPage backgroundsPicturesAll filesReading sync"},
        {16,"双机同步共有书籍的阅读进度浏览卡完整目录已用可用本个张","Sync progress between two readersBrowse all card filesUsedFree"},
        {16,"0123456789. ·TFGBMKbooksfontswallpaperscoversbackgroundspictures","0123456789. ·TFGBMKbooksfontswallpaperscoversbackgroundspictures"},
        {20,"WiFi传输热点USB0123456789.GB","Wi-FiHotspotUSB0123456789.GB"},
        {15,"同一网络连接设备热点电脑","Same networkJoin device APConnect to PC"},
        {18,"传输文件快捷目录","Transfer filesShortcuts"},
        {21,"存储卡","Storage"}
    };
    while (cursor->line<sizeof runs/sizeof *runs) {
        const char *s=english?runs[cursor->line].en:runs[cursor->line].zh;
        size_t len=strlen(s);
        /* Repeated ASCII in the same run shares its size. Skip it without
         * unpacking the cached bitmap or consuming another idle iteration. */
        while (cursor->offset<len && (unsigned char)s[cursor->offset]<128 &&
               memchr(s,s[cursor->offset],cursor->offset)) cursor->offset++;
        if (cursor->offset<len) {
            uint32_t cp;
            size_t n=book_txt_utf8_one((const uint8_t *)s+cursor->offset,len-cursor->offset,&cp);
            if (n) {
                cursor->offset+=n;
                uint8_t scratch=255;
                book_cover_glyph(&scratch,1,1,0,0,cp,ui_px(runs[cursor->line].base),0,15);
                return true;
            }
        }
        cursor->line++;
        cursor->offset=0;
    }
    return false;
}

static int count_dir_files(const char *path,int slot,int max_depth,bool *complete,
                           bool (*stop)(void *),void *ctx) {
    if (stop && stop(ctx)) { *complete=false; return 0; }
    DIR *dir=opendir(path);
    if (!dir) {
        if (errno!=ENOENT && errno!=-ENOENT) *complete=false;
        return 0;
    }
    int count=0;
    struct dirent *e;
    for (;;) {
        if (stop && (!*complete || stop(ctx))) { *complete=false; break; }
        errno=0;
        e=readdir(dir);
        if (!e) { if (errno) *complete=false; break; }
        if (!e->d_name[0] || e->d_name[0]=='.' || !strncmp(e->d_name,"._",2)) continue;
        char child[STORAGE_PATH_MAX];
        bool matches=supported_for_shortcut(slot,e->d_name);
        if (!matches && !max_depth) continue;
        int len=snprintf(child,sizeof child,"%s/%s",path,e->d_name);
        struct stat st;
        if (len<0 || len>=STORAGE_PATH_MAX || stat(child,&st)) { *complete=false; continue; }
        if (S_ISREG(st.st_mode)) {
            if (matches) ++count;
        } else if (S_ISDIR(st.st_mode) && max_depth>0) {
            count+=count_dir_files(child,slot,max_depth-1,complete,stop,ctx);
        }
    }
    if (closedir(dir)) *complete=false;
    return count;
}

bool file_hub_probe_counts(const char *sd_root,int counts[HUB_SHORTCUT_COUNT],
                           bool (*stop)(void *),void *ctx) {
    memset(counts,0,HUB_SHORTCUT_COUNT*sizeof(int));
    if (!sd_root || !*sd_root) return false;
    bool complete=true;
    for (int i=0;i<HUB_SHORTCUT_COUNT;i++) {
        char path[STORAGE_PATH_MAX];
        int len=snprintf(path,sizeof path,"%s/%s",sd_root,paths[i]);
        if (len<0 || len>=STORAGE_PATH_MAX) { complete=false; continue; }
        /* Books counts root + one level of category folders; Pictures counts root + dedicated subfolders. */
        int depth=(i==0 || i==5)?1:0;
        counts[i]=count_dir_files(path,i,depth,&complete,stop,ctx);
        if (stop && !complete) return false;
    }
    return complete;
}

bool file_hub_scan_counts(const char *sd_root,int counts[HUB_SHORTCUT_COUNT]) {
    return file_hub_probe_counts(sd_root,counts,NULL,NULL);
}

static void capacity(char out[32],uint64_t bytes) {
    if (bytes>=1073741824ULL) snprintf(out,32,"%.2f GB",(double)bytes/1073741824.0);
    else if (bytes>=1048576ULL) snprintf(out,32,"%.1f MB",(double)bytes/1048576.0);
    else if (bytes) snprintf(out,32,"%.1f KB",(double)bytes/1024.0);
    else snprintf(out,32,"0 MB");
}

static void card_border(mogo_canvas_t *c,mogo_rect_t r,int radius) {
    ui_draw_round_rect_raw(c,r,radius,80);
    if (r.w>2 && r.h>2)
        ui_draw_round_rect_raw(c,(mogo_rect_t){r.x+1,r.y+1,r.w-2,r.h-2},radius>1?radius-1:0,80);
}

void file_hub_draw(mogo_canvas_t *c,const file_hub_t *h,bool english) {
    const char *titles[]={TR("WiFi传输","Wi-Fi"),TR("热点传输","Hotspot"),TR("USB传输","USB")};
    const char *descriptions[]={TR("同一网络","Same network"),TR("连接设备热点","Join device AP"),
                                TR("连接电脑","Connect to PC")};
    const char *names[]={TR("书籍","Books"),TR("字体","Fonts"),TR("常规壁纸","Wallpapers"),
                         TR("透明书封","Book covers"),TR("阅读背景","Page backgrounds"),
                         TR("图片总目录","Pictures"),TR("全部文件","All files")};
    const char *units_zh[]={"%d 本 · %s","%d 个 · %s","%d 张 · %s","%d 张 · %s","%d 张 · %s","%d 张 · %s"};
    const char *units_en[]={"%d books · %s","%d fonts · %s","%d imgs · %s","%d imgs · %s","%d imgs · %s","%d imgs · %s"};

    ui_line(c,36,109,250,38,21,TR("存储卡","Storage"),ALIGN_LEFT,0,15);
    int used=0;
    if (h->mounted && h->total && h->used<=h->total) {
        char a[32],b[32],detail[100];
        capacity(a,h->total);
        ui_line(c,648,109,300,38,20,a,ALIGN_RIGHT,0,15);
        capacity(a,h->used); capacity(b,h->total-h->used);
        snprintf(detail,sizeof detail,TR("已用 %s · 可用 %s","Used %s · Free %s"),a,b);
        ui_line(c,36,149,612,34,16,detail,ALIGN_LEFT,0,15);
        used=(int)(h->used*612/h->total);
    } else {
        ui_line(c,648,109,300,38,20,h->mounted?TR("未知","Unknown"):TR("未挂载","Unmounted"),ALIGN_RIGHT,0,15);
        ui_line(c,36,149,612,34,16,h->mounted?TR("空间统计暂不可用","Capacity unavailable"):
                                              TR("请检查 TF 卡","Check the TF card"),ALIGN_LEFT,0,15);
    }
    mogo_fill(c,(mogo_rect_t){36,178,612,6},13);
    if (used) mogo_fill(c,(mogo_rect_t){36,178,used,6},0);

    ui_line(c,36,226,612,32,18,TR("传输文件","Transfer files"),ALIGN_LEFT,0,15);
    int method=ui_px(20),description=ui_px(15);
    for (int i=0;i<3;i++) {
        int w=transfer(i).w-14;
        method=ui_fit_px(method,w,28,titles[i]);
        description=ui_fit_px(description,w,24,descriptions[i]);
    }
    for (int i=0;i<3;i++) {
        mogo_rect_t r=transfer(i);
        int cx=r.x+r.w/2;
        ui_draw_round_rect_raw(c,r,16,168);
        symbol(c,(unsigned)i,cx,r.y+29,true);
        ui_line_px(c,cx,r.y+67,r.w-14,28,method,titles[i],ALIGN_CENTER,0,15,UI_FIT);
        ui_line_px(c,cx,r.y+96,r.w-14,24,description,descriptions[i],ALIGN_CENTER,0,15,UI_FIT);
    }

    mogo_fill(c,(mogo_rect_t){36,476,612,2},12);
    ui_line(c,36,505,612,34,18,TR("快捷目录","Shortcuts"),ALIGN_LEFT,0,15);
    for (int i=-1;i<7;i++) {
        mogo_rect_t r=entry(i);
        bool wide=i<0 || i==6;
        card_border(c,r,wide?18:16);
        int icon_cx=r.x+(wide?42:38),icon_cy=r.y+r.h/2;
        if (wide) file_icon_draw(c,i<0?FILE_IC_FOLDER_SYNC:FILE_IC_FOLDER_OPEN,icon_cx,icon_cy,38,
                                 (i<0 || h->mounted)?0:8);
        else symbol(c,(unsigned)(FILE_IC_BOOK_OPEN+i),icon_cx,icon_cy,h->mounted);

        const char *title=i<0?TR("阅读同步","Reading sync"):names[i];
        char detail_buf[64];
        const char *detail;
        if (i<0) detail=TR("双机同步共有书籍的阅读进度","Sync progress between two X7P readers");
        else if (i==6) detail=h->mounted?TR("浏览 TF 卡完整目录","Browse all TF card files"):
                                         TR("TF 卡未挂载","TF card unmounted");
        else {
            if (h->mounted) snprintf(detail_buf,sizeof detail_buf,english?units_en[i]:units_zh[i],
                                     h->counts[i],short_dirs[i]);
            else snprintf(detail_buf,sizeof detail_buf,"— · %s",short_dirs[i]);
            detail=detail_buf;
        }
        int tx=r.x+(wide?80:74),w=wide?482:r.w-86;
        ui_line(c,tx,r.y+(wide?28:46),w,wide?34:44,22,title,ALIGN_LEFT,0,15);
        ui_line_px(c,tx,r.y+(wide?61:91),w,wide?28:38,ui_px(16),detail,ALIGN_LEFT,4,15,UI_VALUE);
        if (wide) ui_draw_icon(c,r.x+r.w-26,r.y+43,26,UI_ICON_CHEVRON_RIGHT,80);
    }
}
