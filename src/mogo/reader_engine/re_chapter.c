/*
 * SPDX-FileCopyrightText: 2026 chopper1026
 * SPDX-License-Identifier: GPL-3.0-only
 * 中文：章级事务、作者层与版心物化；不拥有书源、不读写持久化或触摸设备。
 * English: Chapter admission, author styling and page materialization, without owning the source or touching persistence or hardware.
 */
#include "re_chapter.h"
#include "re_html.h"

#define PAGE_GROUP 32u
#define ORIGIN_NODE_BITS 17u
#define ORIGIN_NODE_MASK ((1u<<ORIGIN_NODE_BITS)-1u)
#define ORIGIN_EXTENDED (UINT32_MAX & ~ORIGIN_NODE_MASK)
_Static_assert(RE_DOM_NODE_LIMIT<=ORIGIN_NODE_MASK+1u && RE_DOM_STRING_MAX<(ORIGIN_EXTENDED>>ORIGIN_NODE_BITS),"packed page origin");
// 普通页首压入一个字，腾出投影字节；超长借用叶仍能用第二个字保存完整局部偏移。
// Pack ordinary origins in one word to leave room for a projected byte. Long borrowed leaves keep the full local offset in the second word.
typedef struct {
    const re_page_t *page;
    uint32_t origin,value;
} slot_t;
_Static_assert(sizeof(slot_t)==sizeof(void*)+2u*sizeof(uint32_t),"page slot must not grow");
static uint32_t local_offset(const slot_t *s) {
    return s->origin>=ORIGIN_EXTENDED?s->value:s->origin>>ORIGIN_NODE_BITS;
}
enum { MARK_STEP=4 };
typedef struct { uint32_t node; uint16_t w,h; } dimension_t;
typedef struct {
    re_layout_mark_t next;
    re_layout_mark_t marks[RE_CHAPTER_PAGE_LIMIT/MARK_STEP];
    dimension_t *images;
    uint32_t image_count,container,keep_pages;
    bool pending,index_only;
} progress_t;
struct re_chapter_data {
    progress_t *progress;
    const re_dom_t *dom;
    const re_css_styles_t *styles;
    slot_t *slots[RE_CHAPTER_PAGE_LIMIT/PAGE_GROUP];
    uint32_t count, slice, slice_count, source_begin, source_end;
    uint16_t fragment;
    bool vertical;
    re_layout_geometry_t geometry;
};
typedef struct {
    re_arena_t *memory;
    re_chapter_data_t *data;
    const re_chapter_options_t *opts;
    bool index_only, retention_failed;
    re_layout_flow_t *flow;
    uint32_t limit;
    bool paused;
} builder_t;
static slot_t *slot(const re_chapter_data_t *d,uint32_t page){return &d->slots[page/PAGE_GROUP][page%PAGE_GROUP];}
static bool matches_start(const re_chapter_data_t *data,uint32_t page,const re_page_t *source);
static mogo_result_t retain_page(void *ctx,uint32_t page,const re_page_t *source){
    builder_t *b=ctx;
    if(b->opts->cancelled&&b->opts->cancelled(b->opts->cancel_ctx))return MOGO_ERR_NOT_FINISHED;
    if (b->flow && page<b->data->count) {
        /* The first overlapping page starts midway through its content. */
        if (page==b->flow->start.page || matches_start(b->data,page,source)) return MOGO_OK;
        return MOGO_ERR_INVALID_STATE;
    }
    if (page!=b->data->count) return MOGO_ERR_INVALID_STATE;
    if(page>=RE_CHAPTER_PAGE_LIMIT)return MOGO_ERR_INVALID_SIZE;
    if(!b->flow && page%PAGE_GROUP==0){
        slot_t *entries=re_arena_calloc(b->memory,PAGE_GROUP,sizeof(*entries));
        if(!entries){b->retention_failed=true;return MOGO_ERR_NO_MEM;}
        b->data->slots[page/PAGE_GROUP]=entries;
    }
    slot_t *e=slot(b->data,page);
    if (b->flow && b->data->progress->keep_pages && page>=b->data->progress->keep_pages)
        b->index_only=true;
    mogo_result_t err=b->index_only?MOGO_OK:re_page_clone(b->memory,source,&e->page);
    if (b->flow && err==MOGO_ERR_NO_MEM) {
        /* The fixed index was admitted up front. Keep earlier pages and
         * avoid a second full pass when the command budget runs out. */
        b->index_only=true;
        err=MOGO_OK;
    }
    if(err==MOGO_OK){
        if (b->index_only) e->page=NULL;
        uint32_t offset=0;
        const uint32_t node=re_page_start_node(source,&offset);
        const bool extended=offset>=(ORIGIN_EXTENDED>>ORIGIN_NODE_BITS);
        e->origin=node|(extended?ORIGIN_EXTENDED:offset<<ORIGIN_NODE_BITS);
        e->value=extended?offset:RE_DOM_NO_OFFSET;
        b->data->count=page+1;
        if (b->flow) {
            if (!(page%MARK_STEP))
                b->data->progress->marks[page/MARK_STEP]=b->flow->current.page<page?
                    b->flow->current:b->flow->previous;
            if (page+1>=b->limit && page+1<RE_CHAPTER_PAGE_LIMIT) {
                b->paused=true;
                return MOGO_ERR_NOT_FINISHED;
            }
        }
    } else b->retention_failed=true;
    return err;
}
static mogo_result_t make_styles(re_arena_t *memory,const re_doc_t *doc,uint16_t fragment,const re_dom_t *dom,
    re_arena_t *head_storage,const re_dom_t *head,const re_css_prefs_t *prefs,re_css_styles_t **out){
    re_arena_t rules;
    // 已通过原始流校验的作者章也能做低水位重放；内存不足时不默默丢弃作者样式。
    // Verified authored chapters can replay at low water too; do not silently drop their CSS on OOM.
    const bool recovery=memory->reserve==RE_ARENA_REPLAY_RESERVE;
    re_arena_init(&rules,RE_ARENA_BLOCK_SMALL,
        recovery?(doc?RE_ARENA_REPLAY_PAGE_BUDGET:RE_ARENA_BLOCK_SMALL):RE_CHAPTER_RULE_BUDGET,memory->reserve);
    rules.bank=memory->bank;
    re_css_t *sheet=NULL;
    mogo_result_t css=MOGO_OK;
    if(prefs->book_style){
        sheet=re_css_create(&rules);
        // 首片随候选片一并保留，样式读取不重新扫描正文。/ Retain the first slice with the candidate; CSS loading never rescans the body.
        if(sheet && head)(void)re_css_add_dom(sheet,doc,fragment,head);
        css=sheet?re_css_add_dom(sheet,doc,fragment,dom):MOGO_ERR_NO_MEM;
    }
    re_arena_reset(head_storage);
    mogo_result_t err=recovery && doc && css!=MOGO_OK?css:re_css_compute(memory,sheet,dom,prefs,out);
    re_arena_reset(&rules);
    return err;
}
static unsigned position_rank(void *ctx,const re_html_slice_t *slice){
    const re_xpointer_t *xp=ctx;
    re_xp_target_t hit=re_xpointer_resolve(slice->dom,xp->fragment,xp);
    const re_node_t *n=re_dom_node(slice->dom,hit.node);
    if(hit.match==RE_XP_EXACT&&n&&!(n->flags&RE_NODE_CONTINUED))return 4;
    if(hit.match==RE_XP_EXACT)return 3;
    if(hit.match==RE_XP_NEARBY)return 2;
    if(hit.match!=RE_XP_HINT)return 0;
    // 与下一切片共用的端点优先选实际包含文本的一边。
    // At a shared boundary, prefer the slice that actually contains the text.
    return xp->text_off_hint<re_dom_text_bytes(slice->dom)?2:1;
}
typedef struct { uint32_t bound; bool last, images; } edge_choice_t;
static unsigned visible_slice(void *ctx,const re_html_slice_t *slice) {
    const edge_choice_t *edge=ctx;
    if (edge->last?slice->index>edge->bound:slice->index<edge->bound) return 0;
    const re_dom_t *dom=slice->dom;
    bool visible=false;
    for (uint32_t i=re_dom_next_text(dom,0);i&&!visible;i=re_dom_next_text(dom,i+1u)) {
        const unsigned char *text=(const unsigned char *)re_dom_text(dom,i);
        const unsigned char *end=text+re_dom_node(dom,i)->text_len;
        while (text<end && *text<=' ') ++text;
        visible=text<end;
    }
    if (edge->images && !visible) for (uint32_t i=1;i<re_dom_count(dom);++i) {
        re_dom_image_t image;
        if (!(re_dom_node(dom,i)->flags&RE_NODE_HIDDEN) && re_dom_image(dom,i,&image) && image.src && *image.src) {
            visible=true;
            break;
        }
    }
    return visible?(edge->last?slice->index+1u:1u):0;
}
static size_t work_budget(const re_chapter_options_t *opts) {
    return opts->arena_budget && opts->arena_budget<RE_ARENA_CHAPTER_BUDGET?
        opts->arena_budget:RE_ARENA_CHAPTER_BUDGET;
}
// 长章共用固定登记表，扩块减少登记笔数。小预算、纯索引和低水位路径沿用小块。
// Large chapters share a fixed allocation ledger. Keep small blocks for tight budgets, indexes and recovery.
static size_t chapter_block_size(const re_chapter_options_t *opts) {
    return !opts->index_only && !opts->geometry.bounded_recovery && work_budget(opts)>1024u*1024u
        ? RE_ARENA_BLOCK_LARGE : RE_ARENA_BLOCK_SMALL;
}
/* Capture intrinsic geometry while the verified archive is open. Workers
 * and page reconstruction never borrow the document or read image data. */
static bool image_size(void *ctx,uint32_t node,const re_dom_image_t *img,uint16_t *w,uint16_t *h) {
    (void)img;
    const progress_t *p=ctx;
    uint32_t lo=0,hi=p->image_count;
    while (lo<hi) {
        uint32_t i=lo+(hi-lo)/2;
        if (p->images[i].node<node) lo=i+1;
        else hi=i;
    }
    if (lo==p->image_count || p->images[lo].node!=node) return false;
    *w=p->images[lo].w;
    *h=p->images[lo].h;
    return *w && *h;
}
static mogo_result_t paginate_flow(const re_chapter_data_t *d,const re_layout_metrics_t *metrics,
                                    re_layout_page_fn visit,void *ctx,re_layout_flow_t *flow) {
    re_layout_metrics_t fixed;
    if (d->progress) {
        fixed=*metrics;
        fixed.image_ctx=d->progress;
        fixed.image=image_size;
        metrics=&fixed;
        if (flow) flow->container=d->progress->container;
    }
    return d->vertical?re_layout_v_flow(d->dom,d->styles,d->fragment,&d->geometry,metrics,visit,ctx,flow):
                       re_layout_h_flow(d->dom,d->styles,d->fragment,NULL,&d->geometry,metrics,visit,ctx,flow);
}
static mogo_result_t paginate(const re_chapter_data_t *d,const re_layout_metrics_t *metrics,
                              re_layout_page_fn visit,void *ctx) {
    return paginate_flow(d,metrics,visit,ctx,NULL);
}

typedef struct {
    bool (*visit)(void *,const re_page_t *);
    void *ctx;
    bool accepted;
} first_page_t;

static mogo_result_t visit_first(void *ctx,uint32_t index,const re_page_t *page) {
    first_page_t *first=ctx;
    first->accepted=!index && first->visit(first->ctx,page);
    return MOGO_ERR_NOT_FINISHED;
}

bool re_chapter_visit_first(const re_doc_t *doc,uint16_t fragment,const re_chapter_options_t *opts,
                            bool (*visit)(void *,const re_page_t *),void *ctx) {
    if (!doc || !opts || !visit || fragment>=re_doc_count(doc) || opts->geometry.bounded_recovery ||
        opts->geometry.replay_bank || (opts->cancelled && opts->cancelled(opts->cancel_ctx))) return false;
    re_arena_t work;
    re_arena_init(&work,chapter_block_size(opts),work_budget(opts),RE_ARENA_READER_RESERVE);
    re_dom_t *dom=NULL;
    re_css_styles_t *styles=NULL;
    first_page_t first={.visit=visit,.ctx=ctx};
    // Verify the entire source before replay. Stop layout at page zero without
    // retaining paint commands or publishing a truncated chapter to navigation.
    if (re_html_load(&work,doc,fragment,&dom)==MOGO_OK &&
        (!opts->cancelled || !opts->cancelled(opts->cancel_ctx)) &&
        make_styles(&work,doc,fragment,dom,NULL,NULL,&opts->style,&styles)==MOGO_OK &&
        (!opts->cancelled || !opts->cancelled(opts->cancel_ctx))) {
        if (opts->vertical)
            (void)re_layout_v(dom,styles,fragment,&opts->geometry,&opts->metrics,visit_first,&first);
        else
            (void)re_layout_h(dom,styles,fragment,NULL,&opts->geometry,&opts->metrics,visit_first,&first);
    }
    re_arena_reset(&work);
    return first.accepted;
}

/* A sole section/div wrapper is common in EPUB. Re-enter its ancestors
 * from the start, never mid-table, mid-ruby or with live inline buffers. */
static uint32_t flow_container(const re_chapter_data_t *d,uint32_t body) {
    const re_dom_t *dom=d->dom;
    for (;;) {
        uint32_t only=0;
        for (uint32_t i=re_dom_node(dom,body)->first_child;i;i=re_dom_node(dom,i)->next_sibling) {
            const re_node_t *n=re_dom_node(dom,i);
            if (n->tag==RE_TAG_TEXT) {
                const char *text=re_dom_text(dom,i);
                uint32_t j=0;
                while (j<n->text_len && (unsigned char)text[j]<=32) ++j;
                if (j==n->text_len) continue;
            }
            if (only || (n->tag!=RE_TAG_DIV && n->tag!=RE_TAG_SECTION && n->tag!=RE_TAG_ARTICLE &&
                         n->tag!=RE_TAG_MAIN) || re_css_style(d->styles,i)->value[RE_CSS_DISPLAY]!=RE_CSS_BLOCK)
                return body;
            only=i;
        }
        if (!only) return body;
        body=only;
    }
}
static bool admit_progress(re_arena_t *work,re_chapter_data_t *d,const re_chapter_options_t *opts) {
    const re_dom_t *dom=d->dom;
    uint32_t body=re_dom_body(dom),images=0,blocks=0;
    if (!body || d->geometry.window.first || d->geometry.bounded_recovery || re_dom_is_slice(dom)) return false;
    for (uint32_t i=body+1;i<re_dom_count(dom);++i) {
        const re_node_t *n=re_dom_node(dom,i);
        if (n->flags&RE_NODE_PROJECTED_IMAGE) return false;
        if (n->tag==RE_TAG_IMG || n->tag==RE_TAG_IMAGE) ++images;
        if (n->tag==RE_TAG_P || n->tag==RE_TAG_TR) ++blocks;
    }
    /* Keep short chapters eligible for immediate two-way edge prefetch. */
    uint32_t bytes=re_dom_text_bytes(dom);
    if (bytes<96u*1024u && images<12 && (blocks<64 || bytes<32u*1024u)) return false;
    re_arena_mark_t before=re_arena_mark(work);
    progress_t *p=re_arena_calloc(work,1,sizeof(*p));
    if (!p) return false;
    for (unsigned i=0;i<RE_CHAPTER_PAGE_LIMIT/PAGE_GROUP;i++) {
        d->slots[i]=re_arena_calloc(work,PAGE_GROUP,sizeof(slot_t));
        if (!d->slots[i]) { re_arena_rewind(work,before); return false; }
    }
    p->container=flow_container(d,body);
    p->keep_pages=opts->keep_pages;
    if (images && opts->metrics.image && !d->geometry.hide_images) {
        p->images=re_arena_calloc(work,images,sizeof(*p->images));
        if (!p->images) { re_arena_rewind(work,before); return false; }
        const re_layout_metrics_t *m=&opts->metrics;
        for (uint32_t i=body+1;i<re_dom_count(dom);++i) {
            re_dom_image_t img;
            if (!re_dom_image(dom,i,&img)) continue;
            if (opts->cancelled && opts->cancelled(opts->cancel_ctx)) { re_arena_rewind(work,before); return false; }
            dimension_t *v=&p->images[p->image_count++];
            v->node=i;
            (void)m->image(m->image_ctx?m->image_ctx:m->ctx,i,&img,&v->w,&v->h);
        }
    }
    d->progress=p;
    p->pending=true;
    return true;
}
static mogo_result_t extend(re_arena_t *work,re_chapter_data_t *d,const re_chapter_options_t *opts,uint32_t pages) {
    progress_t *p=d->progress;
    re_layout_flow_t flow={.start=p->next};
    uint32_t old=d->count;
    re_arena_mark_t before=re_arena_mark(work);
    builder_t b={.memory=work,.data=d,.opts=opts,.index_only=p->index_only,.flow=&flow,
                 .limit=pages>RE_CHAPTER_PAGE_LIMIT-old?RE_CHAPTER_PAGE_LIMIT:old+pages};
    mogo_result_t err=paginate_flow(d,&opts->metrics,retain_page,&b,&flow);
    if (err!=MOGO_OK && !b.paused) {
        d->count=old;
        re_arena_rewind(work,before);
        return err;
    }
    p->next=flow.current;
    p->pending=b.paused;
    p->index_only=b.index_only;
    return MOGO_OK;
}
bool re_chapter_progressive(const re_chapter_t *c) { return c && c->data && c->data->progress; }
bool re_chapter_pending(const re_chapter_t *c) { return re_chapter_progressive(c) && c->data->progress->pending; }
mogo_result_t re_chapter_extend(re_chapter_t *c,const re_chapter_options_t *opts,uint32_t pages) {
    if (!c || !c->data || !opts || !pages) return MOGO_ERR_INVALID_ARG;
    return re_chapter_pending(c)?extend(&c->storage,c->data,opts,pages):MOGO_OK;
}
// 共同的唯一发布点；封装页失败时归还整份候选章。/ The single publish point reclaims the whole candidate if sealing pages fails.
static mogo_result_t finish(re_chapter_t *chapter,re_arena_t *work,const re_doc_t *doc,uint16_t fragment,
    const re_html_slice_t *meta,re_arena_t *head_storage,const re_dom_t *head,const re_chapter_options_t *opts,
    const re_xpointer_t *target,uint32_t *page) {
    const re_dom_t *dom=meta->dom;
    re_chapter_data_t *data=NULL;
    re_css_styles_t *styles=NULL;
    mogo_result_t err=make_styles(work,doc,fragment,dom,head_storage,head,&opts->style,&styles);
    if(err==MOGO_OK && opts->cancelled && opts->cancelled(opts->cancel_ctx))err=MOGO_ERR_NOT_FINISHED;
    if(err==MOGO_OK && !(data=re_arena_calloc(work,1,sizeof(*data))))err=MOGO_ERR_NO_MEM;
    if(err==MOGO_OK){
        *data=(re_chapter_data_t){.dom=dom,.styles=styles,.fragment=fragment,.slice=meta->index,.slice_count=meta->count,
            .source_begin=meta->source_start,.source_end=meta->source_end,.vertical=opts->vertical,.geometry=opts->geometry};
        builder_t b={.memory=work,.data=data,.opts=opts,.index_only=opts->index_only};
        const re_arena_mark_t before=re_arena_mark(work);
        if (opts->first_pages && !target && doc && doc->format==RE_DOC_EPUB && opts->index_on_pressure &&
            !opts->index_only && admit_progress(work,data,opts))
            err=extend(work,data,opts,opts->first_pages);
        else err=paginate(data,&opts->metrics,retain_page,&b);
        if (b.retention_failed && opts->index_on_pressure && !b.index_only) {
            // 只释放未发布的页，复用已校验的 DOM、样式和源坐标；不重新打开书源。
            // Reclaim unpublished pages only. Retry with the verified DOM, styles and coordinates without reopening the source.
            re_arena_rewind(work,before);
            work->block_bytes=RE_ARENA_BLOCK_SMALL;
            // 次轮从第 0 页重新登记每组；只访问新 count 内的索引。
            // The next pass replaces each group from page zero; only slots below the new count are accessible.
            data->count=0;
            b.index_only=true;
            err=paginate(data,&opts->metrics,retain_page,&b);
        }
    }
    re_chapter_t next={.storage=*work,.data=data};
    uint32_t found=0;
    if(err==MOGO_OK && target && !re_chapter_locate(&next,target,&found))err=MOGO_ERR_NOT_FOUND;
    if(err==MOGO_OK){
        re_chapter_reset(chapter);
        *chapter=next;
        if(page)*page=found;
    }else re_chapter_reset(&next);
    return err;
}
static mogo_result_t load(re_chapter_t *chapter,const re_doc_t *doc,uint16_t fragment,uint32_t slice,
                       const re_chapter_options_t *opts,const re_xpointer_t *target,uint32_t *page,const re_chapter_slice_choice_t *custom){
    if(!chapter||!opts||fragment>=re_doc_count(doc))return MOGO_ERR_INVALID_ARG;
    if(opts->cancelled&&opts->cancelled(opts->cancel_ctx))return MOGO_ERR_NOT_FINISHED;
    const bool recovery=opts->geometry.bounded_recovery;
    size_t budget=work_budget(opts);
    if (opts->geometry.replay_bank && !recovery) return MOGO_ERR_INVALID_ARG;
    if (recovery) {
        // 切片选择有独立源缓冲；预留库只服务有界整章索引。/ Slice selection has its own source scratch; the bank backs bounded whole-chapter indexes only.
        if (!opts->index_only || target || custom || slice!=RE_CHAPTER_WHOLE) return MOGO_ERR_INVALID_ARG;
        if (budget>RE_ARENA_REPLAY_CHAPTER_BUDGET) budget=RE_ARENA_REPLAY_CHAPTER_BUDGET;
    }
    re_arena_t work;
    re_arena_init(&work,chapter_block_size(opts),budget,recovery?RE_ARENA_REPLAY_RESERVE:RE_ARENA_READER_RESERVE);
    work.bank=opts->geometry.replay_bank;
    re_html_slice_t metadata={.count=1};
    const re_dom_t *head=NULL;
    re_arena_t head_storage={0};
    re_arena_t *keep_head=opts->style.book_style?&head_storage:NULL;
    const re_dom_t **head_out=keep_head?&head:NULL;
    mogo_result_t err;
    if(!target && !custom && slice==RE_CHAPTER_WHOLE){
        re_dom_t *loaded=NULL;
        err=re_html_load(&work,doc,fragment,&loaded);metadata.dom=loaded;
    }else{
        re_html_choose_fn choose=NULL;
        void *ctx=NULL;
        edge_choice_t choice;
        if(custom){choose=custom->choose;ctx=custom->ctx;}
        else if(target){choose=position_rank;ctx=(void *)target;}
        else if(slice==RE_CHAPTER_FIRST || slice==RE_CHAPTER_LAST ||
                (slice&~RE_CHAPTER_RANGE_INDEX)==RE_CHAPTER_FROM(0) ||
                (slice&~RE_CHAPTER_RANGE_INDEX)==RE_CHAPTER_THROUGH(0)){
            choice=(edge_choice_t){.bound=slice==RE_CHAPTER_FIRST?0:slice&RE_CHAPTER_RANGE_INDEX,
                .last=slice==RE_CHAPTER_LAST || (slice&~RE_CHAPTER_RANGE_INDEX)==RE_CHAPTER_THROUGH(0),
                .images=!opts->geometry.hide_images};
            choose=visible_slice;ctx=&choice;
        }
        err=re_html_select_slice(doc,fragment,slice,choose,ctx,&work,&metadata,keep_head,head_out);
        work.budget=budget;
        if(err==MOGO_OK && work.committed>budget)err=MOGO_ERR_NO_MEM;
        if(err==MOGO_OK && custom && custom->complete)err=custom->complete(custom->ctx,&metadata);
    }
    if(err==MOGO_OK && opts->cancelled && opts->cancelled(opts->cancel_ctx))err=MOGO_ERR_NOT_FINISHED;
    if(err==MOGO_OK)return finish(chapter,&work,doc,fragment,&metadata,&head_storage,head,opts,target,page);
    re_arena_reset(&head_storage);
    re_arena_reset(&work);
    return err;
}
mogo_result_t re_chapter_build(re_chapter_t *chapter,uint16_t fragment,const re_chapter_options_t *opts,
    re_chapter_populate_fn populate,void *ctx) {
    if(!chapter||!opts||!populate)return MOGO_ERR_INVALID_ARG;
    if(opts->cancelled&&opts->cancelled(opts->cancel_ctx))return MOGO_ERR_NOT_FINISHED;
    re_arena_t work;
    const bool recovery=opts->geometry.bounded_recovery;
    size_t budget=work_budget(opts);
    if (opts->geometry.replay_bank && !recovery) return MOGO_ERR_INVALID_ARG;
    if (recovery) {
        if (!opts->index_only) return MOGO_ERR_INVALID_ARG;
        if (budget>RE_ARENA_REPLAY_CHAPTER_BUDGET) budget=RE_ARENA_REPLAY_CHAPTER_BUDGET;
    }
    re_arena_init(&work,chapter_block_size(opts),budget,recovery?RE_ARENA_REPLAY_RESERVE:RE_ARENA_READER_RESERVE);
    work.bank=opts->geometry.replay_bank;
    re_dom_t *dom=re_dom_create(&work);
    mogo_result_t err=dom?populate(ctx,dom):MOGO_ERR_NO_MEM;
    if(err==MOGO_OK)err=re_dom_is_slice(dom)?MOGO_ERR_INVALID_ARG:re_dom_seal(dom);
    if(err==MOGO_OK){
        const re_html_slice_t meta={.dom=dom,.count=1};
        return finish(chapter,&work,NULL,fragment,&meta,NULL,NULL,opts,NULL,NULL);
    }
    re_arena_reset(&work);
    return err;
}
mogo_result_t re_chapter_load(re_chapter_t *chapter,const re_doc_t *doc,uint16_t fragment,uint32_t slice,
                          const re_chapter_options_t *opts){
    return load(chapter,doc,fragment,slice,opts,NULL,NULL,NULL);
}
mogo_result_t re_chapter_load_position(re_chapter_t *chapter,const re_doc_t *doc,const re_xpointer_t *target,
                                   const re_chapter_options_t *opts,uint32_t *page){
    if(!re_xpointer_valid(target)||!page)return MOGO_ERR_INVALID_ARG;
    return load(chapter,doc,target->fragment,0,opts,target,page,NULL);
}
mogo_result_t re_chapter_load_chosen(re_chapter_t *chapter,const re_doc_t *doc,uint16_t fragment,
    const re_chapter_options_t *opts,const re_chapter_slice_choice_t *choice){
    if(!choice||!choice->choose)return MOGO_ERR_INVALID_ARG;
    return load(chapter,doc,fragment,0,opts,NULL,NULL,choice);
}
uint32_t re_chapter_slice(const re_chapter_t *c){return c&&c->data?c->data->slice:0;}
uint32_t re_chapter_slice_count(const re_chapter_t *c){return c&&c->data?c->data->slice_count:0;}
bool re_chapter_slice_bytes(const re_chapter_t *c,uint32_t *begin,uint32_t *end){
    if(!c||!c->data||!begin||!end||!re_dom_is_slice(c->data->dom))return false;
    *begin=c->data->source_begin;*end=c->data->source_end;
    return true;
}
void re_chapter_reset(re_chapter_t *c){if(c){c->data=NULL;re_arena_reset(&c->storage);}}
const re_dom_t *re_chapter_dom(const re_chapter_t *c){return c&&c->data?c->data->dom:NULL;}
const re_css_styles_t *re_chapter_styles(const re_chapter_t *c){return c&&c->data?c->data->styles:NULL;}
uint32_t re_chapter_page_count(const re_chapter_t *c){return c&&c->data?c->data->count:0;}
const re_page_t *re_chapter_page(const re_chapter_t *c,uint32_t page){return page<re_chapter_page_count(c)?slot(c->data,page)->page:NULL;}
uint32_t re_chapter_page_origin(const re_chapter_t *c,uint32_t page,uint32_t *offset) {
    if (page>=re_chapter_page_count(c)) return 0;
    const slot_t *start=slot(c->data,page);
    const uint32_t node=start->origin&ORIGIN_NODE_MASK;
    if (node) *offset=local_offset(start);
    return node;
}
uint32_t re_chapter_page_byte(const re_chapter_t *c,uint32_t page) {
    if (page>=re_chapter_page_count(c)) return RE_DOM_NO_OFFSET;
    const slot_t *entry=slot(c->data,page);
    return entry->origin<ORIGIN_EXTENDED?entry->value:RE_DOM_NO_OFFSET;
}
bool re_chapter_set_page_byte(re_chapter_t *c,uint32_t page,uint32_t byte) {
    if (page>=re_chapter_page_count(c)) return false;
    slot_t *entry=slot(c->data,page);
    if (entry->origin>=ORIGIN_EXTENDED) return false;
    entry->value=byte;
    return true;
}
bool re_chapter_page_start(const re_chapter_t *c,uint32_t page,re_xpointer_t *position) {
    uint32_t offset;
    const uint32_t node=re_chapter_page_origin(c,page,&offset);
    return node && re_xpointer_make(c->data->dom,c->data->fragment,node,offset,position);
}
typedef struct {
    re_chapter_view_t next;
    const re_chapter_data_t *data;
    const re_chapter_options_t *opts;
    uint32_t wanted;
} materialize_t;
static bool matches_start(const re_chapter_data_t *data,uint32_t page,const re_page_t *source) {
    const slot_t *expected=slot(data,page);
    uint32_t offset=0;
    return re_page_start_node(source,&offset)==(expected->origin&ORIGIN_NODE_MASK) && offset==local_offset(expected);
}

typedef struct {
    const re_chapter_data_t *data;
    re_layout_page_fn visit;
    void *ctx;
    uint32_t count;
} index_replay_t;
static mogo_result_t replay_index_page(void *ctx,uint32_t page,const re_page_t *source) {
    index_replay_t *r=ctx;
    if (page>=r->data->count || !matches_start(r->data,page,source)) return MOGO_ERR_INVALID_STATE;
    r->count=page+1;
    return r->visit(r->ctx,page,source);
}
mogo_result_t re_chapter_replay_index(const re_chapter_t *chapter,const re_layout_metrics_t *metrics,
                                  re_layout_page_fn visit,void *ctx) {
    if (!re_chapter_page_count(chapter) || !metrics || !visit) return MOGO_ERR_INVALID_ARG;
    if (re_chapter_pending(chapter)) return MOGO_ERR_NOT_FINISHED;
    index_replay_t r={.data=chapter->data,.visit=visit,.ctx=ctx};
    mogo_result_t err=paginate(r.data,metrics,replay_index_page,&r);
    return err==MOGO_OK && r.count!=r.data->count?MOGO_ERR_INVALID_STATE:err;
}

static mogo_result_t materialize_page(void *ctx,uint32_t page,const re_page_t *source) {
    materialize_t *m=ctx;
    if (m->opts->cancelled && m->opts->cancelled(m->opts->cancel_ctx)) return MOGO_ERR_NOT_FINISHED;
    if (page!=m->wanted) return MOGO_OK;
    if (!matches_start(m->data,page,source)) return MOGO_ERR_INVALID_STATE;
    const mogo_result_t err=re_page_clone(&m->next.storage,source,&m->next.page);
    // 找到目标即可退出；仅真的复制成功时把该退出和取消区分开。
    // Stop after the target; distinguish intentional termination from cancellation by a successful clone.
    return err==MOGO_OK?MOGO_ERR_NOT_FINISHED:err;
}
mogo_result_t re_chapter_materialize(const re_chapter_t *c,uint32_t page,const re_chapter_options_t *opts,
                               re_chapter_view_t *view) {
    if (page>=re_chapter_page_count(c) || !opts || !view) return MOGO_ERR_INVALID_ARG;
    if (opts->cancelled && opts->cancelled(opts->cancel_ctx)) return MOGO_ERR_NOT_FINISHED;
    materialize_t m={.data=c->data,.opts=opts,.wanted=page};
    const bool recovery=c->data->geometry.bounded_recovery;
    size_t budget=work_budget(opts);
    if (recovery && budget>RE_ARENA_REPLAY_PAGE_BUDGET) budget=RE_ARENA_REPLAY_PAGE_BUDGET;
    re_arena_init(&m.next.storage,RE_ARENA_BLOCK_SMALL,budget,recovery?RE_ARENA_REPLAY_RESERVE:RE_ARENA_READER_RESERVE);
    m.next.storage.bank=c->data->geometry.replay_bank;
    const re_chapter_data_t *d=c->data;
    re_layout_flow_t flow={0};
    if (d->progress) flow.start=d->progress->marks[page/MARK_STEP];
    const mogo_result_t err=flow.start.child ?
        paginate_flow(d,&opts->metrics,materialize_page,&m,&flow):
        paginate(d,&opts->metrics,materialize_page,&m);
    if (err==MOGO_ERR_NOT_FINISHED && m.next.page) {
        re_arena_reset(&view->storage);
        *view=m.next;
        return MOGO_OK;
    }
    re_arena_reset(&m.next.storage);
    return err==MOGO_OK?MOGO_ERR_NOT_FOUND:err;
}
bool re_chapter_locate(const re_chapter_t *c,const re_xpointer_t *xp,uint32_t *page){
    uint32_t n=re_chapter_page_count(c);
    if(!n||!xp||!page)return false;
    const re_chapter_data_t *d=c->data;
    re_xp_target_t t=re_xpointer_resolve(d->dom,d->fragment,xp);
    if(t.match==RE_XP_MISSING)return false;
    uint32_t best=0,last_node=0,last_at=0;
    for(uint32_t i=0;i<n;++i){
        const slot_t *s=slot(d,i);
        const uint32_t node=s->origin&ORIGIN_NODE_MASK, offset=local_offset(s);
        if(!node||node>t.node||(node==t.node&&offset>t.offset))continue;
        if(node>last_node||(node==last_node&&offset>=last_at)){best=i;last_node=node;last_at=offset;}
    }
    if (re_chapter_pending(c) && best+1==n) return false;
    *page=best;
    return true;
}
