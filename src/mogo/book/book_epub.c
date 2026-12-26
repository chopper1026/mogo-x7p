/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 中文：有界 EPUB 元数据解析；ZIP 和正文解析由独立后端负责。
 * English: Bounded EPUB metadata parsing; separate backends own ZIP and body conversion.
 * X7pro uses the E4P XML and authored TOC parsers, with independent
 * spine lookup and offsets in the existing reader's visible UTF-8 text.
 */
#include "../book_trace.h"
#include "book_epub.h"
#include "book_art.h"
#include "cover/thumbnail.h"
#include <strings.h>
#include "mogo_memory.h"
#include "re_legacy_text.h"
#include "re_utf8_scalar.h"
#include "re_toc.h"
#include "re_zip.h"
#include <string.h>
// Long novels have one manifest and navigation record per chapter.
// Match E4P's flat entry budget only for OPF and NAV/NCX.
#define EPUB_INDEX_LIMIT (4u*1024u*1024u)
#define EPUB_WRAPPER_LIMIT (256u*1024u)
#define EPUB_MANIFEST_MAX 8192
#define EPUB_CHAPTER_MAX 8192
#define EPUB_NAV_MAX RE_TOC_MAX_ENTRIES
#define EPUB_XML_DEPTH 64
#define EPUB_PATH_CAP RE_ZIP_PATH_CAP
#define EPUB_ID_CAP 128
#define EPUB_TITLE_CAP 160
typedef struct text_block {
    struct text_block* next;
    size_t used, cap;
    char data[];
} text_block_t;


typedef struct {
    int zip_index;
    uint64_t start;
    const char *title;
} chapter_t;
typedef struct {
    uint16_t chapter;
    uint8_t level; ///< 层级，自零起 / Zero-based depth
    uint8_t valid; ///< 解析候选位是否有效 / Validity of candidate while parsing
    uint32_t source_offset; ///< Visible UTF-8 position, UINT32_MAX until resolved
    const char* title;
    const char* anchor;
} nav_entry_t;

struct book_epub {
    re_zip_archive_t *zip;
    size_t count, navigation_capacity, authored_count;
    chapter_t *chapters;
    nav_entry_t *navigation;
    text_block_t *text_blocks, *text_last;
    uint16_t *anchor_heads, *anchor_next;
    size_t mask;
    uint32_t fingerprint;
    uint64_t total;
};
typedef struct { char id[EPUB_ID_CAP]; int zip_index; } item_t;
typedef struct { const char *p; size_t n; } span_t;
typedef enum { XML_OPEN, XML_CLOSE, XML_TEXT } xml_kind_t;
typedef struct {
    xml_kind_t kind; ///< token 类型 / Token kind
    span_t name, attrs, text; ///< 输入借用片段 / Borrowed input spans
    size_t depth; ///< 当前元素深度 / Current element depth
    bool empty, cdata; ///< 自闭合及原文段 / Self-closing and literal text
} token_t;
typedef struct {
    const char *p, *end; ///< 输入范围 / Input bounds
    span_t stack[EPUB_XML_DEPTH]; ///< 嵌套名称 / Nested names
    size_t depth; ///< 当前嵌套 / Current nesting
    size_t roots; ///< 根节点数 / Root element count
    bool failed;
} xml_t;
#define TEXT_BLOCK_MIN 4096u

static const char* text_blocks_intern(text_block_t** head, text_block_t** last,
                                      const char* text, size_t len) {
    if (text == NULL) return NULL;
    text_block_t* blk = *last;
    if (blk == NULL || blk->cap - blk->used < len + 1) {
        size_t cap = len + 1 > TEXT_BLOCK_MIN ? len + 1 : TEXT_BLOCK_MIN;
        text_block_t* next = mogo_alloc(sizeof(*next) + cap);
        if (next == NULL) return NULL;
        next->next = NULL;
        next->used = 0;
        next->cap = cap;
        if (blk != NULL) blk->next = next;
        else *head = next;
        *last = next;
        blk = next;
    }
    char* at = blk->data + blk->used;
    memcpy(at, text, len);
    at[len] = 0;
    blk->used += len + 1;
    return at;
}

static void text_blocks_free(text_block_t** head, text_block_t** last) {
    text_block_t* blk = *head;
    while (blk != NULL) {
        text_block_t* next = blk->next;
        mogo_free(blk);
        blk = next;
    }
    *head = NULL;
    *last = NULL;
}
static bool nav_reserve(book_epub_t *book, size_t needed) {
    if (needed <= book->navigation_capacity) return true;
    size_t cap = book->navigation_capacity ? book->navigation_capacity * 2 : 16;
    if (cap < needed) cap = needed;
    if (cap > EPUB_NAV_MAX) cap = EPUB_NAV_MAX;
    nav_entry_t *items = mogo_realloc(book->navigation, cap * sizeof(*items));
    if (!items) return false;
    book->navigation = items; book->navigation_capacity = cap;
    return true;
}
static bool equal(span_t s, const char *text) { return s.n == strlen(text) && !memcmp(s.p, text, s.n); }
static bool local_name(span_t s, const char *name) {
    for (size_t i = 0; i < s.n; ++i) if (s.p[i] == ':') { s.n -= i + 1; s.p += i + 1; break; }
    return equal(s, name);
}
static bool begins(const char *p, const char *end, const char *s) {
    size_t n = strlen(s); return (size_t)(end - p) >= n && !memcmp(p, s, n);
}
static const char *find_end(const char *p, const char *end, const char *marker) {
    size_t n = strlen(marker);
    while ((size_t)(end - p) >= n) { if (!memcmp(p, marker, n)) return p; ++p; }
    return NULL;
}
static bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
static bool name_char(char c) { return !space(c) && c != '/' && c != '>' && c != '=' && c != '<' && c != '\'' && c != '"'; }
static bool entity(span_t s, uint32_t *cp) {
    if (equal(s, "amp")) *cp = '&';
    else if (equal(s, "lt")) *cp = '<';
    else if (equal(s, "gt")) *cp = '>';
    else if (equal(s, "quot")) *cp = '"';
    else if (equal(s, "apos")) *cp = '\'';
    else if (equal(s, "nbsp")) *cp = 160;
    else if (s.n > 1 && s.p[0] == '#') {
        size_t i = 1; unsigned base = 10;
        if (s.p[i] == 'x' || s.p[i] == 'X') { base = 16; ++i; }
        if (i == s.n) return false;
        uint32_t value = 0;
        for (; i < s.n; ++i) {
            unsigned digit = re_legacy_hex((unsigned char)s.p[i]); if (digit >= base || value > (0x10ffffu - digit) / base) return false;
            value = value * base + digit;
        }
        if (!value || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return false;
        *cp = value;
    } else return false;
    return true;
}
// 属性必须完整容纳；目录标题可在标量边界截断。/ Attributes must fit fully; navigation labels may truncate at scalar boundaries.
static bool decode(span_t s, char *out, size_t cap, bool label, bool literal) {
    size_t used = strlen(out); bool full = false;
    for (size_t i = 0; i < s.n;) {
        uint32_t cp; size_t n;
        if (!literal && s.p[i] == '&') {
            size_t end = i + 1; while (end < s.n && s.p[end] != ';' && end - i < 20) ++end;
            if (end == s.n || s.p[end] != ';' || !entity((span_t){s.p + i + 1, end - i - 1}, &cp)) return false;
            n = end - i + 1;
        } else { n = re_utf8_read_scalar(s.p + i, s.n - i, &cp); if (!n) return false; }
        i += n;
        if (!cp || (cp < 32 && cp != '\n' && cp != '\r' && cp != '\t')) return false;
        if (label && (cp == 160 || cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r')) {
            if (!used || out[used - 1] == ' ') continue;
            cp = ' ';
        }
        char bytes[4]; size_t bytes_n = re_utf8_encode_scalar(cp, bytes);
        if (full || used + bytes_n >= cap) { if (!label) return false; full = true; continue; }
        memcpy(out + used, bytes, bytes_n); used += bytes_n; out[used] = 0;
    }
    return true;
}
static bool attr_next(span_t attrs, size_t *offset, span_t *name, span_t *value) {
    if (*offset==attrs.n) return false;
    const char *at=attrs.p+*offset;
    re_markup_attr_t attr;
    re_markup_result_t result=re_markup_attr_next(&at,attrs.p+attrs.n,RE_MARKUP_XML,&attr);
    *offset=result==RE_MARKUP_INVALID?SIZE_MAX:(size_t)(at-attrs.p);
    if (result!=RE_MARKUP_ATTR) return false;
    *name=(span_t){attr.name,attr.name_len};
    *value=(span_t){attr.value,attr.value_len};
    return true;
}
static bool attribute_match(token_t t, const char *wanted, char *out, size_t cap, bool local) {
    size_t offset = 0; span_t name, value; bool found = false; out[0] = 0;
    while (attr_next(t.attrs, &offset, &name, &value)) if (local ? local_name(name, wanted) : equal(name, wanted)) {
        if (found || !decode(value, out, cap, false, false)) return false;
        found = true;
    }
    return offset != SIZE_MAX;
}
static bool attribute(token_t t, const char *wanted, char *out, size_t cap) {
    return attribute_match(t, wanted, out, cap, false);
}
static bool xml_next_part(xml_t *xml, token_t *t, bool final) {
    memset(t, 0, sizeof(*t));
    while (xml->p < xml->end && !xml->failed) {
        const char *p = xml->p;
        if (*p != '<') {
            const char *start = p; while (p < xml->end && *p != '<') ++p;
            if (!xml->depth) {
                const char *q = start; while (q < p && space(*q)) ++q;
                if (q != p) break;
            }
            t->kind = XML_TEXT; t->text = (span_t){start, (size_t)(p - start)}; t->depth = xml->depth; xml->p = p; return true;
        }
        if (begins(p,xml->end,"<!--")) {
            const char *end=re_markup_find_end(p+4,xml->end,true);
            if (end==xml->end) break;
            xml->p=end+1;continue;
        }
        if (begins(p,xml->end,"<?")) {
            const char *end=find_end(p+2,xml->end,"?>");
            if (!end) break;
            xml->p=end+2;continue;
        }
        if (begins(p, xml->end, "<![CDATA[")) {
            if (!xml->depth) break;
            const char *end = find_end(p + 9, xml->end, "]]>"); if (!end) break;
            t->kind = XML_TEXT; t->cdata = true; t->text = (span_t){p + 9, (size_t)(end - p - 9)}; t->depth = xml->depth; xml->p = end + 3; return true;
        }
        if (begins(p, xml->end, "<!DOCTYPE")) {
            // 跳过声明但从不读取外部 DTD；内部实体也不展开。/ Skip declarations without loading external DTDs or expanding internal entities.
            int brackets = 0; char quote = 0; p += 9;
            while (p < xml->end) {
                char c = *p++;
                if (quote) { if (c == quote) quote = 0; continue; }
                if (c == '\'' || c == '"') quote = c;
                else if (c == '[') ++brackets;
                else if (c == ']') { if (!brackets) break; --brackets; }
                else if (c == '>' && !brackets) { xml->p = p; break; }
            }
            if (xml->p != p || quote || brackets) break;
            continue;
        }
        ++p; bool closing = p < xml->end && *p == '/'; if (closing) ++p;
        const char *name = p; while (p < xml->end && name_char(*p)) ++p;
        if (p == name) break;
        t->name = (span_t){name, (size_t)(p - name)};
        const char *attrs=p;
        p=re_markup_find_end(p,xml->end,false);
        if (p==xml->end) break;
        const char *end = p; while (end > attrs && space(end[-1])) --end;
        if (end > attrs && end[-1] == '/') { t->empty = true; --end; }
        t->attrs = (span_t){attrs, (size_t)(end - attrs)};
        {
            size_t at = 0; span_t an, av; while (attr_next(t->attrs, &at, &an, &av)) {}
            if (at == SIZE_MAX) break;
        }
        if (closing) {
            if (t->empty || t->attrs.n || (!xml->depth)) break;
            t->kind = XML_CLOSE; t->depth = xml->depth;
            if (xml->depth) {
                span_t top = xml->stack[xml->depth - 1];
                if (top.n != t->name.n || memcmp(top.p, t->name.p, top.n)) break;
                --xml->depth;
            }
        } else {
            if (xml->depth == EPUB_XML_DEPTH) break;
            if (!xml->depth && ++xml->roots!=1) break;
            t->kind = XML_OPEN; t->depth = xml->depth + 1;
            if (!t->empty) xml->stack[xml->depth++] = t->name;
        }
        xml->p = p + 1; return true;
    }
    if (final && (xml->p != xml->end || (xml->depth) ||
        (xml->roots!=1))) xml->failed = true;
    return false;
}
static bool xml_next(xml_t *xml, token_t *t) { return xml_next_part(xml,t,true); }
static void xml_reader(xml_t *xml, const char *text, size_t n) {
    memset(xml, 0, sizeof(*xml)); xml->p = text; xml->end = text + n;
    if (memchr(text, 0, n)) xml->failed = true;
    if (n >= 3 && !memcmp(text, "\xef\xbb\xbf", 3)) xml->p += 3;
}

/* ---- ZIP 路径及内容 / ZIP paths and content ---- */

static bool resolve_path(const char *base, const char *href, char out[EPUB_PATH_CAP]) {
    return re_zip_path_resolve(base, href, out);
}
static bool word(const char *list, const char *needle) {
    size_t n = strlen(needle);
    while (*list) {
        while (space(*list)) ++list;
        const char *start = list; while (*list && !space(*list)) ++list;
        if ((size_t)(list - start) == n && !memcmp(start, needle, n)) return true;
    }
    return false;
}
static uint32_t item_hash(const char *id) {
    uint32_t hash = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)id; *p; ++p)
        hash = (hash ^ *p) * 16777619u;
    return hash;
}
static int item_find(const item_t *items, const uint16_t *slots, size_t mask, const char *id) {
    size_t slot = item_hash(id) & mask;
    while (slots[slot]) {
        int index = slots[slot] - 1;
        if (!strcmp(items[index].id, id)) return index;
        slot = (slot + 1) & mask;
    }
    return -1;
}
static size_t package_child_count(re_zip_archive_t *z,const char *text, size_t len,
                                  const char *section, const char *child) {
    xml_t xml; token_t t; size_t depth = 0, count = 0, polls = 0;
    xml_reader(&xml, text, len);
    while (xml_next(&xml, &t)) {
        if (!(++polls%128) && re_zip_interrupted(z)) return 0;
        if (t.kind == XML_OPEN && local_name(t.name, section)) depth = t.depth;
        if (t.kind == XML_CLOSE && t.depth == depth) depth = 0;
        if (t.kind == XML_OPEN && depth && t.depth == depth + 1 && local_name(t.name, child)) ++count;
    }
    return xml.failed ? 0 : count;
}
typedef enum { TOC_NAV, TOC_NCX, TOC_HTML, TOC_NAV_UNMARKED } toc_format_t;

typedef struct {
    size_t depth, label_depth, slot;
    bool label_seen, descendant;
    char href[EPUB_PATH_CAP];
    char title[EPUB_TITLE_CAP];
} nav_node_t;

typedef struct {
    text_block_t *head, *tail;
    size_t slots, targets;
    int16_t *chapter_by_zip;
} nav_builder_t;

static bool nav_is_toc(token_t t) {
    char value[128];
    if (attribute_match(t, "type", value, sizeof(value), true) && word(value, "toc")) return true;
    return attribute(t, "role", value, sizeof(value)) && word(value, "doc-toc");
}

static bool nav_unmarked(token_t t) {
    char value[128];
    return attribute_match(t, "type", value, sizeof(value), true) && !value[0] &&
           attribute(t, "role", value, sizeof(value)) && !value[0];
}

static mogo_result_t nav_add(book_epub_t *book, nav_builder_t *draft, nav_node_t *node,
                         size_t depth, size_t level) {
    if (draft->slots == EPUB_NAV_MAX) return MOGO_ERR_INVALID_SIZE;
    if (!nav_reserve(book, draft->slots + 1)) return MOGO_ERR_NO_MEM;
    *node = (nav_node_t){ .depth = depth, .slot = draft->slots++ };
    // 解析期保留真实深度，压缩无效父节点之后才限定为六层。/ Retain the raw depth until invalid parents are removed, then cap it to six levels.
    book->navigation[node->slot] = (nav_entry_t){ .chapter = UINT16_MAX,
        .source_offset = UINT32_MAX, .level = (uint8_t)level };
    return MOGO_OK;
}

static mogo_result_t nav_finish(book_epub_t *book, nav_builder_t *draft, const char *path,
                            nav_node_t *node, bool *has_target) {
    size_t n = strlen(node->title);
    while (n && node->title[n - 1] == ' ') node->title[--n] = 0;
    *has_target = node->descendant;
    if (!n) return MOGO_OK;
    int chapter = -1;
    char fragment[EPUB_ID_CAP] = "";
    if (node->href[0]) {
        char resolved[EPUB_PATH_CAP];
        if (!resolve_path(path, node->href, resolved)) return MOGO_OK;
        int index = re_zip_find_compat(book->zip, resolved);
        if (index < 0 || (chapter = draft->chapter_by_zip[index]) < 0) return MOGO_OK;
        const char *hash = strchr(node->href, '#');
        if (hash && !re_legacy_fragment_id(hash+1,fragment,sizeof(fragment),false)) return MOGO_OK;
    } else if (!node->descendant) return MOGO_OK;
    nav_entry_t *entry = &book->navigation[node->slot];
    entry->title = text_blocks_intern(&draft->head, &draft->tail, node->title, n);
    entry->anchor = fragment[0] ? text_blocks_intern(&draft->head, &draft->tail, fragment, strlen(fragment)) : "";
    if (!entry->title || !entry->anchor) return MOGO_ERR_NO_MEM;
    entry->valid = 1;
    if (!fragment[0]) entry->source_offset=0;
    if (chapter >= 0) {
        entry->chapter = (uint16_t)chapter;
        ++draft->targets;
        *has_target = true;
    }
    return MOGO_OK;
}

static void nav_commit(book_epub_t *book, nav_builder_t *draft) {
    uint8_t effective[EPUB_XML_DEPTH + 1] = {0};
    size_t write = 0;
    for (size_t i = 0; i < draft->slots; ++i) {
        nav_entry_t entry = book->navigation[i];
        size_t raw = entry.level;
        uint8_t shown = effective[raw];
        effective[raw + 1] = shown + entry.valid;
        if (!entry.valid) continue;
        entry.level = re_toc_bound_level(shown);
        // 第六层的纯分组无法再显示子级，不保留不可点击的空节点；其可跳项仍保留。
        // A sixth-level pure group cannot display children; omit that inert row, retaining its destinations.
        if (entry.chapter == UINT16_MAX && entry.level == RE_TOC_LEVELS - 1) continue;
        book->navigation[write++] = entry;
        if (entry.chapter == UINT16_MAX) continue;
        chapter_t *chapter = &book->chapters[entry.chapter];
        if (!chapter->title) {
            chapter->title = entry.title;
        }
    }
    book->authored_count = write;
    if (book->text_last) book->text_last->next = draft->head;
    else book->text_blocks = draft->head;
    if (draft->tail) book->text_last = draft->tail;
    draft->head = draft->tail = NULL;
}

// 拒绝其它 nav/pageList；只有选中的目录范围内才收集链接。/ Collect links only in the selected TOC scope, not landmarks, other navs or page lists.
static mogo_result_t nav_parse_xml(book_epub_t *book, nav_builder_t *draft, nav_node_t *nodes,
                               const char *path, const char *text, size_t len, toc_format_t format) {
    xml_t xml; xml_reader(&xml, text, len);
    token_t t;
    size_t count = 0, scope = 0, candidate_count = 0, expected = 0;
    unsigned polls=0;
    bool ncx = format == TOC_NCX;
    const char *scope_name = ncx ? "navMap" : "nav";
    // 预分配 NCX 的定长记录，使大目录不需要同时持有两份大表。/ Pre-size NCX so a large TOC need not hold two large tables at once.
    if (ncx || format == TOC_NAV_UNMARKED) {
        while (xml_next(&xml, &t)) if (t.kind == XML_OPEN) {
            if (!(++polls%128) && re_zip_interrupted(book->zip)) return MOGO_ERR_NOT_FINISHED;
            if (ncx && local_name(t.name, "navPoint") && ++expected > EPUB_NAV_MAX) return MOGO_ERR_INVALID_SIZE;
            if (!ncx && local_name(t.name, "nav") && nav_unmarked(t)) ++candidate_count;
        }
        if (xml.failed) return MOGO_ERR_INVALID_ARG;
        if (!ncx && candidate_count != 1) return MOGO_ERR_NOT_FOUND;
        if (ncx && expected && !nav_reserve(book, expected)) return MOGO_ERR_NO_MEM;
        xml_reader(&xml, text, len);
    }
    bool selected = false;
    while (xml_next(&xml, &t)) {
        if (!(++polls%128) && re_zip_interrupted(book->zip)) return MOGO_ERR_NOT_FINISHED;
        if (format==TOC_HTML && !scope && t.kind==XML_OPEN && !t.empty) {
            char classes[128];
            if (!attribute(t,"class",classes,sizeof classes)) continue;
            if (word(classes,"sgc-toc-title")) selected=true;
            else if (selected && word(classes,"sgc-toc-level-1")) scope=t.depth;
            continue;
        }
        if (format!=TOC_HTML && t.kind == XML_OPEN && !selected && !t.empty && local_name(t.name, scope_name) &&
            (ncx || (format == TOC_NAV && nav_is_toc(t)) || (format == TOC_NAV_UNMARKED && nav_unmarked(t)))) {
            scope = t.depth;
            selected = true;
            continue;
        }
        if (!scope) continue;
        if (t.kind == XML_CLOSE && t.depth == scope) { scope = 0; continue; }
        bool li = !ncx && local_name(t.name, "li");
        bool anchor = !ncx && local_name(t.name, "a");
        bool point = ncx && local_name(t.name, "navPoint");
        if (t.kind == XML_OPEN && !t.empty && (point || li || (anchor && !count))) {
            if (count == EPUB_XML_DEPTH) return MOGO_ERR_INVALID_SIZE;
            nav_node_t *child = &nodes[count];
            mogo_result_t err = nav_add(book, draft, child, t.depth, count);
            if (err != MOGO_OK) return err;
            ++count;
            if (anchor) {
                child->label_depth = t.depth; child->label_seen = true;
                if (!attribute(t, "href", child->href, sizeof(child->href))) child->href[0] = 0;
            }
            continue;
        }
        if (!count) continue;
        nav_node_t *node = &nodes[count - 1];
        if (t.kind == XML_OPEN && !t.empty && !node->label_seen &&
            (ncx ? local_name(t.name, "navLabel") : (anchor || local_name(t.name, "span")))) {
            node->label_seen = true;
            node->label_depth = t.depth;
            if (anchor && !attribute(t, "href", node->href, sizeof(node->href))) node->href[0] = 0;
        } else if (ncx && t.kind == XML_OPEN && local_name(t.name, "content")) {
            if (!attribute(t, "src", node->href, sizeof(node->href))) node->href[0] = 0;
        }
        if (t.kind == XML_TEXT && node->label_depth &&
            !decode(t.text, node->title, sizeof(node->title), true, t.cdata)) return MOGO_ERR_INVALID_ARG;
        if (t.kind == XML_CLOSE && t.depth == node->label_depth) node->label_depth = 0;
        if (t.kind == XML_CLOSE && t.depth == node->depth) {
            bool target;
            mogo_result_t err = nav_finish(book, draft, path, node, &target);
            if (err != MOGO_OK) return err;
            --count;
            if (count && target) nodes[count - 1].descendant = true;
        }
    }
    if (xml.failed) return MOGO_ERR_INVALID_ARG;
    return draft->targets ? MOGO_OK : MOGO_ERR_NOT_FOUND;
}

static char *xml_file(re_zip_archive_t *z,int id,size_t limit) {
    if (id<0) return NULL;
    size_t n=re_zip_entry_size(z,id);
    if (!n || n>limit) return NULL;
    char *s=mogo_alloc(n+1);
    if (!s) return NULL;
    if (re_zip_extract(z,id,s,n)!=MOGO_OK || memchr(s,0,n)) { mogo_free(s); return NULL; }
    s[n]=0;
    return s;
}

static void reverse_rows(nav_entry_t *rows,size_t begin,size_t end) {
    while (begin+1<end) {
        nav_entry_t tmp=rows[begin];
        rows[begin++]=rows[--end];
        rows[end]=tmp;
    }
}

/* Some collections point a short NCX at separate Sigil contents pages.
 * Only trust marked lists with ordered destinations inside this volume.
 * Stage rows beyond the published table so a bad list leaves it intact. */
static void volume_contents(book_epub_t *b,nav_node_t *nodes,int16_t *map) {
    size_t parents=b->authored_count;
    if (!parents || parents>12 || b->count<parents*2) return;
    for (size_t i=0;i<parents;++i) {
        const nav_entry_t *a=b->navigation+i;
        if (a->level || a->chapter>=b->count || a->anchor[0] ||
            (i && a->chapter<=b->navigation[i-1].chapter)) return;
    }
    size_t remaining=64u*1024u, end=b->count;
    for (size_t i=parents;i--;) {
        unsigned chapter=b->navigation[i].chapter;
        size_t bound=end;
        end=chapter;
        if (bound-chapter<3 || re_zip_interrupted(b->zip)) continue;
        int id=b->chapters[chapter].zip_index;
        if (id<0) continue;
        size_t bytes=re_zip_entry_size(b->zip,id);
        if (bytes>remaining || bytes>24u*1024u) continue;
        remaining-=bytes;
        char *text=xml_file(b->zip,id,bytes);
        if (!text) continue;
        size_t first=b->authored_count;
        nav_builder_t d={.chapter_by_zip=map,.slots=first};
        bool ok=nav_parse_xml(b,&d,nodes,re_zip_entry_name(b->zip,id),text,bytes,TOC_HTML)==MOGO_OK &&
            d.targets>=2 && d.targets==d.slots-first;
        mogo_free(text);
        unsigned prev=chapter;
        for (size_t j=first;ok && j<d.slots;++j) {
            nav_entry_t *a=b->navigation+j;
            ok=a->valid && !a->level && a->chapter>prev && a->chapter<bound;
            prev=a->chapter;
        }
        if (!ok) { text_blocks_free(&d.head,&d.tail); continue; }
        /* Rotate [following rows, children] into [children, following rows]. */
        size_t n=d.slots-first;
        nav_entry_t *rows=b->navigation;
        for (size_t j=first;j<d.slots;++j) {
            rows[j].level=1;
            b->chapters[rows[j].chapter].title=rows[j].title;
        }
        reverse_rows(rows,i+1,first);
        reverse_rows(rows,first,d.slots);
        reverse_rows(rows,i+1,d.slots);
        b->text_last->next=d.head;
        b->text_last=d.tail;
        b->authored_count+=n;
    }
}

static void navigation(book_epub_t *b,int nav,int ncx) {
    if (nav<0 && ncx<0) return;
    size_t n=re_zip_entry_count(b->zip);
    int16_t *map=mogo_alloc(n*sizeof(*map));
    nav_node_t *nodes=mogo_alloc(EPUB_XML_DEPTH*sizeof(*nodes));
    if (!nodes || !map) goto end;
    for (size_t i=0;i<n;i++) map[i]=-1;
    for (size_t i=b->count;i;i--) {
        int id=b->chapters[i-1].zip_index;
        if (id>=0 && (size_t)id<n) map[id]=(int16_t)(i-1);
    }
    const toc_format_t formats[]={TOC_NAV,TOC_NCX,TOC_NAV_UNMARKED};
    for (unsigned i=0;i<3 && !b->authored_count;i++) {
        int id=formats[i]==TOC_NCX?ncx:nav;
        char *text=xml_file(b->zip,id,EPUB_INDEX_LIMIT);
        if (!text) continue;
        nav_builder_t draft={.chapter_by_zip=map};
        const char *name=re_zip_entry_name(b->zip,id);
        if (nav_parse_xml(b,&draft,nodes,name,text,strlen(text),formats[i])==MOGO_OK) {
            nav_commit(b,&draft);
            if (formats[i]==TOC_NCX) volume_contents(b,nodes,map);
        }
        text_blocks_free(&draft.head,&draft.tail);
        mogo_free(text);
    }
end:
    mogo_free(nodes);
    mogo_free(map);
}

// Allocate for the actual table sizes. Missing members keep their original
// spine numbers so a broken file cannot silently advance a saved position.
static mogo_result_t spine(book_epub_t *b,const char *opf,const char *text,int *nav,int *ncx) {
    size_t len=strlen(text);
    size_t items=package_child_count(b->zip,text,len,"manifest","item");
    size_t refs=package_child_count(b->zip,text,len,"spine","itemref");
    if (!items || items>EPUB_MANIFEST_MAX || !refs || refs>EPUB_CHAPTER_MAX)
        return MOGO_ERR_INVALID_SIZE;
    size_t cap=2;
    while (cap<items*2) cap*=2;
    item_t *table=mogo_calloc(items,sizeof *table);
    uint16_t *slots=mogo_calloc(cap,sizeof *slots);
    b->chapters=mogo_calloc(refs,sizeof *b->chapters);
    mogo_result_t err=MOGO_ERR_NO_MEM;
    if (!table || !slots || !b->chapters) goto done;
    err=MOGO_ERR_INVALID_RESPONSE;
    xml_t xml; token_t t;
    size_t manifest=0,order=0,count=0,polls=0;
    char href[EPUB_PATH_CAP],entry[EPUB_PATH_CAP],id[EPUB_ID_CAP],value[192];
    xml_reader(&xml,text,len);
    while (xml_next(&xml,&t)) {
        if (!(++polls%128) && re_zip_interrupted(b->zip)) { err=MOGO_ERR_NOT_FINISHED; goto done; }
        if (t.kind==XML_CLOSE) {
            if (t.depth==manifest) manifest=0;
            if (t.depth==order) order=0;
        }
        if (t.kind!=XML_OPEN) continue;
        if (!t.empty && local_name(t.name,"manifest")) manifest=t.depth;
        if (!t.empty && local_name(t.name,"spine")) {
            order=t.depth;
            if (attribute(t,"toc",id,sizeof id) && *id) {
                int k=item_find(table,slots,cap-1,id);
                if (k>=0 && table[k].zip_index>=0) *ncx=table[k].zip_index;
            }
        }
        if (manifest && t.depth==manifest+1 && local_name(t.name,"item")) {
            if (count>=items || !attribute(t,"id",id,sizeof id) || !*id ||
                item_find(table,slots,cap-1,id)>=0) goto done;
            int index=-1;
            if (attribute(t,"href",href,sizeof href) && resolve_path(opf,href,entry))
                index=re_zip_find_compat(b->zip,entry);
            strcpy(table[count].id,id);
            table[count].zip_index=index;
            size_t slot=item_hash(id)&(cap-1);
            while (slots[slot]) slot=(slot+1)&(cap-1);
            slots[slot]=++count;
            if (index>=0 && attribute(t,"properties",value,sizeof value) && word(value,"nav")) *nav=index;
            if (*ncx<0 && attribute(t,"media-type",value,sizeof value) &&
                !strcmp(value,"application/x-dtbncx+xml")) *ncx=index;
        }
        if (order && t.depth==order+1 && local_name(t.name,"itemref")) {
            if (b->count>=refs || !attribute(t,"idref",id,sizeof id) || !*id) goto done;
            int k=item_find(table,slots,cap-1,id);
            b->chapters[b->count++].zip_index=k<0?-1:table[k].zip_index;
        }
    }
    if (!xml.failed && b->count==refs) err=MOGO_OK;
done:
    mogo_free(slots);
    mogo_free(table);
    return err;
}

static uint32_t fingerprint(re_zip_archive_t *z) {
    uint32_t h=2166136261u;
    for (size_t i=0;i<re_zip_entry_count(z);i++) {
        const char *name=re_zip_entry_name(z,i);
        h=(h^(name?item_hash(name):0))*16777619u;
        h=(h^re_zip_entry_crc32(z,i))*16777619u;
        h=(h^re_zip_entry_size(z,i))*16777619u;
    }
    return h;
}
uint32_t epub_fingerprint(const book_epub_t *b) { return b->fingerprint; }
bool epub_matches(const book_epub_t *b,re_zip_archive_t *z) {
    return b && b->fingerprint==fingerprint(z);
}

void epub_release(book_epub_t *b) {
    if (!b) return;
    text_blocks_free(&b->text_blocks,&b->text_last);
    mogo_free(b->chapters);
    mogo_free(b->navigation);
    mogo_free(b->anchor_heads);
    mogo_free(b->anchor_next);
    mogo_free(b);
}
static char *package_file(re_zip_archive_t *z,char opf[EPUB_PATH_CAP]) {
    char *text=xml_file(z,re_zip_find_compat(z,"META-INF/container.xml"),EPUB_WRAPPER_LIMIT);
    if (!text) return NULL;
    xml_t xml; token_t t;
    xml_reader(&xml,text,strlen(text));
    bool found=false;
    while (xml_next(&xml,&t)) {
        if (t.kind==XML_OPEN && local_name(t.name,"rootfile") &&
            attribute(t,"full-path",opf,EPUB_PATH_CAP) && *opf) { found=true; break; }
    }
    mogo_free(text);
    return found?xml_file(z,re_zip_find_compat(z,opf),EPUB_INDEX_LIMIT):NULL;
}

/* Read only package metadata and the chosen image. Never open the spine or
 * follow an external URI. Prefer EPUB 3 cover-image, then EPUB 2 meta/guide. */
static int art_entry(re_zip_archive_t *z,const char *opf,const char *text,book_art_t *art) {
    xml_t reader; token_t t;
    char value[EPUB_ID_CAP],cover[EPUB_ID_CAP]={0},href[EPUB_PATH_CAP],name[EPUB_PATH_CAP];
    int best=-1,priority=0;
    size_t creator=0;
    xml_reader(&reader,text,strlen(text));
    while (xml_next(&reader,&t)) {
        if (t.kind==XML_CLOSE && t.depth==creator) creator=0;
        if (creator && t.kind==XML_TEXT && !decode(t.text,art->author,sizeof art->author,true,t.cdata))
            art->author[0]=0;
        if (t.kind!=XML_OPEN) continue;
        if (!t.empty && !*art->author && local_name(t.name,"creator")) creator=t.depth;
        if (local_name(t.name,"meta") && attribute(t,"name",value,sizeof value) &&
            !strcmp(value,"cover") && !attribute(t,"content",cover,sizeof cover)) *cover=0;
    }
    if (reader.failed) return -1;
    xml_reader(&reader,text,strlen(text));
    while (xml_next(&reader,&t)) {
        if (t.kind!=XML_OPEN) continue;
        int rank=0;
        if (local_name(t.name,"item")) {
            if (attribute(t,"properties",value,sizeof value) && word(value,"cover-image")) rank=4;
            else if (attribute(t,"id",value,sizeof value)) {
                if (*cover && !strcmp(value,cover)) rank=3;
                else if (!strcmp(value,"cover") || !strcmp(value,"cover-image")) rank=1;
            }
        } else if (local_name(t.name,"reference") && attribute(t,"type",value,sizeof value) &&
                   word(value,"cover")) rank=2;
        if (rank<=priority || !attribute(t,"href",href,sizeof href) || !resolve_path(opf,href,name)) continue;
        int id=re_zip_find_compat(z,name);
        if (id>=0) { best=id; priority=rank; }
    }
    return best;
}
static int cover_page(re_zip_archive_t *z,int id) {
    const char *page=re_zip_entry_name(z,id);
    const char *ext=page?strrchr(page,'.'):NULL;
    if (!ext || (strcasecmp(ext,".xhtml") && strcasecmp(ext,".html") && strcasecmp(ext,".svg"))) return id;
    char *text=xml_file(z,id,EPUB_WRAPPER_LIMIT);
    if (!text) return -1;
    xml_t xml; token_t t;
    char href[EPUB_PATH_CAP],resolved[EPUB_PATH_CAP];
    xml_reader(&xml,text,strlen(text));
    int result=-1;
    while (xml_next(&xml,&t)) {
        if (t.kind!=XML_OPEN) continue;
        if ((local_name(t.name,"img") && attribute(t,"src",href,sizeof href)) ||
            (local_name(t.name,"image") && attribute_match(t,"href",href,sizeof href,true))) {
            if (resolve_path(page,href,resolved)) result=re_zip_find_compat(z,resolved);
            if (result>=0) break;
        }
    }
    mogo_free(text);
    return result;
}
bool epub_art(const char *path,book_art_t *out,size_t limit) {
    re_zip_archive_t *z=NULL;
    if (re_zip_open_metadata(path,&z)!=MOGO_OK) return false;
    char opf[EPUB_PATH_CAP];
    char *text=package_file(z,opf);
    int id=text?art_entry(z,opf,text,out):-1;
    mogo_free(text);
    if (!limit) id=-1;
    if (id>=0) id=cover_page(z,id);
    size_t size=id<0?0:re_zip_entry_size(z,id);
    if (size && size<=limit && size<=COVER_BYTES_LIMIT) {
        uint8_t *data=mogo_alloc(size);
        if (data && re_zip_extract(z,id,data,size)==MOGO_OK) {
            out->size=size;
            out->data=data;
        } else mogo_free(data);
    }
    re_zip_close(z);
    return out->data || *out->author;
}


mogo_result_t epub_package(re_zip_archive_t *z,book_epub_t **out) {
    book_epub_t *b=mogo_calloc(1,sizeof *b);
    if (!b) return MOGO_ERR_NO_MEM;
    b->zip=z;
    mogo_result_t err=MOGO_ERR_INVALID_RESPONSE;
    char opf[EPUB_PATH_CAP];
    book_start(SPINE);
    char *text=package_file(z,opf);
    if (!text) goto failed;
    int nav=-1,ncx=-1;
    err=spine(b,opf,text,&nav,&ncx);
    book_stop(SPINE);
    mogo_free(text);
    if (err!=MOGO_OK) goto failed;
    for (size_t i=0;i<b->count;i++) {
        chapter_t *c=b->chapters+i;
        c->start=b->total;
        size_t size=c->zip_index<0?0:re_zip_entry_size(z,c->zip_index);
        b->total+=size?size:1;
    }
    book_start(NAV);
    navigation(b,nav,ncx);
    book_stop(NAV);
    if (re_zip_interrupted(z)) { err=MOGO_ERR_NOT_FINISHED; goto failed; }
    if (b->authored_count) {
        size_t cap=2;
        while (cap<b->authored_count) cap*=2;
        b->mask=cap-1;
        b->anchor_heads=mogo_calloc(cap,sizeof(uint16_t));
        b->anchor_next=mogo_calloc(b->authored_count,sizeof(uint16_t));
        if (!b->anchor_heads || !b->anchor_next) { err=MOGO_ERR_NO_MEM; goto failed; }
        for (size_t i=0;i<b->authored_count;i++) {
            const nav_entry_t *a=b->navigation+i;
            if (!*a->anchor) continue;
            size_t slot=(item_hash(a->anchor)^a->chapter)&b->mask;
            b->anchor_next[i]=b->anchor_heads[slot];
            b->anchor_heads[slot]=i+1;
        }
    }
    b->fingerprint=fingerprint(z);
    b->zip=NULL;
    *out=b;
    return MOGO_OK;
failed:
    epub_release(b);
    return err;
}

void epub_anchor(book_epub_t *b,unsigned chapter,const char *attrs,const char *end,uint32_t offset) {
    if (!b || !b->anchor_heads || !attrs || attrs>=end) return;
    const char *keys[]={"id","xml:id","name"};
    for (unsigned i=0;i<3;i++) {
        const char *value; size_t n;
        if (!re_legacy_markup_attr(attrs,end,RE_MARKUP_XML,keys[i],&value,&n) || !n) continue;
        char id[EPUB_ID_CAP]={0};
        if (!decode((span_t){value,n},id,sizeof id,false,false)) continue;
        size_t slot=(item_hash(id)^chapter)&b->mask;
        for (uint16_t p=b->anchor_heads[slot];p;p=b->anchor_next[p-1]) {
            nav_entry_t *a=b->navigation+p-1;
            if (a->chapter==chapter && a->source_offset==UINT32_MAX && !strcmp(id,a->anchor))
                a->source_offset=offset;
        }
    }
}
const char *epub_entry(const book_epub_t *b,re_zip_archive_t *zip,unsigned ch) {
    if (ch>=b->count || b->chapters[ch].zip_index<0) return NULL;
    return re_zip_entry_name(zip,b->chapters[ch].zip_index);
}
unsigned epub_spine_count(const book_epub_t *b) { return b->count; }
unsigned epub_toc_count(const book_epub_t *b) { return b->authored_count?b->authored_count:b->count; }
const char *epub_title(const book_epub_t *b,unsigned ch) {
    return ch<b->count?b->chapters[ch].title:NULL;
}
const char *epub_label(const book_epub_t *b,unsigned row) {
    return row<b->authored_count?b->navigation[row].title:NULL;
}
uint8_t epub_level(const book_epub_t *b,unsigned row) {
    return row<b->authored_count?b->navigation[row].level:0;
}
unsigned epub_selected(const book_epub_t *b,unsigned chapter,uint32_t offset) {
    if (!b->authored_count) return chapter;
    unsigned row=UINT32_MAX;
    for (unsigned i=0;i<b->authored_count;i++) {
        const nav_entry_t *a=b->navigation+i;
        if (a->chapter!=chapter || a->source_offset>offset) continue;
        if (row==UINT32_MAX || a->source_offset>b->navigation[row].source_offset) row=i;
    }
    return row;
}
bool epub_target(const book_epub_t *b,unsigned row,uint32_t *chapter,uint32_t *offset) {
    if (row>=epub_toc_count(b)) return false;
    if (!b->authored_count) { *chapter=row; *offset=0; return true; }
    const nav_entry_t *a=b->navigation+row;
    if (a->chapter==UINT16_MAX) return false;
    *chapter=a->chapter;
    *offset=a->source_offset;
    return true;
}

// Use uncompressed spine lengths for relative chapter weights. Only the
// destination chapter is decoded, so intra-chapter progress is approximate.
unsigned epub_progress(const book_epub_t *b,unsigned chapter,unsigned local) {
    if (chapter>=b->count) return 0;
    uint64_t start=b->chapters[chapter].start;
    uint64_t end=chapter+1<b->count?b->chapters[chapter+1].start:b->total;
    return (unsigned)((start*100+(end-start)*local)/b->total);
}
unsigned epub_find_percent(const book_epub_t *b,unsigned percent,unsigned *local) {
    uint64_t target=b->total*percent;
    unsigned ch=0;
    while (ch+1<b->count && b->chapters[ch+1].start*100<=target) ++ch;
    uint64_t start=b->chapters[ch].start;
    uint64_t end=ch+1<b->count?b->chapters[ch+1].start:b->total;
    *local=(unsigned)((target-start*100)/(end-start));
    return ch;
}
