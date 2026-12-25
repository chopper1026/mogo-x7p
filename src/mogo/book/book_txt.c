/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 * 中文：流式 TXT 编码识别、目录与按章转码。
 * English: Streaming TXT encoding detection, indexing and chapter conversion.
 * 冻结：原始偏移用于进度；排版分段上限 2048；长书可另建最多 4096 项目录；不加载整本书。
 * Frozen: Keep source offsets and at most 2048 layout segments. Long books may add up to
 * 4096 independent TOC entries; never load the whole book.
 * 中文：卷章识别用于逻辑目录与题头；保留原 UTF-8/GBK 分段以兼容续读与书签。
 * English: Volume and chapter matching supplies navigation and headings, preserving old UTF-8/GBK segments for resume and bookmarks.
 */
// X7pro adaptation. Use product memory and keep encoded offsets for windowed reads.
#include "book_index.h"
#include "mogo_memory.h"
#include "miniz.h"
#include <sys/stat.h>
#ifndef MOGO_HOST
#include "storage_file.h"
#endif
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <limits.h>
#define READ_BLOCK (64 * 1024)
#define PART_TARGET (48 * 1024)
#define PART_HARD_LIMIT (BOOK_CHAPTER_BYTES_MAX - 4u)
#define HEADING_LINE_BYTES 256

#define BOOK_CHAPTER_MAX MOGO_PARTS_MAX
#define BOOK_TXT_NAV_MAX MOGO_TOC_MAX
#define BOOK_CHAPTER_BYTES_MAX (96u*1024u)
typedef struct { uint32_t offset; char title[MOGO_TITLE_BYTES]; } book_entry_t;
typedef mogo_heading_t book_txt_nav_t;
typedef struct {
    FILE *file;
    book_entry_t *entries;
    size_t count;
    book_txt_nav_t *nav;
    size_t nav_count,nav_capacity;
    uint32_t total,bom;
    book_txt_encoding_t encoding;
} book_txt_t;
typedef struct {
    FILE *file; ///< 只读句柄 / Read-only handle
    unsigned char bytes[READ_BLOCK + 4]; ///< 跨块字符余量 / Room for a cross-block character
    size_t pos, used; ///< 缓冲游标 / Buffer cursors
    uint32_t offset; ///< 原文件游标 / Source cursor
    book_txt_encoding_t encoding; ///< 编码 / Encoding
} reader_t;

static size_t read_block(reader_t *r, unsigned char *dst, size_t want) {
    return fread(dst, 1, want, r->file);
}
static bool next(reader_t *r, uint32_t end, book_txt_unit_t *unit) {
    size_t tail = r->used - r->pos;
    if (tail < 4 && end - r->offset > tail) {
        // 限制到分段末端，不为短章预读后续章节。/ Never prefetch later chapters for a short segment.
        size_t remaining = end - r->offset - tail;
        size_t want = remaining < READ_BLOCK ? remaining : READ_BLOCK;
        memmove(r->bytes, r->bytes + r->pos, tail);
        r->used = tail + read_block(r, r->bytes + tail, want); r->pos = 0;
    }
    size_t n = r->used - r->pos;
    if (!n) return false;
    size_t k = book_txt_decode(r->encoding, r->bytes + r->pos, n, unit);
    if (!k || k>n) return false;
    r->pos += k; r->offset += k; return true;
}
static bool heading_number(uint32_t cp) {
    return (cp >= '0' && cp <= '9') || (cp >= 0xff10 && cp <= 0xff19) ||
        cp == 0x3007 || cp == 0x96f6 || cp == 0x4e00 || cp == 0x4e8c ||
        cp == 0x4e09 || cp == 0x56db || cp == 0x4e94 || cp == 0x516d ||
        cp == 0x4e03 || cp == 0x516b || cp == 0x4e5d || cp == 0x5341 ||
        cp == 0x767e || cp == 0x5343 || cp == 0x4e07 || cp == 0x4e24;
}
// 只消费编号和单位，卷名、篇名与正文标题不参与重复题头判断。
// Consume only the number and unit; volume names and chapter titles do not identify duplicates.
static size_t heading_marker(const char *s, uint32_t *unit) {
    if (strncmp(s, "第", 3)) return 0;
    const char *begin = s; s += 3; size_t digits = 0;
    while (*s) {
        uint32_t cp; size_t n = book_txt_utf8_one((const unsigned char *)s, strlen(s), &cp);
        if (heading_number(cp) && ++digits <= 16) { s += n; continue; }
        if (digits && (cp == 0x7ae0 || cp == 0x8282 || cp == 0x5377 || cp == 0x56de ||
                       cp == 0x96c6 || cp == 0x90e8 || cp == 0x7bc7)) {
            *unit = cp; return (size_t)(s + n - begin);
        }
        break;
    }
    return 0;
}
static bool heading(const char *s, char key[HEADING_LINE_BYTES + 1]) {
    if (!strncasecmp(s, "Chapter", 7)) {
        const char *number = s + 7;
        while (*number == ' ') ++number;
        const char *end = number;
        while (isdigit((unsigned char)*end)) ++end;
        size_t digits = (size_t)(end - number);
        if (!digits || digits > 16 || (*end && *end != ' ' && *end != '.' && *end != ':')) return false;
        memcpy(key, number, digits); key[digits] = 0; return true;
    }
    uint32_t unit;
    size_t n = heading_marker(s, &unit);
    if (!n || strstr(s, "。")) return false;
    // 无空格的卷/篇前缀必须含后续章号，避免把“第九集团军”等正文当成目录。
    // Unspaced volume prefixes need a later chapter marker, excluding prose such as army names.
    bool boundary = !s[n] || s[n] == ' ';
    bool chapter = unit == 0x7ae0 || unit == 0x56de || unit == 0x8282;
    if (chapter && !boundary && strlen(s + n) > 40) return false;
    if (chapter && !boundary && !strncmp(s + n, "到", 3) &&
        (!s[n + 3] || strchr("!,~", s[n + 3]) || !strncmp(s + n + 3, "！", 3) ||
         !strncmp(s + n + 3, "，", 3) || !strncmp(s + n + 3, "～", 3))) return false;
    memcpy(key, s, n); size_t used = n;
    for (const char *p = strstr(s + n, "第"); p; p = strstr(p + 3, "第")) {
        uint32_t nested; size_t bytes = heading_marker(p, &nested);
        if (!bytes) continue;
        memcpy(key + used, p, bytes); used += bytes;
        if (nested == 0x7ae0 || nested == 0x56de || nested == 0x8282) chapter = true;
    }
    key[used] = 0;
    return boundary || chapter;
}
static bool nav_delimiter(const char *s) {
    return !*s || *s == ' ' || *s == ':' || *s == '.' || !strncmp(s, "：", 3) || !strncmp(s, "、", 3);
}
static bool volume_unit(uint32_t unit) {
    return unit == 0x5377 || unit == 0x90e8 || unit == 0x7bc7 || unit == 0x8f91 || unit == 0x8f2f;
}
// 只接受规范罗马数字，避免将英文单词当编号。/ Accept canonical Roman numerals rather than English words.
static const char *roman_number_end(const char *s) {
    const char *p = s;
    for (unsigned i = 0; i < 3 && (*p == 'M' || *p == 'm'); ++i) ++p;
    static const char symbol[][3] = {{'C','D','M'}, {'X','L','C'}, {'I','V','X'}};
    for (size_t i = 0; i < 3; ++i) {
        int a = toupper((unsigned char)*p);
        int b = a ? toupper((unsigned char)p[1]) : 0;
        if (a == symbol[i][0] && (b == symbol[i][1] || b == symbol[i][2])) { p += 2; continue; }
        if (a == symbol[i][1]) ++p;
        for (unsigned j = 0; j < 3 && toupper((unsigned char)*p) == symbol[i][0]; ++j) ++p;
    }
    return p;
}
// 标点只放宽到有独立章号和短标题的行，不改变旧分段或把“第九集团军”视作题头。
// Allow punctuation only after a distinct chapter marker in a short title, never in legacy segmentation.
static bool numbered_title(const char *s) {
    if (strlen(s) > 96) return false;
    uint32_t unit;
    size_t n = heading_marker(s, &unit);
    while (n) {
        if (unit == 0x7ae0 || unit == 0x56de || unit == 0x8282)
            return s[n] == ' ' && s[n + 1];
        if (!volume_unit(unit) && unit != 0x96c6) return false;
        s = strstr(s + n, "第");
        n = s ? heading_marker(s, &unit) : 0;
    }
    return false;
}
static bool nav_heading(const char *s, char key[HEADING_LINE_BYTES + 1], bool *volume) {
    if (strstr(s, "。") || ((strstr(s, "！") || strstr(s, "？") || strstr(s, "，") ||
        strchr(s, '!') || strchr(s, '?') || strchr(s, ';') || strchr(s, ',')) && !numbered_title(s))) return false;
    static const struct {
        const char *name;
        bool volume;
        bool numbered;
    } names[] = {
        {"Prologue", false, false}, {"Epilogue", false, false}, {"Preface", false, false},
        {"Afterword", false, false}, {"Chapter", false, true}, {"Part", false, true}, {"Volume", true, true},
        {"序", false, false}, {"序言", false, false}, {"前言", false, false}, {"序章", false, false},
        {"楔子", false, false}, {"尾声", false, false}, {"尾聲", false, false}, {"后记", false, false},
        {"後記", false, false}, {"番外", false, false},
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        size_t n = strlen(names[i].name);
        if (strncasecmp(s, names[i].name, n)) continue;
        const char *end = s + n;
        if (names[i].numbered) {
            while (*end == ' ') ++end;
            size_t digits = strspn(end, "0123456789");
            if (digits && digits <= 16) end += digits;
            else {
                const char *roman = roman_number_end(end);
                if (roman == end) continue;
                end = roman;
            }
        } else if (!strcmp(names[i].name, "番外") && !nav_delimiter(end)) {
            size_t count = 0;
            while (*end && count < 8) {
                uint32_t cp; size_t width = book_txt_utf8_one((const unsigned char *)end, strlen(end), &cp);
                if (!heading_number(cp)) break;
                end += width; ++count;
            }
        }
        if (!nav_delimiter(end)) continue;
        // 旧 Chapter 十进制与卷首重复章沿用旧去重键。/ Reuse the old decimal Chapter deduplication key.
        if (!names[i].numbered || names[i].volume || !heading(s, key)) {
            for (size_t j = 0; j < (size_t)(end - s); ++j)
                key[j] = (char)tolower((unsigned char)s[j]);
            key[end - s] = 0;
        }
        *volume = names[i].volume;
        return true;
    }
    uint32_t unit = 0;
    size_t n = heading_marker(s, &unit);
    if (!n && !strncmp(s, "第", 3)) {
        // 新识别的节、幕及卷字，不改旧排版切章规则。/ Extra units only for navigation, not old layout boundaries.
        const char *p = s + 3; size_t digits = 0;
        while (*p && digits <= 16) {
            uint32_t cp; size_t k = book_txt_utf8_one((const unsigned char *)p, strlen(p), &cp);
            if (heading_number(cp)) { p += k; ++digits; continue; }
            if (digits && (cp == 0x7bc0 || cp == 0x5e55 || cp == 0x8f91 || cp == 0x8f2f)) {
                unit = cp; n = (size_t)(p + k - s);
            }
            break;
        }
    }
    // 目录回退也要排除报更语。/ The TOC fallback must also reject update announcements.
    if (!n || (unit == 0x7ae0 && !strncmp(s + n, "到", 3) &&
               (!s[n + 3] || s[n + 3] == '~' || !strncmp(s + n + 3, "～", 3)))) return false;
    bool is_volume = volume_unit(unit), compound = false;
    if (is_volume) for (const char *p = strstr(s + n, "第"); p; p = strstr(p + 3, "第")) {
        uint32_t nested;
        if (heading_marker(p, &nested) && !volume_unit(nested) && nested != 0x96c6) { compound = true; break; }
    }
    if (!heading(s, key)) {
        if (is_volume || unit == 0x96c6) {
            if (!nav_delimiter(s + n)) return false;
        } else if (!nav_delimiter(s + n) && strlen(s + n) > 40) return false;
        memcpy(key, s, n); key[n] = 0;
    }
    *volume = (is_volume || unit == 0x96c6) && !compound;
    return true;
}
static void copy_title(char *dst, size_t cap, const char *title) {
    size_t used = 0, bytes = strlen(title);
    while (used < bytes) {
        uint32_t cp;
        size_t n = book_txt_utf8_one((const unsigned char *)title + used, bytes - used, &cp);
        if (used + n >= cap) break;
        used += n;
    }
    memcpy(dst, title, used); dst[used] = 0;
}
static bool add(book_txt_t *b, uint32_t offset, const char *title) {
    if (b->count == BOOK_CHAPTER_MAX) return false;
    book_entry_t *e = &b->entries[b->count++]; e->offset = offset;
    if (title) copy_title(e->title, sizeof(e->title), title);
    else snprintf(e->title, sizeof(e->title), "Part %u", (unsigned)b->count);
    return true;
}
typedef struct {
    char key[HEADING_LINE_BYTES + 1]; ///< 上个题头的编号序列 / Previous heading's numbered markers
    bool before_body; ///< 尚未遇到正文 / No body text encountered yet
} heading_state_t;
typedef struct {
    char text[HEADING_LINE_BYTES + 1];
    size_t len;
    bool overflow;
} heading_line_t;

static void append_heading_char(heading_line_t *line, uint32_t cp) {
    if (line->overflow) return;
    // 缩进不占题头预算，内部空白折成一个空格；原文件与偏移不变。
    // Indentation uses no heading budget; fold internal whitespace while preserving source offsets.
    if (cp == ' ' || cp == '\t' || cp == 0x3000 || cp == 0xa0) {
        if (!line->len || line->text[line->len - 1] == ' ') return;
        cp = ' ';
    }
    // 非题头正文不再逐字重编码；保留非空标记以结束题头去重区间。
    // Stop rebuilding prose as UTF-8, but keep it nonempty for the duplicate-heading state.
    if (!line->len && cp > 127 && cp != U'第' && cp != U'序' && cp != U'前' && cp != U'楔' &&
        cp != U'尾' && cp != U'后' && cp != U'後' && cp != U'番') {
        line->overflow = true;
        return;
    }
    char bytes[4]; size_t n = book_txt_utf8_encode(cp, bytes);
    if (line->len + n <= HEADING_LINE_BYTES) {
        memcpy(line->text + line->len, bytes, n); line->len += n; line->text[line->len] = 0;
    } else line->overflow = true;
}
static void clear_heading_line(heading_line_t *line) {
    line->len = 0; line->text[0] = 0; line->overflow = false;
}

// 只剥离“序号.第N章”中的外层序号；普通编号列表不是章节。
// Strip the outer list number from “N.第N章” only; ordinary numbered lists are not chapters.
static const char *skip_outer_number(const char *line) {
    size_t digits = strspn(line, "0123456789");
    if (!digits || digits > 6 || line[digits] != '.') return line;
    const char *inner = line + digits + 1;
    if (*inner == ' ') ++inner;
    uint32_t unit;
    return heading_marker(inner, &unit) && unit == 0x7ae0 ? inner : line;
}

static const char *distinct_heading(heading_line_t *line, heading_state_t *state,
                                    bool *volume) {
    char key[HEADING_LINE_BYTES + 1];
    const char *text = volume ? skip_outer_number(line->text) : line->text;
    if (!(volume ? nav_heading(text, key, volume) : heading(text, key))) {
        state->before_body = false;
        return NULL;
    }
    if (state->before_body) {
        if (!strcmp(key, state->key)) return NULL;
        // 重复题头可省略篇卷前缀；两边都带前缀时仍须区分篇卷。
        // Repeated headings may omit a volume prefix; retain distinct volumes when both specify one.
        const char *last = strstr(key, "第"), *previous = strstr(state->key, "第");
        if (last && previous) {
            const char *next;
            while ((next = strstr(last + 3, "第"))) last = next;
            while ((next = strstr(previous + 3, "第"))) previous = next;
            if ((last == key || previous == state->key) && !strcmp(last, previous)) return NULL;
        }
    }
    strcpy(state->key, key); state->before_body = true;
    return text;
}

static void clear_navigation(book_txt_t *b) {
    mogo_free(b->nav); b->nav = NULL; b->nav_count = b->nav_capacity = 0;
}
static bool reserve_navigation(book_txt_t *b, size_t capacity) {
    if (capacity <= b->nav_capacity) return true;
    book_txt_nav_t *nav = mogo_realloc(b->nav, capacity * sizeof(*nav));
    if (!nav) return false;
    b->nav = nav; b->nav_capacity = capacity;
    return true;
}
static mogo_result_t add_navigation(book_txt_t *b, uint32_t part, uint32_t text_offset, uint8_t level, const char *title) {
    if (b->nav_count == BOOK_TXT_NAV_MAX) return MOGO_ERR_INVALID_SIZE;
    if (b->nav_count == b->nav_capacity && !reserve_navigation(b, b->nav_capacity ? b->nav_capacity * 2 : 64))
        return MOGO_ERR_NO_MEM;
    book_txt_nav_t *entry = &b->nav[b->nav_count++];
    *entry = (book_txt_nav_t){.source = part, .part = part, .text_offset = text_offset, .level = level};
    copy_title(entry->title, sizeof(entry->title), title);
    return MOGO_OK;
}

static bool navigation_matches_layout(const book_txt_t *b) {
    if (b->nav_count != b->count) return false;
    for (size_t i = 0; i < b->count; ++i) {
        const book_txt_nav_t *entry = &b->nav[i];
        if (entry->source != b->entries[i].offset || entry->level || entry->part != i || entry->text_offset || strcmp(entry->title, b->entries[i].title)) return false;
    }
    return true;
}

// 同时记录两套候选边界。目录项临时使用绝对源字节和绝对 UTF-8 字节，结尾只换算一次。
// Track both candidate segmentations. TOC rows hold absolute source/UTF-8 bytes until final rebasing.
typedef struct {
    uint32_t chapter_text[BOOK_CHAPTER_MAX];
    uint32_t part_source[BOOK_CHAPTER_MAX], part_text[BOOK_CHAPTER_MAX];
    size_t parts;
    bool fallback, in_volume;
    heading_state_t layout, nav;
    mogo_result_t nav_error;
} index_scan_t;

static void index_line(index_scan_t *scan, book_txt_t *b, heading_line_t *line,
                       uint32_t source, uint32_t text) {
    if (line->overflow) {
        scan->layout.before_body = scan->nav.before_body = false;
        return;
    }
    if (!line->len) return;
    if (line->text[line->len - 1] == ' ') line->text[line->len - 1] = 0;
    if (!scan->fallback) {
        const char *title = distinct_heading(line, &scan->layout, NULL);
        if (title) {
            bool first = !b->count;
            if (!add(b, first ? 0 : source, title)) scan->fallback = true;
            else scan->chapter_text[b->count - 1] = first ? 0 : text;
        }
    }
    if (!scan->nav_error) {
        bool volume = false;
        const char *title = distinct_heading(line, &scan->nav, &volume);
        if (title) {
            scan->nav_error = add_navigation(b, source, text, scan->in_volume && !volume, title);
            if (volume) scan->in_volume = true;
        }
    }
}

static mogo_result_t finish_index(index_scan_t *scan, book_txt_t *b, bool *cacheable) {
    for (size_t i = 0; i < b->count; ++i) {
        uint32_t end = i + 1 < b->count ? b->entries[i + 1].offset : b->total;
        if (end - b->entries[i].offset > BOOK_CHAPTER_BYTES_MAX) scan->fallback = true;
    }
    const uint32_t *base = scan->chapter_text;
    if (scan->fallback || !b->count) {
        if (scan->parts > BOOK_CHAPTER_MAX) return MOGO_ERR_INVALID_SIZE;
        b->count = 0;
        for (size_t i = 0; i < scan->parts; ++i) add(b, scan->part_source[i], NULL);
        base = scan->part_text;
    }
    if (scan->nav_error == MOGO_ERR_NO_MEM) {
        clear_navigation(b);
        *cacheable = false;
    }
    size_t part = 0;
    for (size_t i = 0; i < b->nav_count; ++i) {
        book_txt_nav_t *row = &b->nav[i];
        while (part + 1 < b->count && b->entries[part + 1].offset <= row->part) ++part;
        row->part = (uint32_t)part;
        row->text_offset -= base[part];
    }
    if (navigation_matches_layout(b)) clear_navigation(b);
    return MOGO_OK;
}

// 正文行不可能再成为题头后，常见 UTF-8 汉字和单字节正文可按原字节推进。
// Once a line is known to be prose, advance common UTF-8 CJK and ASCII runs by their original widths.
static size_t skip_utf8_prose(reader_t *r, size_t limit) {
    size_t available = r->used - r->pos;
    if (available > limit) available = limit;
    const unsigned char *p = r->bytes + r->pos;
    size_t i = 0;
    while (i < available) {
        unsigned c = p[i];
        // 排除可能过长或编码代理项的 E0 和 ED；其余三字节只需验证两个续字节。
        // Leave E0 and ED (overlong or surrogate risk) to the decoder. Other three-byte leads need only two continuations.
        if (c >= 0xe1 && c <= 0xef && c != 0xed && available - i >= 3 &&
            (p[i + 1] & 0xc0u) == 0x80 && (p[i + 2] & 0xc0u) == 0x80) i += 3;
        else if (c > 0 && c < 0x80 && c != '\r' && c != '\n') ++i;
        else break;
    }
    r->pos += i;
    r->offset += i;
    return i;
}

static mogo_result_t index_book(reader_t *r, book_txt_t *b, bool *cacheable) {
    // 受分段数量与长度上限约束，三倍展开仍可用 32 位临时坐标。
    // Even a threefold expansion of every admissible segment fits 32-bit scan coordinates.
    if (b->total > BOOK_CHAPTER_MAX * BOOK_CHAPTER_BYTES_MAX) return MOGO_ERR_INVALID_SIZE;
    index_scan_t *scan = mogo_calloc(1, sizeof(*scan));
    if (!scan) return MOGO_ERR_NO_MEM;
    scan->parts = 1;
    heading_line_t line = {0};
    bool cr = false;
    uint32_t start = b->bom, line_text = 0, text = 0;
    book_txt_unit_t unit;
    while (next(r, b->total, &unit)) {
        uint32_t cp = unit.cp;
        // UTF-8 合法标量的宽度不变，NUL 和坏字节仍按 U+FFFD 计数。
        // Count NUL and malformed bytes as U+FFFD; valid UTF-8 scalars retain their width.
        text += !cp ? 3 : cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
        if (unit.extra) {
            char bytes[4];
            text += book_txt_utf8_encode(unit.extra, bytes);
        }
        if (cp == '\n' || cp == '\r') {
            if (!(cr && cp == '\n')) index_line(scan, b, &line, start, line_text);
            start = r->offset;
            line_text = text;
            clear_heading_line(&line);
        } else if (!line.overflow) {
            append_heading_char(&line, cp);
            if (unit.extra) append_heading_char(&line, unit.extra);
        }
        cr = cp == '\r';
        if (scan->parts <= BOOK_CHAPTER_MAX && r->offset < b->total) {
            uint32_t consumed = r->offset - scan->part_source[scan->parts - 1];
            if ((consumed >= PART_TARGET && cp == '\n') || consumed >= PART_HARD_LIMIT) {
                if (scan->parts < BOOK_CHAPTER_MAX) {
                    scan->part_source[scan->parts] = r->offset;
                    scan->part_text[scan->parts] = text;
                }
                ++scan->parts;
            } else if (line.overflow && r->encoding == BOOK_TXT_UTF8) {
                // 换行和触及硬上限的标量仍逐个判定，保持旧书位和目录偏移。
                // Process newlines and the scalar reaching the hard limit normally to preserve progress and TOC offsets.
                text += skip_utf8_prose(r, PART_HARD_LIMIT - consumed - 1);
            }
        }
    }
    index_line(scan, b, &line, start, line_text);
    mogo_result_t err = ferror(b->file) || r->offset != b->total ? MOGO_ERR_IO : finish_index(scan, b, cacheable);
    mogo_free(scan);
    return err;
}

enum { INDEX_MAGIC=0x3154584d, INDEX_VERSION=2 };
static uint32_t hash_bytes(const void *p,size_t len)
{
    return (uint32_t)mz_crc32(0,p,len);
}

static int64_t modified(const char *path)
{
    struct stat st;
    return stat(path,&st)==0 ? (int64_t)st.st_mtime : -1;
}

bool mogo_index_matches(const mogo_index_t *idx,const char *path,uint32_t total)
{
    return idx && idx->modified>=0 && idx->total==total && idx->path_hash==hash_bytes(path,strlen(path)) &&
           idx->modified==modified(path);
}

static size_t index_size(unsigned count)
{
    return sizeof(mogo_index_t)+count*sizeof(mogo_heading_t);
}

static uint32_t checksum(mogo_index_t *idx)
{
    uint32_t saved=idx->crc;
    idx->crc=0;
    uint32_t crc=hash_bytes(idx,index_size(idx->count));
    idx->crc=saved;
    return crc;
}

static bool valid(const mogo_index_t *idx)
{
    if (!idx->parts || idx->parts>MOGO_PARTS_MAX || idx->part_start[0] ||
        idx->bom>=idx->total || idx->encoding>BOOK_TXT_BIG5) return false;
    if (idx->bom && !((idx->bom==2 && book_txt_is_utf16(idx->encoding)) ||
                      (idx->bom==3 && idx->encoding==BOOK_TXT_UTF8))) return false;
    for (unsigned i=0;i<idx->parts;i++) {
        uint32_t a=idx->part_start[i],b=i+1<idx->parts?idx->part_start[i+1]:idx->total;
        if (a>=b || b-a>BOOK_CHAPTER_BYTES_MAX || (i && a<idx->bom) ||
            (book_txt_is_utf16(idx->encoding) && (a&1))) return false;
    }
    for (unsigned i=0;i<idx->count;i++) {
        const mogo_heading_t *h=idx->items+i;
        if (h->part>=idx->parts || !h->title[0] || !memchr(h->title,0,sizeof h->title) ||
            h->level>1 || (!i && h->level) || h->source<idx->bom || h->source>=idx->total ||
            (i && h->source<=idx->items[i-1].source) ||
            (book_txt_is_utf16(idx->encoding) && (h->source&1))) return false;
        uint32_t start=idx->part_start[h->part];
        uint32_t end=h->part+1<idx->parts?idx->part_start[h->part+1]:idx->total;
        if (h->source<start || h->source>=end || h->text_offset>=(end-start)*3) return false;
    }
    return true;
}

static bool cache_name(char name[96],const char *path,uint32_t hash)
{
#ifdef MOGO_HOST
    const char *folder=getenv("X7P_TEST_INDEX_DIR");
    if (!folder || !*folder) return false;
    (void)path;
#else
    if (strncmp(path,STORAGE_SD_ROOT "/",sizeof STORAGE_SD_ROOT)) return false;
    const char *folder=STORAGE_SD_ROOT "/.mogo-x7p/index";
#endif
    int n=snprintf(name,96,"%s/txt-%08lx.idx",folder,(unsigned long)hash);
    return n>0 && n<96;
}

static mogo_index_t *read_cache(const char *path,const char *name,uint32_t total,uint32_t sample)
{
    FILE *f=fopen(name,"rb");
    if (!f) return NULL;
    mogo_index_t *idx=NULL;
    long size=0;
    if (!fseek(f,0,SEEK_END) && (size=ftell(f))>=(long)index_size(1) &&
        (size_t)size<=index_size(MOGO_TOC_MAX) && !fseek(f,0,SEEK_SET)) idx=mogo_alloc(size);
    if (idx && (fread(idx,1,size,f)!=(size_t)size || idx->magic!=INDEX_MAGIC ||
        idx->version!=INDEX_VERSION || !idx->count || idx->count>MOGO_TOC_MAX ||
        index_size(idx->count)!=(size_t)size || idx->sample!=sample ||
        !mogo_index_matches(idx,path,total) || idx->crc!=checksum(idx) || !valid(idx))) {
        mogo_free(idx); idx=NULL;
    }
    fclose(f);
    return idx;
}

static void write_cache(const char *name,const mogo_index_t *idx)
{
    size_t n=index_size(idx->count);
#ifdef MOGO_HOST
    char tmp[104];
    snprintf(tmp,sizeof tmp,"%s.tmp",name);
    FILE *f=fopen(tmp,"wb");
    if (!f) return;
    bool ok=fwrite(idx,1,n,f)==n;
    if (fclose(f) || !ok || rename(tmp,name)) remove(tmp);
#else
    (void)storage_file_replace_session(name,idx,n,storage_card_session());
#endif
}

mogo_result_t mogo_txt_index(FILE *f,const char *path,uint32_t total,mogo_index_t **out)
{
    if (!total || total>BOOK_CHAPTER_MAX*BOOK_CHAPTER_BYTES_MAX) return MOGO_ERR_INVALID_SIZE;
    reader_t *r=mogo_calloc(1,sizeof *r);
    if (!r) return MOGO_ERR_NO_MEM;
    book_txt_t b={.file=f,.total=total};
    mogo_result_t result=MOGO_ERR_IO;
    char name[96];
    r->file=f;
    size_t n=total<READ_BLOCK+3?total:READ_BLOCK+3;
    if (fseek(f,0,SEEK_SET) || read_block(r,r->bytes,n)!=n) goto done;
    uint32_t sample=hash_bytes(r->bytes,n),hash=hash_bytes(path,strlen(path));
    int64_t stamp=modified(path);
    bool cacheable=stamp>=0 && cache_name(name,path,hash);
    // FAT timestamps have coarse resolution. Sample two additional regions
    // to catch equal-length replacements with an unchanged preface.
    if (cacheable && n<total) {
        size_t span=total-n<2048?total-n:2048;
        uint32_t starts[]={n+(total-n-span)/2,total-span};
        unsigned char *probe=mogo_alloc(span);
        if (!probe) cacheable=false;
        else {
            for (unsigned i=0;i<2;i++) {
                if (fseek(f,starts[i],SEEK_SET) || fread(probe,1,span,f)!=span) {
                    mogo_free(probe);
                    goto done;
                }
                sample=(uint32_t)mz_crc32(sample,probe,span);
            }
            mogo_free(probe);
            if (fseek(f,n,SEEK_SET)) goto done;
        }
    }
    if (cacheable && (*out=read_cache(path,name,total,sample))) {
        result=MOGO_OK;
        goto done;
    }
    r->encoding=b.encoding=book_txt_detect_encoding(r->bytes,n,READ_BLOCK,&b.bom);
    if (b.bom>=total) { result=MOGO_ERR_INVALID_SIZE; goto done; }
    r->used=n;
    r->pos=r->offset=b.bom;
    b.entries=mogo_calloc(BOOK_CHAPTER_MAX,sizeof *b.entries);
    if (!b.entries) { result=MOGO_ERR_NO_MEM; goto done; }
    result=index_book(r,&b,&cacheable);
    if (result!=MOGO_OK) goto done;
    unsigned count=b.nav_count?b.nav_count:b.count;
    mogo_index_t *idx=mogo_calloc(1,index_size(count));
    if (!idx) { result=MOGO_ERR_NO_MEM; goto done; }
    idx->magic=INDEX_MAGIC; idx->version=INDEX_VERSION; idx->path_hash=hash;
    idx->total=total; idx->modified=stamp; idx->sample=sample; idx->count=count;
    idx->parts=b.count; idx->encoding=b.encoding; idx->bom=b.bom;
    for (unsigned i=0;i<b.count;i++) idx->part_start[i]=b.entries[i].offset;
    if (b.nav_count) memcpy(idx->items,b.nav,count*sizeof *b.nav);
    else for (unsigned i=0;i<count;i++) {
        idx->items[i].part=i;
        idx->items[i].source=i?b.entries[i].offset:b.bom;
        copy_title(idx->items[i].title,MOGO_TITLE_BYTES,b.entries[i].title);
    }
    if (!valid(idx) || modified(path)!=stamp) {
        mogo_free(idx);
        result=MOGO_ERR_INVALID_RESPONSE;
        goto done;
    }
    if (cacheable) {
        idx->crc=checksum(idx);
        write_cache(name,idx);
    }
    *out=idx;
done:
    mogo_free(b.entries);
    clear_navigation(&b);
    mogo_free(r);
    return result;
}

unsigned mogo_txt_chapter(const mogo_index_t *idx,uint32_t offset)
{
    unsigned lo=0,hi=idx->count;
    while (lo+1<hi) {
        unsigned mid=(lo+hi)/2;
        if (idx->items[mid].source<=offset) lo=mid;
        else hi=mid;
    }
    return lo;
}

/* The nearest physical part starts on a decoder boundary, including GB18030
 * and Big5. Decode no more than one part instead of guessing from a trail byte. */
bool mogo_txt_boundary(const mogo_index_t *idx,FILE *f,uint32_t *offset,uint32_t lower,bool trim)
{
    if (*offset<idx->bom || *offset>=idx->total) return false;
    unsigned part=0;
    while (part+1<idx->parts && idx->part_start[part+1]<=*offset) ++part;
    uint32_t start=part?idx->part_start[part]:idx->bom;
    if (lower>start) start=lower;
    if (start==*offset) return true;
    uint32_t visible=start;
    reader_t *r=mogo_calloc(1,sizeof *r);
    if (!r) return false;
    r->file=f; r->encoding=idx->encoding; r->offset=start;
    bool ok=!fseek(f,start,SEEK_SET);
    book_txt_unit_t unit;
    uint32_t stop=idx->total-*offset>4?*offset+4:idx->total;
    while (ok && r->offset<=*offset) {
        start=r->offset;
        ok=next(r,stop,&unit);
        if (ok && unit.cp>32 && unit.cp!=0x3000 && unit.cp!=160) visible=start;
    }
    if (ok) *offset=trim?visible:start;
    mogo_free(r);
    return ok;
}
