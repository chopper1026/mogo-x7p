// SPDX-License-Identifier: GPL-3.0-only
#include "journal_screen.h"

const char *journal_notice(const journal_store_t *s,bool available,bool english) {
    if (!available) return english?"No TF card":"未检测到存储卡";
    if (s->write_failed) return english?"Stats save failed. Retry pending.":"统计保存失败，等待重试";
    if (s->error || s->history_error) return english?"Cannot read history":"无法读取统计，原记录已保留";
    if (s->full) return english?"Statistics limit reached":"阅读统计已达上限";
    if (!s->today.serial) return english?"Set the clock":"日期未校准";
    return NULL;
}
void journal_enter(journal_screen_t *j,unsigned style) {
    journal_store_t *s=&j->store;
    j->ui=(reading_stats_ui_state_t){.cal_month=s->model.active.month,.cal_selected_day=s->today.day,
                                     .chart_style=style};
    s->history_error=false;
    reading_stats_book_detail_clear(&s->detail);
}
static void pick_detail(journal_screen_t *j,uint32_t month) {
    const reading_stats_book_detail_t *d=&j->store.detail;
    j->ui.detail_month=month;
    j->ui.detail_day=1;
    for (unsigned i=d->day_count;i>0;i--) {
        if (d->days[i-1].month==month) { j->ui.detail_day=d->days[i-1].day; break; }
    }
}
static void step_month(journal_screen_t *j,int step) {
    reading_stats_ui_state_t *u=&j->ui;
    journal_store_t *s=&j->store;
    uint32_t ym=reading_stats_month_step(u->book_detail_open?u->detail_month:u->cal_month,step);
    if (!ym || ym>s->model.active.month) return;
    if (u->book_detail_open) { pick_detail(j,ym); return; }
    if (!journal_select(s,ym)) return;
    u->cal_month=ym;
    u->cal_page=0;
    reading_journal_date_t date;
    if (ym==s->model.active.month) u->cal_selected_day=s->today.day;
    else if (reading_stats_month_info(ym,&date)) {
        const reading_stats_month_t *m=journal_month(s,ym);
        u->cal_selected_day=date.days;
        for (int d=date.days;d>0;d--) {
            if (reading_stats_month_at(m,d,0)) { u->cal_selected_day=d; break; }
        }
    }
}
static void step_page(journal_screen_t *j,int step) {
    reading_stats_ui_state_t *u=&j->ui;
    unsigned *page=&u->book_page,count=j->store.model.book_count,per=5;
    if (u->tab==READING_STATS_TAB_CALENDAR) {
        const reading_stats_month_t *m=journal_month(&j->store,u->cal_month);
        if (!m) return;
        count=u->cal_show_month_books?reading_stats_month_books(m,0,NULL,0):
              reading_stats_month_totals(m,u->cal_selected_day).books;
        page=&u->cal_page;
        per=3;
    }
    if (step<0 && *page) --*page;
    else if (step>0 && (*page+1)*per<count) ++*page;
}
static ui_reading_stats_hit_t hit(const journal_screen_t *j,bool ready,int x,int y) {
    const journal_store_t *s=&j->store;
    return ui_reading_stats_hit(&j->ui,&s->model,journal_month(s,j->ui.cal_month),
                                &s->detail,&s->today,ready,x,y);
}
journal_command_t journal_input(journal_screen_t *j,bool available,bool back,int swipe,
                                int x,int y,int x0,int y0) {
    reading_stats_ui_state_t *u=&j->ui;
    journal_store_t *s=&j->store;
    bool ready=available && s->loaded && !s->error && s->today.serial;
    if (swipe) {
        if (!ready) return JOURNAL_STAY;
        if (u->book_detail_open) {
            if (y0>=440 && y0<790) step_month(j,swipe);
        } else if (u->tab==READING_STATS_TAB_CALENDAR) {
            if (y0>=300 && y0<660) step_month(j,swipe);
            else if (y0>=710 && y0<UI_NAV_TOP) step_page(j,swipe);
        } else if (u->tab==READING_STATS_TAB_BOOKS && y0>=230 && y0<UI_NAV_TOP) step_page(j,swipe);
        return JOURNAL_STAY;
    }
    ui_reading_stats_hit_t h={.kind=UI_STATS_HIT_BACK};
    if (!back) {
        h=hit(j,ready,x,y);
        ui_reading_stats_hit_t start=hit(j,ready,x0,y0);
        if (start.kind!=h.kind || start.value!=h.value || start.book_id!=h.book_id) return JOURNAL_STAY;
    }
    if (h.kind==UI_STATS_HIT_HOME) return JOURNAL_EXIT;
    if (h.kind==UI_STATS_HIT_BACK) {
        if (!u->book_detail_open) return JOURNAL_EXIT;
        u->book_detail_open=false;
        reading_stats_book_detail_clear(&s->detail);
        return JOURNAL_STAY;
    }
    if (!ready) return JOURNAL_STAY;
    switch (h.kind) {
    case UI_STATS_HIT_TAB: u->tab=h.value; break;
    case UI_STATS_HIT_MONTH_PREV: case UI_STATS_HIT_DETAIL_MONTH_PREV: step_month(j,-1); break;
    case UI_STATS_HIT_MONTH_NEXT: case UI_STATS_HIT_DETAIL_MONTH_NEXT: step_month(j,1); break;
    case UI_STATS_HIT_CAL_DAY: u->cal_selected_day=h.value; u->cal_show_month_books=false; u->cal_page=0; break;
    case UI_STATS_HIT_CAL_MODE: u->cal_show_month_books=h.value!=0; u->cal_page=0; break;
    case UI_STATS_HIT_PAGE_PREV: step_page(j,-1); break;
    case UI_STATS_HIT_PAGE_NEXT: step_page(j,1); break;
    case UI_STATS_HIT_OPEN_BOOK_DETAIL:
        if (journal_detail(s,h.book_id)) {
            u->book_detail_open=true;
            pick_detail(j,s->detail.day_count?s->detail.days[s->detail.day_count-1].month:s->model.active.month);
        }
        break;
    case UI_STATS_HIT_CHART_STYLE:
        u->chart_style=h.value;
        if (h.value==READING_STATS_STYLE_HEATMAP && u->chart_range>READING_STATS_RANGE_30D)
            u->chart_range=READING_STATS_RANGE_14D;
        break;
    case UI_STATS_HIT_CHART_METRIC: u->chart_metric=h.value; break;
    case UI_STATS_HIT_CHART_RANGE: u->chart_range=h.value; break;
    case UI_STATS_HIT_BOOK_SORT: u->book_sort=h.value; u->book_page=0; break;
    case UI_STATS_HIT_DETAIL_DAY: u->detail_day=h.value; break;
    case UI_STATS_HIT_OPEN_READER: return JOURNAL_OPEN;
    default: break;
    }
    return JOURNAL_STAY;
}
void journal_draw(mogo_canvas_t *fb,const journal_screen_t *j,bool available,bool english) {
    const journal_store_t *s=&j->store;
    ui_reading_stats_detail(fb,english,&j->ui,&s->model,journal_month(s,j->ui.cal_month),
                            &s->detail,&s->today,available,journal_notice(s,available,english));
}
