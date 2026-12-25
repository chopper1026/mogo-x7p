/*
 * SPDX-FileCopyrightText: 2026 chopper1026
 * SPDX-License-Identifier: GPL-3.0-only
 * 中文：按页存储可重放指令与触控热区；不执行字体或图像 I/O。
 * English: Store replayable commands and touch targets per page; performs no font or image I/O.
 */
#include "re_paint.h"
#include <limits.h>
#include <string.h>

#define CMD_CHUNK 48u
#define HIT_CHUNK 24u
struct re_paint_cmd_block {
    re_paint_cmd_block_t *next;
    uint16_t used, packed_bytes;
    // 可写段直接存指令，封页后也可存位图与混合记录。/ Mutable blocks hold commands, sealed blocks may hold a bitmap and mixed records.
    _Alignas(re_paint_cmd_t) uint8_t data[];
};
typedef struct { re_rect_t visual; uint32_t node; bool icon; } hit_t;
typedef struct hit_block { struct hit_block *next; uint32_t used; hit_t hit[]; } hit_block_t;
struct re_page {
    re_arena_t *arena;
    const re_dom_t *dom;
    const re_css_styles_t *styles;
    re_paint_cmd_block_t *first, *last;
    hit_block_t *hits, *hits_last;
    uint32_t commands, hit_count, start_node, start_offset;
    uint16_t fragment, width, height;
    bool has_images;
};
_Static_assert(sizeof(re_paint_cmd_t) == 28, "bounded page command record");
static int max(int a, int b) { return a > b ? a : b; }
static int min(int a, int b) { return a < b ? a : b; }
re_page_t *re_page_create(re_arena_t *a, const re_dom_t *d, const re_css_styles_t *s,
                           uint16_t frag, uint16_t width, uint16_t height) {
    if (!a || !d || !width || !height || width > RE_PAINT_EDGE_MAX || height > RE_PAINT_EDGE_MAX) return NULL;
    re_page_t *p = re_arena_calloc(a, 1, sizeof(*p));
    if (p) *p = (re_page_t){.arena = a, .dom = d, .styles = s, .fragment = frag, .width = width, .height = height};
    return p;
}
static bool starts(unsigned kind) {
    return kind == RE_PAINT_TEXT_RUN || kind == RE_PAINT_INLINE_IMG || kind == RE_PAINT_BLOCK_IMG;
}
mogo_result_t re_page_append_placeholder(re_page_t *p, const re_paint_cmd_t *c, re_rect_t **box) {
    if (!p || !p->arena || !c || c->kind > RE_PAINT_READING_GUIDE || c->gray > 15 || c->box.w < 0 || c->box.h < 0)
        return MOGO_ERR_INVALID_ARG;
    if (c->kind==RE_PAINT_READING_GUIDE && (c->offset>c->length || c->length>RE_PAINT_EDGE_MAX)) return MOGO_ERR_INVALID_ARG;
    const re_node_t *n = re_dom_node(p->dom, c->node);
    if (!n || (starts(c->kind) && !c->node)) return MOGO_ERR_INVALID_ARG;
    if (c->kind == RE_PAINT_TEXT_RUN || c->kind == RE_PAINT_RUBY) {
        if (n->tag != RE_TAG_TEXT || c->offset > n->text_len || c->length > n->text_len - c->offset) return MOGO_ERR_INVALID_ARG;
        const char *text = re_dom_text(p->dom, c->node);
        const uint32_t end=c->offset+c->length;
        if ((c->offset<n->text_len && ((uint8_t)text[c->offset]&0xc0u)==0x80u) ||
            (end<n->text_len && ((uint8_t)text[end]&0xc0u)==0x80u)) return MOGO_ERR_INVALID_ARG;
    }
    if (p->commands == RE_PAINT_COMMAND_LIMIT) return MOGO_ERR_INVALID_SIZE;
    if (!p->last || p->last->used == CMD_CHUNK) {
        re_paint_cmd_block_t *b = re_arena_alloc(p->arena, offsetof(re_paint_cmd_block_t,data)+CMD_CHUNK*sizeof(re_paint_cmd_t));
        if (!b) return MOGO_ERR_NO_MEM;
        b->next = NULL; b->used = b->packed_bytes = 0;
        if (p->last) p->last->next = b;
        else p->first = b;
        p->last = b;
    }
    re_paint_cmd_t *records=(re_paint_cmd_t *)p->last->data;
    re_paint_cmd_t *record=&records[p->last->used++];
    *record = *c;
    if (box) *box = &record->box;
    ++p->commands;
    if (c->kind == RE_PAINT_INLINE_IMG || c->kind == RE_PAINT_BLOCK_IMG) p->has_images = true;
    if (!p->start_node && (starts(c->kind) || (c->kind==RE_PAINT_LIST_MARKER && (c->flags&RE_PAINT_NOTE_FALLBACK)))) { p->start_node = c->node; p->start_offset = c->offset; }
    return MOGO_OK;
}
mogo_result_t re_page_append(re_page_t *p, const re_paint_cmd_t *c) { return re_page_append_placeholder(p, c, NULL); }
static re_rect_t clipped(const re_page_t *p, re_rect_t a) {
    int l = max(0, a.x), t = max(0, a.y), r = min(p->width, a.x + a.w), b = min(p->height, a.y + a.h);
    return r <= l || b <= t ? (re_rect_t){0} : (re_rect_t){(int16_t)l, (int16_t)t, (int16_t)(r-l), (int16_t)(b-t)};
}
mogo_result_t re_page_add_hit(re_page_t *p, uint32_t link, re_rect_t box, bool icon) {
    if (!p || !p->arena) return MOGO_ERR_INVALID_ARG;
    const re_node_t *n = re_dom_node(p->dom, link);
    if (!n || n->tag != RE_TAG_A || (!re_dom_attr(p->dom,link,"href") && !re_dom_attr(p->dom,link,"filepos"))) return MOGO_ERR_INVALID_ARG;
    box = clipped(p, box);
    if (!box.w || !box.h) return MOGO_OK;
    if (p->hits_last && p->hits_last->used) {
        hit_t *last = &p->hits_last->hit[p->hits_last->used - 1u];
        if (last->node == link && last->visual.y == box.y && last->visual.h == box.h &&
            box.x >= last->visual.x && box.x <= last->visual.x + last->visual.w + 2) {
            last->visual.w = (int16_t)(max(last->visual.x + last->visual.w, box.x + box.w) - last->visual.x);
            last->icon |= icon;
            return MOGO_OK;
        }
    }
    if (p->hit_count == RE_PAINT_HIT_LIMIT) return MOGO_ERR_INVALID_SIZE;
    if (!p->hits_last || p->hits_last->used == HIT_CHUNK) {
        hit_block_t *b = re_arena_alloc(p->arena, offsetof(hit_block_t,hit)+HIT_CHUNK*sizeof(b->hit[0]));
        if (!b) return MOGO_ERR_NO_MEM;
        b->next = NULL; b->used = 0;
        if (p->hits_last) p->hits_last->next = b;
        else p->hits = b;
        p->hits_last = b;
    }
    p->hits_last->hit[p->hits_last->used++] = (hit_t){.visual = box, .node = link, .icon = icon};
    ++p->hit_count;
    return MOGO_OK;
}
void re_page_seal(re_page_t *p) { if (p) p->arena = NULL; }

// 两端对齐的正文常按单字封页。仅在驻留时缩窄可无损表示的字段，布局占位符仍可原地调整。
// Justification often emits one command per glyph. Narrow only lossless retained copies, never mutable placeholders.
typedef struct {
    int16_t x, y;
    uint16_t node, offset;
    uint8_t w, h, length, ascent, aux, flags, gray, pattern;
} compact_text_t;
// 位图按整字对齐，避免混合段中的完整指令从半字地址复制。/ Pad the bitmap to keep full commands word-aligned.
enum { MASK_BYTES = ((CMD_CHUNK+31)/32)*4 };
_Static_assert(sizeof(compact_text_t)==16 && CMD_CHUNK*sizeof(re_paint_cmd_t)<=UINT16_MAX,"packed command bounds");

static bool fits_text(const re_paint_cmd_t *c) {
    return c->kind==RE_PAINT_TEXT_RUN && c->node<=UINT16_MAX && c->offset<=UINT16_MAX &&
        c->length<=UINT8_MAX && c->aux<=UINT8_MAX && c->box.w<=UINT8_MAX && c->box.h<=UINT8_MAX &&
        ((c->flags&RE_PAINT_VERTICAL)?c->baseline==0:(unsigned)(c->baseline-c->box.y)<=UINT8_MAX);
}

static re_paint_cmd_block_t *clone_commands(re_arena_t *arena,const re_paint_cmd_block_t *src) {
    // 每段前置位图，超范围文字、图片和装饰按原样混存。已压紧的副本可直接再次复制。
    // A block bitmap lets wide text, images and decorations stay verbatim. Already packed clones copy directly.
    const re_paint_cmd_t *commands=(const re_paint_cmd_t *)src->data;
    uint8_t mask[MASK_BYTES]={0};
    size_t compact=0;
    if (!src->packed_bytes) for (unsigned i=0;i<src->used;++i) {
        if (!fits_text(&commands[i])) continue;
        mask[i/8]|=1u<<(i%8);
        ++compact;
    }
    size_t bytes=src->packed_bytes?src->packed_bytes:src->used*sizeof(re_paint_cmd_t);
    if (compact) bytes=MASK_BYTES+compact*sizeof(compact_text_t)+(src->used-compact)*sizeof(re_paint_cmd_t);
    re_paint_cmd_block_t *dst=re_arena_alloc(arena,offsetof(re_paint_cmd_block_t,data)+bytes);
    if (!dst) return NULL;
    dst->next=NULL;
    dst->used=src->used;
    dst->packed_bytes=compact?(uint16_t)bytes:src->packed_bytes;
    if (!compact) {
        memcpy(dst->data,src->data,bytes);
        return dst;
    }
    uint8_t *out=dst->data;
    memcpy(out,mask,MASK_BYTES);
    out+=MASK_BYTES;
    for (unsigned i=0;i<src->used;++i) {
        const re_paint_cmd_t *c=&commands[i];
        if (mask[i/8]&(1u<<(i%8))) {
            const compact_text_t t={.x=c->box.x,.y=c->box.y,.node=c->node,.offset=c->offset,
                .w=c->box.w,.h=c->box.h,.length=c->length,.ascent=(c->flags&RE_PAINT_VERTICAL)?0:c->baseline-c->box.y,
                .aux=c->aux,.flags=c->flags,.gray=c->gray,.pattern=c->pattern};
            memcpy(out,&t,sizeof(t));
            out+=sizeof(t);
        } else {
            memcpy(out,c,sizeof(*c));
            out+=sizeof(*c);
        }
    }
    return dst;
}

mogo_result_t re_page_clone(re_arena_t *arena, const re_page_t *source, const re_page_t **out) {
    if (!arena || !source || source->arena || !out) return MOGO_ERR_INVALID_ARG;
    re_arena_mark_t mark = re_arena_mark(arena);
    re_page_t *page = re_arena_alloc(arena, sizeof(*page));
    if (!page) return MOGO_ERR_NO_MEM;
    *page = *source;
    page->first = page->last = NULL; page->hits = page->hits_last = NULL;
    // 封页副本无需可写尾部的空槽；按已用容量驻留，不改变分块重放。
    // Sealed copies need no append slack; retain only used entries without changing chunked replay.
    for (const re_paint_cmd_block_t *at = source->first; at; at = at->next) {
        re_paint_cmd_block_t *copy=clone_commands(arena,at);
        if (!copy) goto nomem;
        if (page->last) page->last->next = copy;
        else page->first = copy;
        page->last = copy;
    }
    for (const hit_block_t *at = source->hits; at; at = at->next) {
        const size_t bytes=at->used*sizeof(at->hit[0]);
        hit_block_t *copy = re_arena_alloc(arena, offsetof(hit_block_t,hit)+bytes);
        if (!copy) goto nomem;
        copy->next = NULL; copy->used = at->used;
        memcpy(copy->hit,at->hit,bytes);
        if (page->hits_last) page->hits_last->next = copy;
        else page->hits = copy;
        page->hits_last = copy;
    }
    *out = page;
    return MOGO_OK;
nomem:
    re_arena_rewind(arena,mark);
    return MOGO_ERR_NO_MEM;
}
const re_dom_t *re_page_dom(const re_page_t *p) { return p ? p->dom : NULL; }
const re_css_styles_t *re_page_styles(const re_page_t *p) { return p ? p->styles : NULL; }
bool re_page_has_images(const re_page_t *page) { return page && page->has_images; }
uint32_t re_page_command_count(const re_page_t *p) { return p ? p->commands : 0; }
uint32_t re_page_hit_count(const re_page_t *p) { return p ? p->hit_count : 0; }
static bool includes(re_rect_t a, int x, int y) { return x >= a.x && x < a.x+a.w && y >= a.y && y < a.y+a.h; }
uint32_t re_page_hit(const re_page_t *p, int x, int y) {
    if (!p || x < -(int)RE_PAINT_EDGE_MAX || y < -(int)RE_PAINT_EDGE_MAX ||
        x > (int)p->width + (int)RE_PAINT_EDGE_MAX || y > (int)p->height + (int)RE_PAINT_EDGE_MAX) return 0;
    uint32_t found = 0; int best = INT_MAX;
    for (const hit_block_t *b = p->hits; b; b = b->next) for (unsigned i = 0; i < b->used; ++i) {
        const hit_t *h = &b->hit[i];
        re_rect_t v = h->visual;
        if (includes(v, x, y)) return h->node;
        if (!h->icon) continue;
        // 脚注和行内小图标按中心对称扩充热区，并保证四边最小留白，避免边缘角标点偏翻页。
        // Expand note markers and small icons symmetrically with minimum edge padding so corner taps still land.
        int w = max(v.w + 2 * RE_PAINT_TOUCH_PAD, RE_PAINT_MIN_TOUCH);
        int height = max(v.h + 2 * RE_PAINT_TOUCH_PAD, RE_PAINT_MIN_TOUCH);
        int l = v.x - (w - v.w) / 2;
        int t = v.y - (height - v.h) / 2;
        if (x < l || x >= l + w || y < t || y >= t + height) continue;
        int dx = max(v.x - x, max(0, x - v.x - v.w + 1)), dy = max(v.y - y, max(0, y - v.y - v.h + 1));
        int nearest = dx * dx + dy * dy;
        if (nearest < best) { best = nearest; found = h->node; }
    }
    return found;
}
uint32_t re_page_start_node(const re_page_t *p,uint32_t *offset) {
    if (!p || !p->start_node) return 0;
    if (offset) *offset=p->start_offset;
    return p->start_node;
}
bool re_page_start(const re_page_t *p, re_xpointer_t *out) {
    return p && p->start_node && re_xpointer_make(p->dom, p->fragment, p->start_node, p->start_offset, out);
}
void re_paint_begin(const re_page_t *p, re_paint_cursor_t *c) {
    if (c) *c = (re_paint_cursor_t){.page = p, .block = p ? p->first : NULL};
}
mogo_result_t re_paint_replay(re_paint_cursor_t *c, uint32_t budget, re_paint_emit_fn fn, void *ctx, bool *done) {
    if (!c || !fn || !done || !c->page || c->page->arena) return MOGO_ERR_INVALID_ARG;
    *done = false;
    const re_paint_cmd_block_t *b = c->block;
    for (; b && budget; --budget) {
        if (c->index >= b->used) return MOGO_ERR_INVALID_ARG;
        re_paint_cmd_t decoded;
        size_t bytes=0;
        if (b->packed_bytes) {
            const uint8_t *mask=b->data;
            const bool compact=mask[c->index/8]&(1u<<(c->index%8));
            bytes=compact?sizeof(compact_text_t):sizeof(decoded);
            if (MASK_BYTES+c->offset+bytes>b->packed_bytes) return MOGO_ERR_INVALID_ARG;
            const uint8_t *at=mask+MASK_BYTES+c->offset;
            if (compact) {
                compact_text_t t;
                memcpy(&t,at,sizeof(t));
                decoded=(re_paint_cmd_t){.kind=RE_PAINT_TEXT_RUN,.node=t.node,.offset=t.offset,.length=t.length,
                    .box={t.x,t.y,t.w,t.h},.baseline=(t.flags&RE_PAINT_VERTICAL)?0:t.y+t.ascent,
                    .aux=t.aux,.flags=t.flags,.gray=t.gray,.pattern=t.pattern};
            } else memcpy(&decoded,at,sizeof(decoded));
        }
        const re_paint_cmd_t *raw=(const re_paint_cmd_t *)b->data;
        mogo_result_t err=fn(ctx,c->page,b->packed_bytes?&decoded:&raw[c->index]);
        if (err != MOGO_OK) return err;
        c->offset+=bytes;
        if (++c->index == b->used) { b = c->block = b->next; c->index = c->offset = 0; }
    }
    *done = b == NULL;
    return MOGO_OK;
}
