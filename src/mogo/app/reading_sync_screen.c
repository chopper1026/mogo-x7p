// SPDX-License-Identifier: GPL-3.0-only
#include "reading_sync_screen.h"
#include "chart_paint.h"
#include "file_hub.h"
#include <stdio.h>
#include <string.h>

#define TR(zh,en) (english?(en):(zh))
static const mogo_rect_t back_key={16,64,96,88},primary={36,944,612,82},secondary={36,1044,612,76};
static const mogo_rect_t manual={36,964,612,76},cancel={36,1058,612,72},enter={36,982,612,82};
static const mogo_rect_t setup={36,822,612,72},list={36,1082,612,58};
static mogo_rect_t mode(int i) { return (mogo_rect_t){41+301*i,299,301,68}; }
static mogo_rect_t role(int i) { return (mogo_rect_t){36,434+184*i,612,166}; }
static mogo_rect_t peer(int i) { return (mogo_rect_t){36,334+104*i,612,104}; }
static mogo_rect_t pager(int i) { return (mogo_rect_t){i?478:36,876,170,60}; }
static mogo_rect_t key(int i) { return (mogo_rect_t){36+i%3*210,414+i/3*132,192,114}; }
static bool inside(mogo_rect_t r,int x,int y) {
    return x>=r.x && y>=r.y && x<r.x+r.w && y<r.y+r.h;
}
static bool terminal(sync_phase_t p) {
    return p>=SYNC_DONE && p!=SYNC_MANUAL;
}
static void reset(sync_screen_t *s) {
    *s=(sync_screen_t){.card=s->card,.hotspot=s->hotspot};
}
void sync_screen_close(sync_screen_t *s) {
    if (s->active) reading_sync_stop();
    reset(s);
}
bool sync_screen_tick(sync_screen_t *s,uint32_t now) {
    if (!s->active) return false;
    sync_status_t v;
    reading_sync_snapshot(&v);
    if ((s->view.phase==SYNC_MANUAL || s->view.phase==SYNC_CODE || s->view.phase==SYNC_PAIR) && v.phase==SYNC_SEARCH) return false;
    if (v.phase==s->view.phase && v.count==s->view.count) {
        if (v.phase!=SYNC_RUNNING || now-s->refreshed<2000 ||
            !memcmp(&v.progress,&s->view.progress,sizeof v.progress) || !reading_sync_pause()) return false;
    }
    s->view=v;
    s->refreshed=now;
    if (terminal(v.phase)) {
        s->active=false;
        memset(s->entry,0,sizeof s->entry);
    }
    return true;
}
static bool parse_ip(const char *text,uint32_t *addr) {
    uint32_t ip=0;
    for (int i=0;i<4;i++) {
        unsigned n=0,x=0;
        const char *at=text;
        while (*text>='0' && *text<='9') {
            if (++n>3) return false;
            x=x*10+(unsigned)(*text++-'0');
        }
        if (!n || (n>1 && *at=='0') || x>255 || (i<3?*text!='.':*text!=0)) return false;
        ip=ip*256+x;
        if (i<3) text++;
    }
    *addr=ip;
    return true;
}
static void ip_text(char out[16],uint32_t v) {
    snprintf(out,16,"%u.%u.%u.%u",(unsigned)(v>>24),(unsigned)(v>>16&255),
             (unsigned)(v>>8&255),(unsigned)(v&255));
}
static void set_entry(sync_screen_t *s,sync_phase_t phase) {
    s->view.phase=phase;
    memset(s->entry,0,sizeof s->entry);
    s->invalid=false;
}
sync_action_t sync_screen_input(sync_screen_t *s,bool back,int swipe,int a,int b,int x,int y) {
#define HIT(r) (!swipe && inside((r),a,b) && inside((r),x,y))
    sync_phase_t p=s->view.phase;
    if (back || HIT(back_key)) {
        if (p==SYNC_MENU) return SYNC_EXIT;
        if (p==SYNC_CODE || p==SYNC_MANUAL) set_entry(s,SYNC_SEARCH);
        else sync_screen_close(s);
        return SYNC_STAY;
    }
    if (p==SYNC_MENU) {
        if (HIT(mode(0)) || HIT(mode(1))) s->hotspot=HIT(mode(1));
        else if (HIT(setup)) return s->hotspot?SYNC_AP_SETTINGS:SYNC_WIFI_SETTINGS;
        else if (s->hotspot && HIT(primary)) return SYNC_WIFI_SETTINGS;
        else if (HIT(role(0)) || HIT(role(1))) {
            s->host=HIT(role(0));
            s->active=reading_sync_start(s->host,s->hotspot,s->card);
            s->view.phase=s->active?SYNC_START:SYNC_BUSY;
        }
    } else if (p==SYNC_SEARCH) {
        if (HIT(manual)) set_entry(s,SYNC_MANUAL);
        else if (HIT(cancel)) sync_screen_close(s);
        else if (swipe>0 || HIT(pager(1))) { if ((s->page+1)*5<s->view.count) s->page++; }
        else if (swipe<0 || HIT(pager(0))) { if (s->page) s->page--; }
        else for (unsigned i=0;i<5 && s->page*5+i<s->view.count;i++) {
            if (!HIT(peer(i))) continue;
            s->selected=s->view.addresses[s->page*5+i];
            set_entry(s,SYNC_CODE);
            break;
        }
    } else if (p==SYNC_MANUAL || p==SYNC_CODE) {
        size_t n=strlen(s->entry);
        if (HIT(list)) set_entry(s,SYNC_SEARCH);
        else if (HIT(enter)) {
            if (p==SYNC_MANUAL) {
                if (parse_ip(s->entry,&s->selected) &&
                    reading_sync_allowed(s->view.local,s->view.mask,s->selected)) set_entry(s,SYNC_CODE);
                else s->invalid=true;
            } else if (n==SYNC_DIGITS && reading_sync_choose(s->selected,s->entry)) {
                set_entry(s,SYNC_PAIR);
            } else s->invalid=true;
        } else for (int i=0;i<12;i++) if (HIT(key(i))) {
            if (i==11) { if (n) s->entry[--n]=0; }
            else if (n<(p==SYNC_CODE?SYNC_DIGITS:15) && (i!=9 || p==SYNC_MANUAL)) {
                s->entry[n]="123456789.0"[i];
                s->entry[n+1]=0;
            }
            s->invalid=false;
            break;
        }
    } else if (terminal(p) && HIT(primary)) reset(s);
    else if (p==SYNC_CONFIRM && s->host && HIT(primary)) reading_sync_allow();
    else if (!terminal(p) && HIT(secondary)) sync_screen_close(s);
    return SYNC_STAY;
#undef HIT
}

static void sync_label(mogo_canvas_t *c,int x,int y,int px,int width,const char *text,bool filled) {
    ui_line(c,x,y,width,42,px,text,ALIGN_CENTER,filled?15:0,filled?0:15);
}
static void button(mogo_canvas_t *c,mogo_rect_t r,const char *text,bool filled) {
    if (filled) ui_fill_round_rect_raw(c,r,18,0);
    else ui_draw_round_rect_raw(c,r,18,148);
    sync_label(c,r.x+r.w/2,r.y+r.h/2,22,r.w-22,text,filled);
}
static const char *title(sync_phase_t p,bool english) {
    switch (p) {
    case SYNC_MENU:return TR("阅读同步","Reading sync");
    case SYNC_START:return TR("正在准备","Preparing");
    case SYNC_WAIT:return TR("等待加入","Waiting for another reader");
    case SYNC_SEARCH:return TR("搜索创建方","Find a reader");
    case SYNC_MANUAL:return TR("输入对方 IP","Enter IP address");
    case SYNC_CODE:return TR("输入配对码","Enter pairing code");
    case SYNC_PAIR:return TR("正在配对","Pairing");
    case SYNC_CONFIRM:return TR("确认同步","Confirm sync");
    case SYNC_RUNNING:return TR("同步中","Syncing");
    case SYNC_DONE:return TR("同步完成","Sync complete");
    case SYNC_TIMEOUT:return TR("等待超时","Timed out");
    case SYNC_OFFLINE:return TR("请检查网络连接","Check your connection");
    case SYNC_CARD:return TR("请检查 TF 卡","Check the TF card");
    case SYNC_BUSY:return TR("设备繁忙，请稍后重试","Busy. Try again later.");
    case SYNC_REJECTED:return TR("配对失败，请重新创建","Pairing failed. Start again.");
    default:return TR("同步未完成","Sync interrupted");
    }
}
void sync_screen_progress(mogo_canvas_t *c,const sync_status_t *v,bool english) {
    char line[112];
    sync_phase_t p=v->phase;
    mogo_fill(c,(mogo_rect_t){36,390,612,300},15);
    const rx_progress_t *r=&v->progress;
    if (p==SYNC_RUNNING) {
        const char *steps[]={TR("扫描书籍","Scanning"),TR("校验内容","Verifying books"),
            TR("匹配共有书籍","Matching"),TR("交换阅读进度","Sharing positions"),TR("确认结果","Finishing")};
        sync_label(c,342,437,25,580,steps[r->stage],false);
    }
    snprintf(line,sizeof line,TR("已扫描 %u    已校验 %u / %u","Scanned %u    Checked %u / %u"),r->scanned,r->hashed,r->candidates);
    sync_label(c,342,542,21,586,line,false);
    snprintf(line,sizeof line,TR("共有 %u    已确认 %u    本机更新 %u","Shared %u    Confirmed %u    Updated here %u"),r->matched,r->completed,r->updated);
    sync_label(c,342,628,21,590,line,false);
}

void sync_screen_draw(mogo_canvas_t *c,const sync_screen_t *s,bool english) {
    const sync_status_t *v=&s->view;
    sync_phase_t p=v->phase;
    char line[112],ip[16];
    sync_label(c,64,108,21,86,TR("返回","Back"),false);
    sync_label(c,342,108,28,446,title(p,english),false);
    if (p==SYNC_MENU) {
        sync_label(c,342,198,24,590,TR("仅同步共有书籍的较远进度","Keep the furthest position in shared books"),false);
        sync_label(c,342,240,18,590,TR("仅限 X7P，不传输书籍内容","X7P only. No book text is sent."),false);
        button(c,mode(0),TR("已有 WiFi","Wi-Fi"),!s->hotspot);
        button(c,mode(1),TR("设备热点","Device hotspot"),s->hotspot);
        sync_label(c,342,399,17,608,s->hotspot?TR("先开启本机热点，另一台在 Wi-Fi 设置中连接","Start a hotspot and join it in Wi-Fi settings"):
              TR("两台阅读器连接同一 Wi-Fi","Connect both readers to the same Wi-Fi"),false);
        for (int i=0;i<2;i++) {
            mogo_rect_t box=role(i);
            ui_draw_round_rect_raw(c,box,20,140);
            file_sync_icon(c,92,box.y+80,i!=0);
            sync_label(c,350,box.y+55,26,450,i?TR("加入同步","Join sync"):TR("创建同步","Create sync"),false);
            sync_label(c,350,box.y+110,18,478,i?TR("选择对方并输入配对码","Select a reader and enter its code"):
                TR("显示配对码，核对后允许同步","Display code and approve the request"),false);
        }
        button(c,setup,s->hotspot?TR("管理传书热点","Manage transfer hotspot"):TR("Wi-Fi 设置","Wi-Fi settings"),false);
        if (s->hotspot) button(c,primary,TR("连接对方热点","Join the other hotspot"),false);
        sync_label(c,342,1084,17,600,s->hotspot?TR("退出同步后，可在传书页关闭热点","Stop the hotspot in Transfers when finished"):
              TR("请将相同内容的书放入两台设备的 books 目录","Place the same books in both books folders"),false);
        return;
    }
    if (p==SYNC_MANUAL || p==SYNC_CODE) {
        button(c,(mogo_rect_t){36,224,612,96},s->entry[0]?s->entry:"_",false);
        ip_text(ip,p==SYNC_CODE?s->selected:v->local);
        sync_label(c,342,359,20,590,s->invalid?TR("请检查输入","Check your entry"):ip,false);
        for (int i=0;i<12;i++) {
            if (i==9 && p==SYNC_CODE) continue;
            char text[2]={"123456789.0"[i<11?i:0],0};
            button(c,key(i),i==11?TR("删除","Delete"):text,false);
        }
        button(c,enter,p==SYNC_CODE?TR("配对","Pair"):TR("下一步","Next"),true);
        button(c,list,TR("返回列表","Back to list"),false);
        return;
    }
    ip_text(ip,v->peer?v->peer:v->local);
    if (p==SYNC_SEARCH) {
        sync_label(c,342,234,21,602,v->count?TR("选择创建方","Select a reader"):TR("搜索中，也可手动输入 IP","Searching. You can also enter an IP."),false);
        for (unsigned i=0;i<5 && s->page*5+i<v->count;i++) {
            ip_text(ip,v->addresses[s->page*5+i]);
            button(c,peer(i),ip,false);
        }
        if (s->page) button(c,pager(0),TR("上一页","Previous"),false);
        if ((s->page+1)*5<v->count) button(c,pager(1),TR("下一页","Next"),false);
        button(c,manual,TR("手动输入 IP","Enter IP manually"),false);
        button(c,cancel,TR("取消","Cancel"),false);
        return;
    }
    if (v->local) sync_label(c,342,285,25,596,ip,false);
    if (p==SYNC_WAIT) {
        sync_label(c,342,436,22,560,TR("一次性配对码","One-time pairing code"),false);
        snprintf(line,sizeof line,"%.4s  %.4s  %.4s  %.4s",v->code,v->code+4,v->code+8,v->code+12);
        sync_label(c,342,523,36,590,line,false);
        sync_label(c,342,634,19,598,TR("请在另一台 X7P 上输入，三分钟内有效","Enter on the other X7P within three minutes"),false);
    } else if (p==SYNC_CONFIRM) {
        sync_label(c,342,459,23,600,s->host?TR("已配对，允许交换阅读进度？","Paired. Share reading positions?"):
            TR("已配对，等待对方确认","Paired. Waiting for approval"),false);
        if (s->host) button(c,primary,TR("允许同步","Allow sync"),true);
    } else if (p==SYNC_RUNNING || terminal(p)) {
        sync_screen_progress(c,v,english);
        const rx_progress_t *r=&v->progress;
        if (p==SYNC_DONE && !r->matched) sync_label(c,342,743,21,580,TR("没有相同内容的书籍","No matching books"),false);
        if (p==SYNC_ERROR) sync_label(c,342,743,19,580,TR("已保存的进度仍有效，可重新同步","Saved positions are kept. You can retry."),false);
    }
    if (terminal(p)) button(c,primary,TR("返回阅读同步","Return to reading sync"),true);
    else button(c,secondary,TR("取消","Cancel"),false);
}
