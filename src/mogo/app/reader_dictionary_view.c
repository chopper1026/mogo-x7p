// SPDX-FileCopyrightText: 2026 chopper1026
// SPDX-License-Identifier: GPL-3.0-only
// 中文：离线查词抽屉绘制与分页命中，不执行磁盘 I/O。
// English: Pure offline dictionary sheet painting and pagination hit testing; performs no disk I/O.
#include "reader_dictionary_view.h"
#include "ui_text.h"
#include "reader_engine/re_utf8_scalar.h"
#include <stdio.h>
#include <string.h>

enum { DICT_LINES = 6, DICT_LINE_W = 588, DICT_BODY_PX = 30 };

#define T(zh, en) (english_ui ? (en) : (zh))

static size_t build_segments(const book_dictionary_result_t *r, const char *seg[10]) {
    size_t n = 0;
    if (r->reading[0]) {
        seg[n++] = r->kind == BOOK_DICTIONARY_CHINESE ? "读音：" : "IPA: ";
        seg[n++] = r->reading;
        seg[n++] = "\n";
    }
    if (r->variant[0]) {
        seg[n++] = r->kind == BOOK_DICTIONARY_CHINESE ? "对应词头：" : "See: ";
        seg[n++] = r->variant;
        seg[n++] = "\n";
    }
    seg[n++] = r->definition[0] ? r->definition
             : (r->kind == BOOK_DICTIONARY_EN_EN ? "No English definition" : "词库未提供释义");
    if (r->example[0]) {
        seg[n++] = r->kind == BOOK_DICTIONARY_CHINESE ? "\n例句：" : "\nExample: ";
        seg[n++] = r->example;
    }
    return n;
}

static size_t content_length(const book_dictionary_result_t *r) {
    const char *seg[10];
    size_t n = build_segments(r, seg), total = 0;
    for (size_t i = 0; i < n; i++) total += strlen(seg[i]);
    return total;
}

static unsigned char content_byte(const char *const *seg, size_t n, size_t off) {
    for (size_t i = 0; i < n; i++) {
        size_t len = strlen(seg[i]);
        if (off < len) return (unsigned char)seg[i][off];
        off -= len;
    }
    return 0;
}

static size_t next_line(const book_dictionary_result_t *r, size_t off, char line[512]) {
    const char *seg[10];
    size_t n = build_segments(r, seg), used = 0;
    size_t word_off = 0, word_used = 0;
    unsigned char c;
    while ((c = content_byte(seg, n, off)) && used + 4 < 512) {
        if (c == '\n') { off++; break; }
        size_t bytes = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        for (size_t i = 0; i < bytes; i++) line[used + i] = (char)content_byte(seg, n, off + i);
        line[used + bytes] = 0;
        if (r->kind != BOOK_DICTIONARY_CHINESE && c == ' ' && used && line[used - 1] != ' ') {
            word_used = used;
            word_off = off + 1;
        }
        if (ui_fixed_run(NULL, 0, 0, DICT_BODY_PX, line, 0, 15, true) > DICT_LINE_W && used) {
            if (word_used) {
                used = word_used;
                off = word_off;
                while (content_byte(seg, n, off) == ' ') off++;
            }
            break;
        }
        used += bytes;
        off += bytes;
    }
    line[used] = 0;
    return off;
}

static size_t compute_next_page(const book_dictionary_result_t *r, size_t off) {
    if (!r || r->status != BOOK_DICTIONARY_OK) return 0;
    char line[512];
    size_t total = content_length(r), start = off;
    for (int i = 0; i < DICT_LINES && off < total; i++) off = next_line(r, off, line);
    if (off <= start || off >= total) return 0;
    const char *seg[10];
    size_t n = build_segments(r, seg);
    for (size_t i = off; i < total; i++) {
        unsigned char c = content_byte(seg, n, i);
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n') return off;
    }
    return 0;
}

void dict_view_reset(dict_view_t *v) {
    if (v) memset(v, 0, sizeof(*v));
}

void dict_view_ready(dict_view_t *v, const book_dictionary_result_t *r, const char *query,
                     book_dictionary_kind_t kind, bool char_mode) {
    if (!v) return;
    v->open = true;
    v->kind = kind;
    v->char_mode = char_mode;
    v->offset = 0;
    v->depth = 0;
    snprintf(v->query, sizeof(v->query), "%s", query ? query : "");
    /* Enable per-character toggle when looking up multi-character Chinese text. */
    size_t chars = 0;
    for (const char *p = v->query; *p;) {
        uint32_t cp;
        size_t step = re_utf8_read_scalar(p, strlen(p), &cp);
        if (!step) break;
        chars++; p += step;
    }
    v->can_char = kind == BOOK_DICTIONARY_CHINESE && chars > 1 && r &&
                  (r->status == BOOK_DICTIONARY_OK || r->status == BOOK_DICTIONARY_NOT_FOUND);
    v->next_offset = compute_next_page(r, 0);
}

bool dict_view_step(dict_view_t *v, const book_dictionary_result_t *r, dict_action_t act) {
    if (!v || !v->open || v->depth > DICT_VIEW_HISTORY) return false;
    if (act == DICT_ACT_PREV && v->depth > 0) {
        v->offset = v->history[--v->depth];
    } else if (act == DICT_ACT_NEXT && v->next_offset && v->depth < DICT_VIEW_HISTORY) {
        v->history[v->depth++] = v->offset;
        v->offset = v->next_offset;
    } else {
        return false;
    }
    v->next_offset = v->depth < DICT_VIEW_HISTORY ? compute_next_page(r, v->offset) : 0;
    return true;
}

dict_action_t dict_view_hit(const dict_view_t *v, int x, int y) {
    if (!v || !v->open) return DICT_ACT_NONE;
    int top = DICT_VIEW_TOP;
    if (y < top || y >= top + DICT_VIEW_HEIGHT || (x >= 540 && y < top + 82)) return DICT_ACT_CLOSE;
    if (y < top + 472 || y >= top + 536) return DICT_ACT_NONE;
    bool en = v->kind != BOOK_DICTIONARY_CHINESE;
    if (x < (en ? 196 : 228)) return v->offset ? DICT_ACT_PREV : DICT_ACT_NONE;
    if (x >= (en ? 488 : 456)) return v->next_offset ? DICT_ACT_NEXT : DICT_ACT_NONE;
    if (en) return x < 342 ? DICT_ACT_EN_ZH : DICT_ACT_EN_EN;
    return v->can_char ? DICT_ACT_CHAR : DICT_ACT_NONE;
}

static size_t wrap_plain(const char *s, size_t off, char line[512]) {
    size_t n = strlen(s), used = 0;
    while (off < n && used + 4 < 512) {
        if (s[off] == '\n') { off++; break; }
        unsigned char c = (unsigned char)s[off];
        size_t bytes = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        if (bytes > n - off) break;
        memcpy(line + used, s + off, bytes);
        line[used + bytes] = 0;
        if (ui_fixed_run(NULL, 0, 0, DICT_BODY_PX, line, 0, 15, false) > DICT_LINE_W && used) {
            line[used] = 0;
            break;
        }
        used += bytes;
        off += bytes;
    }
    line[used] = 0;
    return off;
}

static void mode_pill(mogo_canvas_t *c, int cx, int top, const char *text, bool active) {
    painter_t p = { c, NULL };
    if (active) rounded(p, cx - 63, top + 476, 126, 48, 12, 0);
    else {
        rounded(p, cx - 63, top + 476, 126, 48, 12, 9);
        rounded(p, cx - 61, top + 478, 122, 44, 10, 15);
    }
    ui_line(c, cx, top + 500, 118, 44, 24, text, ALIGN_CENTER, active ? 15 : 0, active ? 0 : 15);
}

void dict_view_draw(mogo_canvas_t *c, const dict_view_t *v, const book_dictionary_result_t *r,
                    bool english_ui) {
    if (!c || !v || !v->open || !r) return;
    int top = DICT_VIEW_TOP;
    bool en = v->kind != BOOK_DICTIONARY_CHINESE;
    mogo_fill(c, (mogo_rect_t){ 0, top, MOGO_WIDTH, DICT_VIEW_HEIGHT }, 15);
    mogo_fill(c, (mogo_rect_t){ 0, top, MOGO_WIDTH, 2 }, 0);

    const char *title = r->query[0] ? r->query : v->query;
    ui_line_px(c, 40, top + 44, 490, 56, 38, title, ALIGN_LEFT, 0, 15, UI_READER | UI_VALUE);
    ui_line(c, 608, top + 44, 112, 48, 26, T("关闭", "Close"), ALIGN_CENTER, 0, 15);

    if (r->reading[0])
        ui_line_px(c, 40, top + 96, 588, 38, 28, r->reading, ALIGN_LEFT, 4, 15, UI_READER | UI_VALUE);
    else if (r->status == BOOK_DICTIONARY_OK)
        ui_line(c, 40, top + 96, 588, 38, 24, T("词库未提供读音", "No pronunciation"), ALIGN_LEFT, 6, 15);

    const char *msg = NULL;
    switch (r->status) {
        case BOOK_DICTIONARY_OK: break;
        case BOOK_DICTIONARY_MISSING:
            msg = en ? T("未安装此英文词库\n请将 dictionaries 放入 TF 卡根目录",
                         "English dictionary not installed.\nPlace dictionaries/ on TF root.")
                     : T("未安装离线词库\n请将 dictionaries 文件夹放入 TF 卡根目录",
                         "Dictionary not installed.\nPlace dictionaries/ on TF root.");
            break;
        case BOOK_DICTIONARY_NOT_FOUND:
            msg = en ? T("此词库未收录该英文词或短语", "Word or phrase not found")
                     : T("未收录这个词语，可点「逐字」查询单字", "Not found. Tap Per-char to look up characters.");
            break;
        case BOOK_DICTIONARY_UNSUPPORTED:
            msg = T("词库版本不支持，请重新下载", "Unsupported dictionary version");
            break;
        case BOOK_DICTIONARY_CORRUPT:
            msg = T("词库文件损坏，请重新复制", "Corrupted dictionary file");
            break;
        case BOOK_DICTIONARY_IO:
            msg = T("TF 卡读取失败，请检查存储卡", "TF card read error");
            break;
        default:
            msg = T("查询失败，请关闭后重试", "Lookup failed");
            break;
    }

    char line[512];
    size_t off = msg ? 0 : v->offset;
    size_t total = msg ? strlen(msg) : content_length(r);
    for (int i = 0; i < DICT_LINES && off < total; i++) {
        off = msg ? wrap_plain(msg, off, line) : next_line(r, off, line);
        ui_line_px(c, 40, top + 156 + i * 48, DICT_LINE_W, 44, DICT_BODY_PX, line,
                   ALIGN_LEFT, 0, 15, (msg ? 0 : UI_READER) | UI_VALUE);
    }

    mogo_fill(c, (mogo_rect_t){ 36, top + 462, 612, 1 }, 11);
    if (en) {
        if (v->offset) ui_line(c, 98, top + 500, 156, 48, 26, T("上一页", "Prev"), ALIGN_CENTER, 0, 15);
        if (v->next_offset) ui_line(c, 586, top + 500, 156, 48, 26, T("下一页", "Next"), ALIGN_CENTER, 0, 15);
        mode_pill(c, 269, top, T("英汉", "EN-ZH"), v->kind == BOOK_DICTIONARY_EN_ZH);
        mode_pill(c, 415, top, T("英英", "EN-EN"), v->kind == BOOK_DICTIONARY_EN_EN);
        ui_line(c, 40, top + 558, 604, 32, 20, r->source[0] ? r->source : T("离线英文词典", "Offline English dictionary"),
                ALIGN_LEFT, 5, 15);
    } else {
        if (v->offset) ui_line(c, 114, top + 500, 180, 48, 26, T("上一页", "Prev"), ALIGN_CENTER, 0, 15);
        if (v->can_char) mode_pill(c, 342, top, T("逐字", "Per-char"), v->char_mode);
        if (v->next_offset) ui_line(c, 570, top + 500, 180, 48, 26, T("下一页", "Next"), ALIGN_CENTER, 0, 15);
        ui_line(c, 40, top + 558, 604, 32, 20, r->source[0] ? r->source : T("离线中文词典", "Offline Chinese dictionary"),
                ALIGN_LEFT, 5, 15);
    }
}
