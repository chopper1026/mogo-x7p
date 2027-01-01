// SPDX-FileCopyrightText: 2026 chopper1026
// SPDX-License-Identifier: GPL-3.0-only
// 中文：X7pro 阅读引擎桥接层：把 re_chapter/re_layout_h/re_layout_v/re_css/re_paint/re_footnote 接到原生画布。
// English: X7pro reader_engine bridge connecting re_chapter/re_layout_h/re_layout_v/re_css/re_paint/re_footnote to the native canvas.
#include "reader_engine_view.h"
#include "../../ui/native/tab_trace.h"
#include "../../ui/native/font_prefetch.h"
#include "ui_text.h"
#include "reader_paint.h"
#include "reader_resample.h"
#include "book/book_epub.h"
#include "cover/thumbnail.h"
#include "book/book_hyphen_en.h"
#include "book/palm_reader.h"
#include "reader_engine/re_html.h"
#include "reader_engine/re_zip.h"
#include "reader_engine/re_zip_archive.h"
#include "reader_engine/re_utf8_scalar.h"
#include "reader_engine/re_woff1.h"
#include "reader_engine/re_font_obfuscation.h"
#include "mogo_memory.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

enum {
    RE_VIEW_CHAPTER_BUDGET = 2560u * 1024u,
    RE_VIEW_NOTE_BUDGET    = 512u * 1024u,
    RE_VIEW_IMG_BYTES      = 3u * 1024u * 1024u,
    RE_VIEW_XHTML_LIMIT    = 1024u * 1024u,
    RE_VIEW_TXT_LIMIT      = 128u * 1024u,
};

static int clamp_i(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int min_i(int a, int b) { return a < b ? a : b; }
static int max_i(int a, int b) { return a > b ? a : b; }

static uint32_t fnv32(uint32_t h, const void *data, size_t n) {
    const uint8_t *p = data;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}
static uint64_t fnv64_str(const char *s) {
    uint64_t h = 14695981039346656037ULL;
    for (; s && *s; s++) h = (h ^ (uint8_t)*s) * 1099511628211ULL;
    return h ? h : 1u;
}

/* ---- 图像尺寸头探测 / Header-only JPEG/PNG/WebP dimension probe ---- */

static bool probe_png_dims(const uint8_t *d, size_t n, uint16_t *w, uint16_t *h) {
    static const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    if (n < 24 || memcmp(d, sig, 8) || memcmp(d + 12, "IHDR", 4)) return false;
    uint32_t pw = ((uint32_t)d[16] << 24) | ((uint32_t)d[17] << 16) | ((uint32_t)d[18] << 8) | d[19];
    uint32_t ph = ((uint32_t)d[20] << 24) | ((uint32_t)d[21] << 16) | ((uint32_t)d[22] << 8) | d[23];
    if (!pw || !ph || pw > 4096 || ph > 4096) return false;
    *w = (uint16_t)pw; *h = (uint16_t)ph;
    return true;
}

static bool probe_jpeg_dims(const uint8_t *d, size_t n, uint16_t *w, uint16_t *h) {
    if (n < 4 || d[0] != 0xff || d[1] != 0xd8) return false;
    size_t i = 2;
    while (i + 4 <= n) {
        if (d[i] != 0xff) { i++; continue; }
        while (i < n && d[i] == 0xff) i++;
        if (i >= n) break;
        uint8_t m = d[i++];
        if (m == 0xd9 || m == 0xda) break;
        if (m == 0x01 || (m >= 0xd0 && m <= 0xd7)) continue;
        if (i + 2 > n) break;
        uint16_t len = (uint16_t)((d[i] << 8) | d[i + 1]);
        if (len < 2 || i + len > n) break;
        if ((m >= 0xc0 && m <= 0xc3) || (m >= 0xc5 && m <= 0xc7) ||
            (m >= 0xc9 && m <= 0xcb) || (m >= 0xcd && m <= 0xcf)) {
            if (len < 7) return false;
            uint16_t ph = (uint16_t)((d[i + 3] << 8) | d[i + 4]);
            uint16_t pw = (uint16_t)((d[i + 5] << 8) | d[i + 6]);
            if (!pw || !ph || pw > 4096 || ph > 4096) return false;
            *w = pw; *h = ph;
            return true;
        }
        i += len;
    }
    return false;
}

static bool probe_image_dims(const uint8_t *d, size_t n, uint16_t *w, uint16_t *h) {
    return probe_png_dims(d, n, w, h) || probe_jpeg_dims(d, n, w, h) ||
           cover_webp_dimensions(d, n, w, h);
}

/* ---- 书源适配（在单次加载事务内短时打开，绝不跨帧持有句柄）/ Scoped re_doc adapters ---- */

typedef struct {
    const char *path;
    const mogo_page_source_t *src;
    reader_engine_t *eng;
    re_zip_archive_t *zip;
    char *palm_raw;
    size_t palm_len;
    mogo_palm_meta_t palm_meta;
    unsigned chapter;
    bool is_epub, is_txt, is_palm;
} scoped_doc_t;

static void txt_runs_push(reader_engine_t *eng, uint32_t utf8_off, uint32_t raw_off,
                          uint8_t utf8_step, uint8_t raw_step) {
    if (!eng || !utf8_step) return;
    if (eng->txt_run_count) {
        reader_txt_run_t *prev = &eng->txt_runs[eng->txt_run_count - 1];
        if (prev->utf8_step == utf8_step && prev->raw_step == raw_step &&
            (utf8_off - prev->utf8_off) % utf8_step == 0 &&
            prev->raw_off + ((utf8_off - prev->utf8_off) / utf8_step) * raw_step == raw_off) {
            return;
        }
    }
    if (eng->txt_run_count == eng->txt_run_cap) {
        uint32_t next_cap = eng->txt_run_cap ? eng->txt_run_cap * 2u : 64u;
        reader_txt_run_t *next = mogo_realloc(eng->txt_runs, next_cap * sizeof(*next));
        if (!next) return;
        eng->txt_runs = next;
        eng->txt_run_cap = next_cap;
    }
    eng->txt_runs[eng->txt_run_count++] = (reader_txt_run_t){
        utf8_off, raw_off, utf8_step, raw_step
    };
}

static uint32_t txt_utf8_to_raw(const reader_engine_t *eng, uint32_t utf8_off) {
    if (!eng->txt_run_count || !eng->txt_runs) return eng->chapter_start + utf8_off;
    uint32_t lo = 0, hi = eng->txt_run_count;
    while (lo + 1 < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (eng->txt_runs[mid].utf8_off <= utf8_off) lo = mid;
        else hi = mid;
    }
    const reader_txt_run_t *r = &eng->txt_runs[lo];
    uint32_t delta = utf8_off >= r->utf8_off ? utf8_off - r->utf8_off : 0;
    return eng->chapter_start + r->raw_off + (delta / r->utf8_step) * r->raw_step;
}

static size_t doc_count(const void *s) {
    const scoped_doc_t *d = s;
    if (d->is_epub && d->src->epub) return epub_spine_count(d->src->epub);
    if ((d->is_txt || d->is_palm) && d->src->index) return d->src->index->count;
    return 1;
}

static const char *doc_path(const void *s, size_t fragment) {
    const scoped_doc_t *d = s;
    if (d->is_epub && d->zip && d->src->epub)
        return epub_entry(d->src->epub, d->zip, (unsigned)fragment);
    return NULL;
}

static uint32_t doc_offset(const void *s, size_t fragment) {
    const scoped_doc_t *d = s;
    if ((d->is_txt || d->is_palm) && d->src->index && fragment < d->src->index->count)
        return d->src->index->items[fragment].source;
    return 0;
}

static uint32_t doc_total(const void *s) {
    const scoped_doc_t *d = s;
    if (d->is_palm && d->src && d->src->index && d->src->index->total)
        return d->src->index->total;
    return d->src ? d->src->source_size : 0;
}

static re_fragment_kind_t doc_kind(const void *s) {
    const scoped_doc_t *d = s;
    if (d->is_epub) return RE_FRAGMENT_HTML_DETECT;
    if (d->is_palm) return RE_FRAGMENT_HTML_UTF8;
    return RE_FRAGMENT_TEXT_UTF8;
}

static mogo_result_t stream_txt_segment(const scoped_doc_t *d, size_t fragment,
                                        re_doc_sink_fn sink, void *ctx) {
    if (!d->src || !d->src->index || fragment >= d->src->index->count) return MOGO_ERR_INVALID_ARG;
    const mogo_index_t *idx = d->src->index;
    uint32_t start = fragment ? idx->items[fragment].source : idx->bom;
    uint32_t end = fragment + 1 < idx->count ? idx->items[fragment + 1].source : idx->total;
    if (end <= start) return MOGO_ERR_INVALID_SIZE;
    if (end - start > RE_VIEW_TXT_LIMIT) end = start + RE_VIEW_TXT_LIMIT;
    size_t raw_len = end - start;
    uint8_t *raw = mogo_alloc(raw_len);
    if (!raw) return MOGO_ERR_NO_MEM;
    FILE *f = fopen(d->path, "rb");
    bool ok = f && !fseek(f, (long)start, SEEK_SET) && fread(raw, 1, raw_len, f) == raw_len && !ferror(f);
    if (f) fclose(f);
    if (!ok) { mogo_free(raw); return MOGO_ERR_IO; }
    if (d->eng) d->eng->txt_run_count = 0;
    if (idx->encoding == BOOK_TXT_UTF8) {
        mogo_result_t err = sink(ctx, raw, raw_len);
        mogo_free(raw);
        return err;
    }
    uint8_t out[1024];
    size_t used = 0;
    uint32_t utf8_total = 0;
    mogo_result_t err = MOGO_OK;
    for (size_t i = 0; i < raw_len && err == MOGO_OK;) {
        book_txt_unit_t u = {0};
        size_t step = book_txt_decode(idx->encoding, raw + i, raw_len - i, &u);
        if (!step || step > raw_len - i) break;
        if (used + 8 > sizeof(out)) {
            err = sink(ctx, out, used);
            used = 0;
            if (err != MOGO_OK) break;
        }
        size_t enc = book_txt_utf8_encode(u.cp, (char *)out + used);
        if (u.extra) enc += book_txt_utf8_encode(u.extra, (char *)out + used + enc);
        if (d->eng) txt_runs_push(d->eng, utf8_total, (uint32_t)i, (uint8_t)enc, (uint8_t)step);
        used += enc;
        utf8_total += (uint32_t)enc;
        i += step;
    }
    if (d->eng) txt_runs_push(d->eng, utf8_total, (uint32_t)raw_len, 1, 1);
    if (err == MOGO_OK && used) err = sink(ctx, out, used);
    mogo_free(raw);
    return err;
}

static mogo_result_t palm_stream_head_styles(const char *html, size_t limit,
                                             re_doc_sink_fn sink, void *ctx) {
    /* Preserve <link> and <style> declarations from <head> when streaming sliced chapters > 0. */
    if (!html || !limit) return MOGO_OK;
    if (limit > 32768u) limit = 32768u;
    const char *head_end = NULL;
    for (size_t i = 0; i + 7u <= limit; i++) {
        if (html[i] == '<' && !strncasecmp(html + i, "</head>", 7)) {
            head_end = html + i + 7u;
            break;
        }
        if (html[i] == '<' && i + 5u <= limit && !strncasecmp(html + i, "<body", 5) &&
            (html[i + 5u] == '>' || (unsigned char)html[i + 5u] <= ' ')) {
            head_end = html + i;
            break;
        }
    }
    if (!head_end) return MOGO_OK;
    bool emitted = false;
    const char *p = html;
    mogo_result_t err = MOGO_OK;
    while (p < head_end && err == MOGO_OK) {
        const char *lt = memchr(p, '<', (size_t)(head_end - p));
        if (!lt) break;
        if (head_end - lt >= 5 && !strncasecmp(lt, "<link", 5) &&
            ((unsigned char)lt[5] <= ' ' || lt[5] == '/' || lt[5] == '>')) {
            const char *gt = memchr(lt, '>', (size_t)(head_end - lt));
            if (!gt) break;
            if (!emitted) { err = sink(ctx, (const uint8_t *)"<head>", 6); emitted = true; }
            if (err == MOGO_OK) err = sink(ctx, (const uint8_t *)lt, (size_t)(gt - lt + 1));
            p = gt + 1;
            continue;
        }
        if (head_end - lt >= 6 && !strncasecmp(lt, "<style", 6) &&
            ((unsigned char)lt[6] <= ' ' || lt[6] == '>')) {
            const char *close = NULL;
            for (const char *q = lt + 6; q + 8 <= head_end; q++) {
                if (*q == '<' && !strncasecmp(q, "</style>", 8)) { close = q + 8; break; }
            }
            if (!close) break;
            if (!emitted) { err = sink(ctx, (const uint8_t *)"<head>", 6); emitted = true; }
            if (err == MOGO_OK) err = sink(ctx, (const uint8_t *)lt, (size_t)(close - lt));
            p = close;
            continue;
        }
        p = lt + 1;
    }
    if (emitted && err == MOGO_OK) err = sink(ctx, (const uint8_t *)"</head>", 7);
    return err;
}

static mogo_result_t doc_stream(void *s, size_t fragment, re_doc_sink_fn sink, void *ctx) {
    scoped_doc_t *d = s;
    if (d->is_epub) {
        if (!d->zip || !d->src->epub) return MOGO_ERR_INVALID_STATE;
        const char *entry = epub_entry(d->src->epub, d->zip, (unsigned)fragment);
        if (!entry) return MOGO_ERR_NOT_FOUND;
        int id = re_zip_find_compat(d->zip, entry);
        if (id < 0) return MOGO_ERR_NOT_FOUND;
        size_t n = re_zip_entry_size(d->zip, id);
        if (!n || n > RE_VIEW_XHTML_LIMIT) return MOGO_ERR_INVALID_SIZE;
        uint8_t *buf = mogo_alloc(n);
        if (!buf) return MOGO_ERR_NO_MEM;
        mogo_result_t err = re_zip_extract(d->zip, id, buf, n);
        if (err == MOGO_OK) err = sink(ctx, buf, n);
        mogo_free(buf);
        return err;
    }
    if (d->is_palm) {
        if (!d->palm_raw) {
            mogo_result_t err = mogo_palm_load(d->path, &d->palm_raw, &d->palm_len, &d->palm_meta);
            if (err != MOGO_OK) return err;
        }
        if (!d->palm_len) return MOGO_ERR_INVALID_SIZE;
        size_t start = 0, end = d->palm_len;
        if (d->src->index && fragment < d->src->index->count) {
            start = d->src->index->items[fragment].source;
            end = fragment + 1 < d->src->index->count ? d->src->index->items[fragment + 1].source : d->palm_len;
            if (end <= start || end > d->palm_len) { start = 0; end = d->palm_len; }
        }
        if (start > 0) {
            mogo_result_t herr = palm_stream_head_styles(d->palm_raw, start, sink, ctx);
            if (herr != MOGO_OK) return herr;
        }
        return sink(ctx, (const uint8_t *)d->palm_raw + start, end - start);
    }
    return stream_txt_segment(d, fragment, sink, ctx);
}

static int palm_href_record(const scoped_doc_t *d, const char *href) {
    if (!d || !d->is_palm || !href || !*href) return -1;
    if (!strncmp(href, "mobi-", 5)) {
        uint32_t rec = 0;
        const char *p = href + 5;
        if (!*p) return -1;
        while (*p >= '0' && *p <= '9') {
            if (rec > 65536u) return -1;
            rec = rec * 10u + (uint32_t)(*p++ - '0');
        }
        return !*p && rec < d->palm_meta.record_count ? (int)rec : -1;
    }
    return mogo_palm_image_record(&d->palm_meta, href, strlen(href));
}

static int doc_image_record(const void *s, const char *index, size_t len) {
    const scoped_doc_t *d = s;
    if (!d || !d->is_palm) return -1;
    return mogo_palm_image_record(&d->palm_meta, index, len);
}

static int epub_resource_id(const scoped_doc_t *d, size_t fragment, const char *href) {
    const char *base = doc_path(d, fragment);
    char resolved[RE_ZIP_PATH_CAP];
    if (!base || !href || !*href || !re_zip_path_resolve(base, href, resolved)) return -1;
    return re_zip_find_compat(d->zip, resolved);
}

static mogo_result_t epub_resource_read(const scoped_doc_t *d, size_t fragment, const char *href,
                                        size_t limit, uint8_t **buf, size_t *len) {
    int id = epub_resource_id(d, fragment, href);
    if (id < 0) return MOGO_ERR_NOT_FOUND;
    size_t n = re_zip_entry_size(d->zip, id);
    if (!n || n > limit) return MOGO_ERR_INVALID_SIZE;
    *buf = mogo_alloc(n);
    if (!*buf) return MOGO_ERR_NO_MEM;
    *len = n;
    return re_zip_extract(d->zip, id, *buf, n);
}

static mogo_result_t doc_resource(void *s, size_t fragment, const char *href, size_t limit,
                                  re_doc_sink_fn sink, void *ctx) {
    scoped_doc_t *d = s;
    if (d->is_palm) {
        int flow = href ? mogo_palm_flow_index(&d->palm_meta, href, strlen(href)) : -1;
        if (flow > 0) {
            if (!d->palm_raw || !d->palm_meta.flows) return MOGO_ERR_NOT_FOUND;
            uint32_t fs = d->palm_meta.flows[flow].start;
            uint32_t fe = d->palm_meta.flows[flow].end;
            if (fe < fs || fe > d->palm_meta.stream_len) return MOGO_ERR_INVALID_SIZE;
            size_t flen = (size_t)(fe - fs);
            if (!flen) return MOGO_OK;
            if (flen > limit) return MOGO_ERR_INVALID_SIZE;
            char *rewritten = NULL;
            size_t rlen = 0;
            mogo_result_t rerr = mogo_palm_rewrite_css(&d->palm_meta, d->palm_raw + fs, flen,
                                                       limit, &rewritten, &rlen);
            if (rerr != MOGO_OK) return rerr;
            mogo_result_t serr = rlen ? sink(ctx, (const uint8_t *)rewritten, rlen) : MOGO_OK;
            mogo_free(rewritten);
            return serr;
        }
        int rec = palm_href_record(d, href);
        if (rec < 0) return MOGO_ERR_NOT_FOUND;
        uint8_t *buf = NULL;
        size_t n = 0;
        mogo_result_t err = mogo_palm_record_read(d->path, (uint32_t)rec, limit, &buf, &n);
        if (err == MOGO_OK) err = sink(ctx, buf, n);
        mogo_free(buf);
        return err;
    }
    uint8_t *buf = NULL;
    size_t n = 0;
    mogo_result_t err = epub_resource_read(d, fragment, href, limit, &buf, &n);
    if (err == MOGO_OK) err = sink(ctx, buf, n);
    mogo_free(buf);
    return err;
}

static size_t doc_resource_size(void *s, size_t fragment, const char *href) {
    const scoped_doc_t *d = s;
    if (d->is_palm) {
        if (href && mogo_palm_flow_index(&d->palm_meta, href, strlen(href)) > 0)
            return SIZE_MAX;
        int rec = palm_href_record(d, href);
        return rec < 0 ? SIZE_MAX : mogo_palm_record_size(d->path, (uint32_t)rec);
    }
    int id = epub_resource_id(d, fragment, href);
    return id < 0 ? SIZE_MAX : re_zip_entry_size(d->zip, id);
}

static const re_doc_ops_t k_doc_ops = {
    .count = doc_count,
    .path = doc_path,
    .offset = doc_offset,
    .total = doc_total,
    .kind = doc_kind,
    .stream = doc_stream,
    .resource = doc_resource,
    .resource_size = doc_resource_size,
    .image_record = doc_image_record,
};

static bool scoped_open(scoped_doc_t *sd, const char *path, const mogo_page_source_t *src,
                        reader_engine_t *eng, re_doc_t *out) {
    memset(sd, 0, sizeof(*sd));
    if (!path || !*path || !src) return false;
    sd->path = path;
    sd->src = src;
    sd->eng = eng;
    sd->palm_meta.first_image = UINT32_MAX;
    const char *ext = strrchr(path, '.');
    sd->is_epub = src->epub != NULL || (ext && !strcasecmp(ext, ".epub"));
    sd->is_palm = ext && (!strcasecmp(ext, ".mobi") || !strcasecmp(ext, ".azw3"));
    sd->is_txt = !sd->is_epub && !sd->is_palm;
    if (sd->is_epub) {
        re_zip_epub_open_mode_t mode;
        if (re_zip_open_epub(path, &sd->zip, &mode, NULL, NULL) != MOGO_OK) return false;
    } else if (sd->is_palm) {
        if (mogo_palm_load(path, &sd->palm_raw, &sd->palm_len, &sd->palm_meta) != MOGO_OK) return false;
    }
    *out = (re_doc_t){
        .ops = &k_doc_ops,
        .state = sd,
        .format = sd->is_epub ? RE_DOC_EPUB
                : sd->is_palm ? (sd->palm_meta.is_kf8 ? RE_DOC_KF8 : RE_DOC_MOBI6)
                : RE_DOC_TXT,
    };
    return true;
}

static void scoped_close(scoped_doc_t *sd) {
    if (sd->zip) re_zip_close(sd->zip);
    mogo_free(sd->palm_raw);
    mogo_palm_meta_free(&sd->palm_meta);
    memset(sd, 0, sizeof(*sd));
}

/* ---- EPUB 内嵌字体（@font-face / WOFF1 / IDPF·Adobe 反混淆）/ EPUB embedded fonts ---- */

typedef struct {
    char uri[RE_ZIP_PATH_CAP];
    re_font_method_t method;
} enc_font_t;

typedef struct {
    re_font_keys_t keys;
    enc_font_t items[16];
    unsigned count;
} epub_font_enc_t;

static bool xml_attr_extract(const char *s, const char *end, const char *attr,
                             char *out, size_t cap) {
    size_t alen = strlen(attr);
    for (const char *p = s; p + alen + 2 < end; p++) {
        if ((p == s || (unsigned char)p[-1] <= ' ') &&
            !strncasecmp(p, attr, alen) && p[alen] == '=') {
            const char *v = p + alen + 1;
            if (v >= end) return false;
            char q = (*v == '"' || *v == '\'') ? *v++ : 0;
            const char *a = v;
            while (v < end && (q ? *v != q : (unsigned char)*v > ' ' && *v != '>' && *v != '/')) v++;
            size_t n = (size_t)(v - a);
            if (!n || n >= cap) return false;
            memcpy(out, a, n);
            out[n] = 0;
            return true;
        }
    }
    return false;
}

static void epub_load_font_keys(re_zip_archive_t *zip, epub_font_enc_t *enc) {
    memset(enc, 0, sizeof(*enc));
    int cid = re_zip_find_compat(zip, "META-INF/container.xml");
    char opf_path[RE_ZIP_PATH_CAP] = {0};
    if (cid >= 0) {
        size_t n = re_zip_entry_size(zip, cid);
        if (n > 0 && n <= 32768u) {
            char *buf = mogo_alloc(n + 1);
            if (buf && re_zip_extract(zip, cid, buf, n) == MOGO_OK) {
                buf[n] = 0;
                (void)xml_attr_extract(buf, buf + n, "full-path", opf_path, sizeof(opf_path));
            }
            mogo_free(buf);
        }
    }
    if (*opf_path) {
        int oid = re_zip_find_compat(zip, opf_path);
        size_t n = oid >= 0 ? re_zip_entry_size(zip, oid) : 0;
        if (n > 0 && n <= 256u * 1024u) {
            char *opf = mogo_alloc(n + 1);
            if (opf && re_zip_extract(zip, oid, opf, n) == MOGO_OK) {
                opf[n] = 0;
                const char *p = opf;
                while ((p = strstr(p, "identifier")) != NULL) {
                    const char *gt = strchr(p, '>');
                    if (!gt) break;
                    const char *lt = strchr(gt + 1, '<');
                    if (!lt) break;
                    char id[256];
                    size_t used = 0;
                    for (const char *c = gt + 1; c < lt && used + 1 < sizeof(id); c++) {
                        if ((unsigned char)*c > ' ') id[used++] = *c;
                    }
                    id[used] = 0;
                    if (used) {
                        if (!enc->keys.has_idpf) re_font_idpf_key(&enc->keys, id);
                        if (!enc->keys.has_adobe) (void)re_font_adobe_key(&enc->keys, id);
                    }
                    p = lt + 1;
                }
            }
            mogo_free(opf);
        }
    }
    int eid = re_zip_find_compat(zip, "META-INF/encryption.xml");
    if (eid >= 0) {
        size_t n = re_zip_entry_size(zip, eid);
        if (n > 0 && n <= 65536u) {
            char *xml = mogo_alloc(n + 1);
            if (xml && re_zip_extract(zip, eid, xml, n) == MOGO_OK) {
                xml[n] = 0;
                const char *p = xml;
                while (enc->count < 16 && (p = strstr(p, "EncryptedData")) != NULL) {
                    const char *end = strstr(p + 13, "EncryptedData");
                    if (!end) end = xml + n;
                    char alg[128] = {0}, uri[RE_ZIP_PATH_CAP] = {0};
                    if (xml_attr_extract(p, end, "Algorithm", alg, sizeof(alg)) &&
                        xml_attr_extract(p, end, "URI", uri, sizeof(uri))) {
                        re_font_method_t m = RE_FONT_PROTECTED;
                        if (strstr(alg, "idpf.org/2008/embedding")) m = RE_FONT_IDPF;
                        else if (strstr(alg, "ns.adobe.com/pdf/enc#RC")) m = RE_FONT_ADOBE;
                        snprintf(enc->items[enc->count].uri, sizeof(enc->items[0].uri), "%s", uri);
                        enc->items[enc->count].method = m;
                        enc->count++;
                    }
                    p = end + (end < xml + n ? 13 : 0);
                }
            }
            mogo_free(xml);
        }
    }
}

static re_font_method_t epub_font_method(const epub_font_enc_t *enc, const char *path) {
    for (unsigned i = 0; i < enc->count; i++) {
        if (!strcmp(enc->items[i].uri, path)) return enc->items[i].method;
    }
    return RE_FONT_PLAIN;
}

static void epub_try_register_font(re_zip_archive_t *zip, const epub_font_enc_t *enc,
                                   uint32_t family_key, const char *base_path, const char *href) {
    if (!family_key || !href || !*href || ui_text_book_font_count() >= 3) return;
    char resolved[RE_ZIP_PATH_CAP];
    if (!re_zip_path_resolve(base_path ? base_path : "", href, resolved)) return;
    /* Strip query/fragment suffix if any. */
    for (char *q = resolved; *q; q++) {
        if (*q == '?' || *q == '#') { *q = 0; break; }
    }
    const char *ext = strrchr(resolved, '.');
    if (ext && (!strcasecmp(ext, ".woff2") || !strcasecmp(ext, ".eot") || !strcasecmp(ext, ".svg")))
        return;
    re_font_method_t method = epub_font_method(enc, resolved);
    if (method == RE_FONT_PROTECTED) return;
    int id = re_zip_find_compat(zip, resolved);
    if (id < 0) return;
    size_t n = re_zip_entry_size(zip, id);
    if (n < 12 || n > 512u * 1024u) return;
    uint8_t *raw = mogo_alloc(n);
    if (!raw) return;
    if (re_zip_extract(zip, id, raw, n) != MOGO_OK) { mogo_free(raw); return; }
    if (method == RE_FONT_IDPF || method == RE_FONT_ADOBE) {
        if (!re_font_unwrap(&enc->keys, method, raw, n)) { mogo_free(raw); return; }
    }
    if (n >= 4 && !memcmp(raw, "wOFF", 4)) {
        size_t sfnt_len = 0;
        if (re_woff1_size(raw, n, 512u * 1024u, &sfnt_len) == MOGO_OK && sfnt_len >= 12) {
            uint8_t *sfnt = mogo_alloc(sfnt_len);
            if (sfnt) {
                if (re_woff1_unpack(raw, n, sfnt, sfnt_len, RE_ARENA_READER_RESERVE) == MOGO_OK)
                    (void)ui_text_book_font_add(family_key, sfnt, sfnt_len);
                mogo_free(sfnt);
            }
        }
    } else {
        (void)ui_text_book_font_add(family_key, raw, n);
    }
    mogo_free(raw);
}

static void epub_scan_font_face_css(re_zip_archive_t *zip, const epub_font_enc_t *enc,
                                    const char *base_path, const char *css, size_t len) {
    const char *p = css, *end = css + len;
    while (p < end && ui_text_book_font_count() < 3) {
        if (*p == '@' && p + 10 <= end && !strncasecmp(p, "@font-face", 10)) {
            const char *open = memchr(p + 10, '{', (size_t)(end - (p + 10)));
            if (!open) break;
            const char *close = memchr(open + 1, '}', (size_t)(end - (open + 1)));
            if (!close) break;
            char fam[96] = {0}, url[RE_ZIP_PATH_CAP] = {0};
            for (const char *q = open + 1; q < close;) {
                while (q < close && ((unsigned char)*q <= ' ' || *q == ';')) q++;
                const char *colon = memchr(q, ':', (size_t)(close - q));
                if (!colon) break;
                const char *semi = memchr(colon + 1, ';', (size_t)(close - (colon + 1)));
                if (!semi) semi = close;
                size_t klen = (size_t)(colon - q);
                while (klen && (unsigned char)q[klen - 1] <= ' ') klen--;
                const char *v = colon + 1, *ve = semi;
                while (v < ve && (unsigned char)*v <= ' ') v++;
                while (ve > v && (unsigned char)ve[-1] <= ' ') ve--;
                if (klen == 11 && !strncasecmp(q, "font-family", 11)) {
                    if (ve - v >= 2 && (*v == '"' || *v == '\'')) { v++; ve--; }
                    size_t fl = (size_t)(ve - v);
                    if (fl && fl < sizeof(fam)) { memcpy(fam, v, fl); fam[fl] = 0; }
                } else if (klen == 3 && !strncasecmp(q, "src", 3)) {
                    for (const char *u = v; u + 4 < ve; u++) {
                        if (!strncasecmp(u, "url(", 4)) {
                            const char *ua = u + 4;
                            while (ua < ve && (unsigned char)*ua <= ' ') ua++;
                            char qq = (ua < ve && (*ua == '"' || *ua == '\'')) ? *ua++ : 0;
                            const char *ub = ua;
                            while (ub < ve && (qq ? *ub != qq : *ub != ')' && (unsigned char)*ub > ' ')) ub++;
                            size_t ul = (size_t)(ub - ua);
                            if (ul && ul < sizeof(url)) {
                                memcpy(url, ua, ul);
                                url[ul] = 0;
                                break;
                            }
                        }
                    }
                }
                q = semi + 1;
            }
            if (*fam && *url) {
                uint32_t key = re_css_family_key(fam, strlen(fam));
                epub_try_register_font(zip, enc, key, base_path, url);
            }
            p = close + 1;
        } else {
            p++;
        }
    }
}

static void epub_load_embedded_fonts(reader_engine_t *eng, const scoped_doc_t *sd,
                                     uint16_t fragment, bool enabled) {
    if (!enabled || !sd->is_epub || !sd->zip || !sd->src->epub) {
        if (eng->book_fonts_loaded || ui_text_book_font_count()) {
            ui_text_book_fonts_clear();
            eng->book_fonts_loaded = false;
            eng->book_fonts_path[0] = 0;
        }
        eng->book_fonts_enabled = false;
        return;
    }
    eng->book_fonts_enabled = true;
    if (eng->book_fonts_loaded && !strcmp(eng->book_fonts_path, sd->path)) return;
    ui_text_book_fonts_clear();
    eng->book_fonts_loaded = true;
    snprintf(eng->book_fonts_path, sizeof(eng->book_fonts_path), "%s", sd->path);

    const char *chap_path = epub_entry(sd->src->epub, sd->zip, fragment);
    if (!chap_path) return;
    int id = re_zip_find_compat(sd->zip, chap_path);
    if (id < 0) return;
    size_t n = re_zip_entry_size(sd->zip, id);
    if (!n || n > RE_VIEW_XHTML_LIMIT) return;
    char *xhtml = mogo_alloc(n + 1);
    if (!xhtml) return;
    if (re_zip_extract(sd->zip, id, xhtml, n) != MOGO_OK) { mogo_free(xhtml); return; }
    xhtml[n] = 0;

    epub_font_enc_t enc;
    epub_load_font_keys(sd->zip, &enc);

    /* 1. Scan inline <style> blocks inside the chapter. */
    const char *p = xhtml;
    while ((p = strstr(p, "<style")) != NULL && ui_text_book_font_count() < 3) {
        const char *gt = strchr(p, '>');
        if (!gt) break;
        const char *end_tag = strstr(gt + 1, "</style");
        if (!end_tag) break;
        epub_scan_font_face_css(sd->zip, &enc, chap_path, gt + 1, (size_t)(end_tag - (gt + 1)));
        p = end_tag + 7;
    }
    /* 2. Scan linked stylesheets (<link ... href="...">). */
    p = xhtml;
    while ((p = strstr(p, "<link")) != NULL && ui_text_book_font_count() < 3) {
        const char *gt = strchr(p, '>');
        if (!gt) break;
        char href[RE_ZIP_PATH_CAP] = {0};
        if (xml_attr_extract(p, gt, "href", href, sizeof(href))) {
            char css_path[RE_ZIP_PATH_CAP];
            if (re_zip_path_resolve(chap_path, href, css_path)) {
                int cid = re_zip_find_compat(sd->zip, css_path);
                size_t cn = cid >= 0 ? re_zip_entry_size(sd->zip, cid) : 0;
                if (cn > 0 && cn <= 128u * 1024u) {
                    char *css = mogo_alloc(cn + 1);
                    if (css && re_zip_extract(sd->zip, cid, css, cn) == MOGO_OK) {
                        css[cn] = 0;
                        epub_scan_font_face_css(sd->zip, &enc, css_path, css, cn);
                    }
                    mogo_free(css);
                }
            }
        }
        p = gt + 1;
    }
    mogo_free(xhtml);
}

/* ---- 字形度量与竖排字符分类 / Font metrics and vertical glyph rules ---- */

typedef struct {
    int tracking;
    bool book_fonts;
    const re_doc_t *doc;
    uint16_t fragment;
    int image_entry_plus_one;
    uint16_t image_w,image_h;
} metrics_ctx_t;

static int style_px(const re_style_t *s) {
    int px = re_css_pixels(s->value[RE_CSS_FONT_SIZE], 16, 16, 0, 16);
    return clamp_i(px, 12, 128);
}

static bool vertical_rotate_cp(uint32_t cp) {
    if (cp >= 0x20 && cp <= 0x7e) return true;
    switch (cp) {
        case 0x2014: case 0x2026: case 0x3008: case 0x3009:
        case 0x300a: case 0x300b: case 0x300c: case 0x300d:
        case 0x300e: case 0x300f: case 0x3010: case 0x3011:
        case 0x3014: case 0x3015: case 0xff08: case 0xff09:
        case 0xff3b: case 0xff3d: case 0xff5b: case 0xff5d:
        case 0xff5e: case 0x201c: case 0x201d: case 0x2018: case 0x2019:
            return true;
        default: return false;
    }
}

static re_glyph_metrics_t engine_glyph(void *ctx, const re_style_t *s, uint32_t cp) {
    if (!s) return (re_glyph_metrics_t){0};
    const metrics_ctx_t *mc = ctx;
    int px = style_px(s);
    ui_glyph_metrics_t m = {0};
    if (mc && mc->book_fonts && s->value[RE_CSS_FONT_FAMILY])
        ui_text_book_font_select((uint32_t)s->value[RE_CSS_FONT_FAMILY]);
    ui_text_glyph_styled(NULL, 0, 0, cp, (unsigned)px, 0, 15, true, 0, 0, &m);
    if (mc && mc->book_fonts && s->value[RE_CSS_FONT_FAMILY])
        ui_text_book_font_select(0u);
    int adv = m.advance + (mc ? mc->tracking : 0);
    if (adv < 1) adv = 1;
    return (re_glyph_metrics_t){
        (uint16_t)clamp_i(adv, 1, 4096),
        (uint16_t)clamp_i(m.ascent > 0 ? m.ascent : px * 4 / 5, 1, 4096),
        (uint16_t)clamp_i(m.descent > 0 ? m.descent : px / 5, 0, 4096),
    };
}

static bool engine_h_ink(void *ctx, const re_style_t *s, uint32_t cp, int edges[2]) {
    const metrics_ctx_t *mc = ctx;
    if (!s || s->value[RE_CSS_FONT_ITALIC]) return false;
    int px = style_px(s);
    ui_glyph_metrics_t m = {0};
    if (mc && mc->book_fonts && s->value[RE_CSS_FONT_FAMILY])
        ui_text_book_font_select((uint32_t)s->value[RE_CSS_FONT_FAMILY]);
    ui_text_glyph_styled(NULL, 0, 0, cp, (unsigned)px, 0, 15, true, 0, 0, &m);
    if (mc && mc->book_fonts && s->value[RE_CSS_FONT_FAMILY])
        ui_text_book_font_select(0u);
    if (m.ink.right <= m.ink.left) return false;
    edges[0] = m.ink.left;
    edges[1] = m.ink.right;
    return true;
}

static uint16_t engine_v_advance(void *ctx, const re_style_t *s, uint32_t cp) {
    if (!s) return 0;
    const metrics_ctx_t *mc = ctx;
    int px = style_px(s);
    int adv = px;
    if (vertical_rotate_cp(cp)) {
        ui_glyph_metrics_t m = {0};
        if (mc && mc->book_fonts && s->value[RE_CSS_FONT_FAMILY])
            ui_text_book_font_select((uint32_t)s->value[RE_CSS_FONT_FAMILY]);
        ui_text_glyph_styled(NULL, 0, 0, cp, (unsigned)px, 0, 15, true, 0, 0, &m);
        if (mc && mc->book_fonts && s->value[RE_CSS_FONT_FAMILY])
            ui_text_book_font_select(0u);
        adv = m.advance > 0 ? m.advance : px / 2;
    }
    adv += (mc ? mc->tracking : 0);
    return (uint16_t)clamp_i(adv, 1, 4096);
}

static uint16_t engine_v_ink(void *ctx, const re_style_t *s, uint32_t cp) {
    (void)ctx; (void)cp;
    return s ? (uint16_t)style_px(s) : 0;
}

typedef struct { uint8_t *buf; size_t len, cap; } probe_buf_t;
static mogo_result_t collect_probe(void *ctx, const uint8_t *bytes, size_t len) {
    probe_buf_t *pb = ctx;
    if (pb->len >= pb->cap) return MOGO_OK;
    size_t take = len < pb->cap - pb->len ? len : pb->cap - pb->len;
    memcpy(pb->buf + pb->len, bytes, take);
    pb->len += take;
    return MOGO_OK;
}

static bool engine_image_dims(void *ctx, uint32_t node, const re_dom_image_t *pic,
                              uint16_t *w, uint16_t *h) {
    (void)node;
    metrics_ctx_t *mc = ctx;
    if (!mc || !mc->doc || !pic || !pic->src || !*pic->src) return false;
    uint8_t header[4096];
    /* Only layout uses the prefix. Decoding still requires a complete, CRC-checked entry. */
    if (mc->doc->format == RE_DOC_EPUB && mc->doc->ops == &k_doc_ops) {
        const scoped_doc_t *sd = mc->doc->state;
        int id = epub_resource_id(sd, mc->fragment, pic->src);
        if (id < 0) return false;
        if (mc->image_entry_plus_one==id+1) {
            *w=mc->image_w;
            *h=mc->image_h;
            return true;
        }
        size_t n = re_zip_entry_size(sd->zip, id);
        if (!n || n > RE_VIEW_IMG_BYTES) return false;
        if (n > sizeof(header)) n = sizeof(header);
        if (re_zip_extract_prefix(sd->zip,id,header,n)!=MOGO_OK || !probe_image_dims(header,n,w,h)) return false;
        mc->image_entry_plus_one=id+1;
        mc->image_w=*w;
        mc->image_h=*h;
        return true;
    }
    probe_buf_t pb = { header, 0, sizeof(header) };
    if (re_doc_stream_resource(mc->doc, mc->fragment, pic->src, RE_VIEW_IMG_BYTES,
                               collect_probe, &pb) != MOGO_OK)
        return false;
    return probe_image_dims(header, pb.len, w, h);
}

/* ---- 排版参数构造 / Build re_chapter_options_t from X7pro format ---- */

static uint8_t map_heading_theme(unsigned style) {
    switch (style) {
        case READER_TITLE_EMBLEM:  return RE_HEADING_EMBLEM;
        case READER_TITLE_FRAME:   return RE_HEADING_FRAME;
        case READER_TITLE_MARK:    return RE_HEADING_MARK;
        case READER_TITLE_PLAIN:   return RE_HEADING_PLAIN;
        case READER_TITLE_DIAMOND: return RE_HEADING_DIAMOND;
        default:                   return RE_HEADING_BOOK;
    }
}

static void fill_options(const mogo_type_t *type, const reader_format_t *fmt,
                         const scoped_doc_t *sd, metrics_ctx_t *mc,
                         re_chapter_options_t *opt) {
    memset(opt, 0, sizeof(*opt));
    bool ext = type->font_px != 0;
    int px = ext ? (int)type->font_px : (int)reader_legacy_px(type->size);
    px = clamp_i(px, READER_PX_MIN, READER_PX_MAX);
    int ml = ext ? (int)type->margin_left : reader_margin(type->margin);
    int mr = ext ? (int)type->margin_right : reader_margin(type->margin);
    int mt = ext ? (int)type->margin_top : 0;
    int mb = ext ? (int)type->margin_bottom : 0;
    int line_pct = ext && type->line_pct ? (int)type->line_pct :
                   (type->spacing == 0 ? 120 : type->spacing == 2 ? 150 : 130);
    int para_pct = ext ? (int)type->para_pct : 0;
    int tracking = ext ? (int)type->tracking : 0;
    int indent_px = ext ? (int)type->indent * px + (int)type->indent_adjust : 0;
    if (indent_px < 0) indent_px = 0;

    mogo_body_t body = type->body;
    if (!body.bottom) body = (mogo_body_t){ READER_TOP, READER_BOTTOM };
    int body_w = MOGO_WIDTH - ml - mr;
    int body_h = (body.bottom - body.top) - mt - mb;
    if (body_w < px + 16) { ml = 18; mr = 18; body_w = MOGO_WIDTH - 36; }
    if (body_h < px * 2) { mt = 0; mb = 0; body_h = body.bottom - body.top; }

    ui_glyph_metrics_t bm = {0};
    ui_text_glyph_styled(NULL, 0, 0, 0x4e2d, (unsigned)px, 0, 15, true, 0, 0, &bm);
    uint16_t em = (uint16_t)clamp_i(bm.ascent + bm.descent > 0 ? bm.ascent + bm.descent : px, px, px * 2);
    uint16_t asc = (uint16_t)clamp_i(bm.ascent > 0 ? bm.ascent : px * 4 / 5, 1, em);

    bool vertical = fmt && fmt->title_size ? (fmt->vertical != 0) : type->vertical;
    bool book_style = fmt && fmt->title_size ? (fmt->book_styles != 0) : type->book_styles;
    bool book_fonts = fmt && fmt->title_size ? (fmt->book_fonts != 0) : type->book_fonts;
    bool compact = fmt && fmt->title_size ? (fmt->compact_punct != 0) : type->compact_punct;
    bool hide_img = type->dark || (fmt && fmt->title_size ? (fmt->hide_images != 0) : type->hide_images);
    uint8_t heading_theme = map_heading_theme(fmt && fmt->title_size ? fmt->title_style : type->title_style);
    uint16_t heading_px = (uint16_t)clamp_i(fmt && fmt->title_size ? fmt->title_size :
                                            (type->title_size ? type->title_size : READER_TITLE_SIZE_DEFAULT),
                                            READER_TITLE_SIZE_MIN, READER_TITLE_SIZE_MAX);

    opt->style = (re_css_prefs_t){
        .font_px = (uint16_t)px,
        .heading_px = heading_px,
        .line_percent = (uint16_t)line_pct,
        .paragraph_space = RE_CSS_LENGTH((px * para_pct + 50) / 100, RE_CSS_PX),
        .paragraph_indent = RE_CSS_LENGTH(indent_px, RE_CSS_PX),
        .body_em = em,
        .body_ascent = asc,
        .vertical_indent_em = (uint16_t)px,
        .heading_theme = heading_theme,
        .paragraph_align = RE_CSS_JUSTIFY,
        .plain_text = sd->is_txt,
        .reader_margins = true,
        .book_style = sd->is_txt ? false : book_style,
        .force_family = sd->is_txt || !book_style || !book_fonts,
        .force_size = sd->is_txt || !book_style,
        .force_space = true,
        .force_indent = sd->is_txt || !book_style,
        .force_align = sd->is_txt || !book_style,
        .night = type->dark,
        .antialias = !type->dark && type->aa != READER_AA_OFF,
    };
    mc->book_fonts = sd->is_epub && book_style && book_fonts;
    opt->geometry = (re_layout_geometry_t){
        .width = (uint16_t)body_w,
        .height = (uint16_t)body_h,
        .hide_images = hide_img,
        .reading_guides = true,
        .english_hyphen = true,
        .uniform_plain = sd->is_txt,
        .compact_punct = compact,
        .tracking = (int8_t)tracking,
        .art_width = (uint16_t)MOGO_WIDTH,
        .art_x = (int16_t)(-ml),
    };
    mc->tracking = tracking;
    opt->metrics = (re_layout_metrics_t){
        .ctx = mc,
        .glyph = engine_glyph,
        .horizontal_ink = engine_h_ink,
        .vertical_advance = engine_v_advance,
        .vertical_ink = engine_v_ink,
        .image = (sd->is_epub || sd->is_palm) ? engine_image_dims : NULL,
        .hyphen = book_hyphen_en_breaks,
    };
    opt->arena_budget = RE_VIEW_CHAPTER_BUDGET;
    opt->vertical = vertical;
    opt->index_on_pressure = true;
}

/* ---- 页图解码缓存（非绘制期执行）/ Out-of-paint 4bpp page image cache ---- */

typedef struct {
    const re_doc_t *doc;
    uint16_t fragment;
    const char *src;
    reader_engine_decode_fn decode;
    uint8_t *raw;
    size_t len, cap;
    bool (*cancel)(void *);
    void *cancel_ctx;
    size_t offset;
    reader_engine_t *defer;
    bool recent;
    size_t retry_free;
} img_load_ctx_t;

static mogo_result_t collect_img(void *ctx, const uint8_t *bytes, size_t len) {
    img_load_ctx_t *ic = ctx;
    if (ic->cancel && ic->cancel(ic->cancel_ctx)) return MOGO_ERR_NOT_FINISHED;
    if (len > RE_VIEW_IMG_BYTES - ic->len) return MOGO_ERR_INVALID_SIZE;
    if (ic->len + len > ic->cap) {
        size_t next = ic->cap ? ic->cap * 2 : 16384;
        while (next < ic->len + len) next *= 2;
        if (next > RE_VIEW_IMG_BYTES) next = RE_VIEW_IMG_BYTES;
        uint8_t *p = mogo_realloc(ic->raw, next);
        if (!p) return MOGO_ERR_NO_MEM;
        ic->raw = p; ic->cap = next;
    }
    memcpy(ic->raw + ic->len, bytes, len);
    ic->len += len;
    return MOGO_OK;
}

static inline int fs_div16(int v) {
    return (v >= 0 ? v + 8 : v - 8) / 16;
}

/* Speculative reads yield on ZIP chunks and decoder input requests. The
 * decoder sees only a fully verified entry, never a partial extraction. */
static bool read_idle_image(void *ctx, uint8_t *dst, size_t len) {
    img_load_ctx_t *ic = ctx;
    if (len > ic->len - ic->offset || ic->cancel(ic->cancel_ctx)) return false;
    if (dst) memcpy(dst, ic->raw + ic->offset, len);
    ic->offset += len;
    return true;
}

/* Center-aligned bilinear / area resample with serpentine Floyd-Steinberg error
 * diffusion into packed 4bpp gray. err holds 2 * (width + 2) int16 entries. */
static void scale_rows(const uint8_t *gray, unsigned sw, unsigned sh, re_img_key_t key,
                       uint8_t *dest, unsigned stride, unsigned start, unsigned count,
                       int16_t *err_buf) {
    unsigned w = key.width, h = key.height;
    const bool same = sw == w && sh == h;
    const bool area = sw > 2u * w || sh > 2u * h;
    size_t row_slots = (size_t)w + 2u;
    int16_t *cur = err_buf;
    int16_t *nxt = err_buf ? err_buf + row_slots : NULL;
    for (unsigned y = start; y < h && y < start + count; ++y) {
        uint8_t *drow = dest + (size_t)y * stride;
        memset(drow, 0xff, stride);
        if (nxt) memset(nxt, 0, row_slots * sizeof(int16_t));
        reader_axis_t sy = reader_axis(y, sh, h, area);
        bool rev = (y & 1u) != 0u;
        for (unsigned i = 0; i < w; ++i) {
            unsigned x = rev ? (w - 1u - i) : i;
            int v = same ? gray[y * sw + x] :
                    reader_sample(gray, sw, reader_axis(x, sw, w, area), sy, area);
            if (cur) v = clamp_i(v + (int)cur[x + 1u], 0, 255);
            int g4 = (v * 15 + 127) / 255;
            if (cur) {
                int e = v - g4 * 17;
                int dir = rev ? -1 : 1;
                cur[(int)x + 1 + dir] = (int16_t)(cur[(int)x + 1 + dir] + fs_div16(e * 7));
                nxt[(int)x + 1 - dir] = (int16_t)(nxt[(int)x + 1 - dir] + fs_div16(e * 3));
                nxt[(int)x + 1]       = (int16_t)(nxt[(int)x + 1]       + fs_div16(e * 5));
                nxt[(int)x + 1 + dir] = (int16_t)(nxt[(int)x + 1 + dir] + fs_div16(e));
            }
            if (x & 1u) drow[x >> 1] = (uint8_t)((drow[x >> 1] & 0x0f) | ((unsigned)g4 << 4));
            else drow[x >> 1] = (uint8_t)((drow[x >> 1] & 0xf0) | (unsigned)g4);
        }
        if (cur) memcpy(cur, nxt, row_slots * sizeof(int16_t));
    }
}

/* Each owner keeps at most one suspended PNG. No live file, canvas or
 * borrowed ZIP data survive between steps. Only publish finished pixels. */
struct pending_art {
    re_img_key_t key;
    re_zip_cursor_t *cursor;
    size_t size;
    cover_png_t *decoder;
    cover_image_t image;
    uint8_t *raw, *packed;
    int16_t *err;
    unsigned row;
};

void reader_engine_discard_art(struct pending_art **slot) {
    struct pending_art *a = *slot;
    if (!a) return;
    re_zip_cursor_free(a->cursor);
    cover_png_discard(a->decoder);
    mogo_free(a->raw);
    mogo_free(a->image.gray);
    mogo_free(a->packed);
    mogo_free(a->err);
    mogo_free(a);
    *slot = NULL;
}

/* The read cursor is only advanced with a validated source under the card
 * lock. A stopped read still owns every byte and the inflater history. */
static void receive_art(struct pending_art **slot, mogo_result_t result) {
    struct pending_art *a = *slot;
    if (result == MOGO_ERR_NOT_FINISHED && a->cursor) return;
    re_zip_cursor_free(a->cursor);
    a->cursor = NULL;
    if (result != MOGO_OK || !(a->decoder = cover_png_begin(a->raw, a->size))) {
        reader_engine_discard_art(slot);
        return;
    }
}

/* Dashboard jobs have no chapter cursor to resume from after input. */
static void start_art(img_load_ctx_t *ic, mogo_result_t result) {
    if (ic->recent && result == MOGO_ERR_NOT_FINISHED) {
        reader_engine_discard_art(&ic->defer->edge.art);
        return;
    }
    receive_art(&ic->defer->edge.art, result);
}

static bool art_fits(const re_img_cache_t *cache, re_img_key_t key) {
    size_t bytes = ((key.width + 1u) / 2u) * key.height;
    if (cache->used + bytes > cache->limit_bytes) return false;
    for (unsigned i = 0; i < RE_IMG_CACHE_COUNT; ++i)
        if (!cache->item[i].data) return true;
    return false;
}

static mogo_result_t copy_art(void *ctx, re_img_key_t key, uint8_t *dest, size_t n, uint16_t stride) {
    (void)key;
    (void)stride;
    memcpy(dest, ctx, n);
    return MOGO_OK;
}

void reader_engine_step_art(struct pending_art **slot, re_img_cache_t *images) {
    struct pending_art *a = *slot;
    if (!a || a->cursor) return;
    unsigned stride = (a->key.width + 1u) / 2u;
    if (a->decoder) {
        int result = cover_png_step(a->decoder, &a->image);
        if (result) {
            cover_png_discard(a->decoder);
            a->decoder = NULL;
            mogo_free(a->raw);
            a->raw = NULL;
            if (result < 0 || !(a->packed = mogo_alloc(stride * a->key.height))) {
                reader_engine_discard_art(slot);
                return;
            }
            a->err = mogo_calloc(2u * ((size_t)a->key.width + 2u), sizeof(int16_t));
        }
    } else {
        scale_rows(a->image.gray, a->image.width, a->image.height, a->key, a->packed,
                   stride, a->row, 8, a->err);
        a->row += 8;
    }
    if (a->row < a->key.height) return;
    if (art_fits(images, a->key))
        (void)re_img_cache_prepare(images, a->key, copy_art, a->packed);
    reader_engine_discard_art(slot);
}

static mogo_result_t load_and_scale_img(void *ctx, re_img_key_t key, uint8_t *dest,
                                        size_t bytes, uint16_t stride) {
    img_load_ctx_t *ic = ctx;
    if (!ic->decode || !ic->doc || !ic->src) return MOGO_ERR_NOT_SUPPORTED;
    ic->raw = NULL; ic->len = ic->cap = 0;
    mogo_result_t err;
    if (ic->cancel) {
        const scoped_doc_t *sd = ic->doc->state;
        int id = epub_resource_id(sd, ic->fragment, ic->src);
        if (id < 0) return MOGO_ERR_NOT_FOUND;
        size_t n = re_zip_entry_size(sd->zip, id);
        if (!n || n > RE_VIEW_IMG_BYTES) return MOGO_ERR_INVALID_SIZE;
        if (mogo_available() < n + 3u * 1024u * 1024u) {
            /* The cache releases its temporary destination on this return. */
            ic->retry_free = n + 3u * 1024u * 1024u + bytes;
            return MOGO_ERR_NO_MEM;
        }
        ic->raw = mogo_alloc(n);
        if (!ic->raw) return MOGO_ERR_NO_MEM;
        ic->cap = n;
        const char *name = re_zip_entry_name(sd->zip, id);
        const char *ext = name ? strrchr(name, '.') : NULL;
        if (ic->defer && !ic->defer->edge.art && n >= 16384 && ext && !strcasecmp(ext, ".png")) {
            struct pending_art *a = mogo_calloc(1, sizeof *a);
            if (a) {
                ic->defer->edge.art = a;
                a->key = key;
                a->raw = ic->raw;
                ic->raw = NULL;
                a->size = n;
                err = re_zip_cursor_begin(sd->zip, id, a->raw, n, &a->cursor, ic->cancel, ic->cancel_ctx);
                start_art(ic, err);
                return MOGO_ERR_NOT_FINISHED;
            }
        }
        err = re_zip_extract_stream(sd->zip, id, collect_img, ic);
    } else if (ic->doc->format == RE_DOC_EPUB && ic->doc->ops == &k_doc_ops)
        err = epub_resource_read(ic->doc->state, ic->fragment, ic->src,
                                 RE_VIEW_IMG_BYTES, &ic->raw, &ic->len);
    else
        err = re_doc_stream_resource(ic->doc, ic->fragment, ic->src,
                                     RE_VIEW_IMG_BYTES, collect_img, ic);
    if (err != MOGO_OK || !ic->raw || !ic->len) {
        mogo_free(ic->raw); ic->raw = NULL;
        return err == MOGO_OK ? MOGO_ERR_INVALID_RESPONSE : err;
    }
    if (ic->defer && !ic->defer->edge.art && ic->len >= 16384 &&
        !memcmp(ic->raw, "\x89PNG\r\n\x1a\n", 8)) {
        struct pending_art *a = mogo_calloc(1, sizeof *a);
        if (a) {
            a->key = key;
            a->raw = ic->raw;
            a->size = ic->len;
            ic->defer->edge.art = a;
            ic->raw = NULL;
            start_art(ic, MOGO_OK);
            return MOGO_ERR_NOT_FINISHED;
        }
    }
    uint8_t *gray = NULL;
    unsigned sw = 0, sh = 0;
    bool ok;
    if (ic->cancel) {
        cover_image_t img = {0};
        if (ic->len >= 12 && !memcmp(ic->raw, "RIFF", 4) && !memcmp(ic->raw+8, "WEBP", 4))
            ok = cover_idle_webp(ic->raw, ic->len, &img, ic->cancel, ic->cancel_ctx);
        else ok = cover_stream(read_idle_image, ic, ic->len, &img);
        gray = img.gray; sw = img.width; sh = img.height;
    } else ok = ic->decode(ic->raw, ic->len, &gray, &sw, &sh);
    mogo_free(ic->raw); ic->raw = NULL;
    if (!ok || !gray || !sw || !sh || sw > MOGO_WIDTH || sh > MOGO_HEIGHT) {
        mogo_free(gray);
        return MOGO_ERR_INVALID_RESPONSE;
    }
    int16_t *err_buf = mogo_calloc(2u * ((size_t)key.width + 2u), sizeof(int16_t));
    for (unsigned y = 0; y < key.height; y += 16) {
        if (ic->cancel && ic->cancel(ic->cancel_ctx)) {
            mogo_free(err_buf);
            mogo_free(gray);
            return MOGO_ERR_NOT_FINISHED;
        }
        scale_rows(gray, sw, sh, key, dest, stride, y, 16, err_buf);
    }
    mogo_free(err_buf);
    mogo_free(gray);
    return MOGO_OK;
}

typedef struct {
    reader_engine_t *eng;
    const re_doc_t *doc;
    uint16_t fragment;
    bool (*cancel)(void *);
    void *cancel_ctx;
    unsigned count;
    size_t retry_free;
    reader_art_block_t block;
    bool recent;
    re_img_key_t missing;
    const char *missing_src;
} prep_img_ctx_t;

/* Keep the chapter base, never a borrowed ZIP pointer. Identical relative names
 * in different folders must stay distinct, while shared artwork can survive a turn. */
static uint64_t image_resource(const char *entry, uint16_t fragment, const char *src) {
    char resolved[RE_ZIP_PATH_CAP];
    if (entry && *entry && re_zip_path_resolve(entry, src, resolved))
        return fnv64_str(resolved);
    return fnv64_str(src) ^ ((uint64_t)fragment << 48);
}

/* A suspended PNG owns its input, then its scaled pixels. Allocate the
 * cache destination only at publication, after releasing the input. */
enum { PNG_READ_SPARE = 2304u * 1024u };

static bool queue_png(struct pending_art **slot, re_img_key_t key, re_zip_archive_t *zip,
                      int id, size_t n, bool (*stop)(void *), void *ctx) {
    struct pending_art *a = mogo_calloc(1, sizeof(*a));
    if (!a) return false;
    *slot = a;
    a->key = key;
    a->size = n;
    a->raw = mogo_alloc(n);
    mogo_result_t rc = a->raw ? re_zip_cursor_begin(zip, id, a->raw, n, &a->cursor, stop, ctx)
                              : MOGO_ERR_NO_MEM;
    receive_art(slot, rc);
    return *slot != NULL;
}

static mogo_result_t prep_one_img(void *ctx, const re_page_t *page, const re_paint_cmd_t *c) {
    prep_img_ctx_t *pc = ctx;
    if ((c->kind != RE_PAINT_INLINE_IMG && c->kind != RE_PAINT_BLOCK_IMG) ||
        c->box.w <= 0 || c->box.h <= 0 || !pc->eng->decode)
        return MOGO_OK;
    re_dom_image_t info;
    if (!re_dom_image(re_page_dom(page), c->node, &info) || !info.src || !*info.src) return MOGO_OK;
    re_img_key_t key = {
        .resource = image_resource(pc->eng->chapter_entry, pc->fragment, info.src),
        .width = (uint16_t)min_i(c->box.w, MOGO_WIDTH),
        .height = (uint16_t)min_i(c->box.h, MOGO_HEIGHT),
    };
    re_img_cache_t *cache = &pc->eng->images;
    re_img_view_t view;
    if (!pc->doc) {
        if (re_img_cache_find(cache, key, &view)) return MOGO_OK;
        pc->missing=key;
        pc->missing_src=info.src;
        return MOGO_ERR_NOT_FOUND;
    }
    if (pc->cancel) {
        if (pc->cancel(pc->cancel_ctx) || ++pc->count > 4) return MOGO_ERR_NOT_FINISHED;
        key.resource = image_resource(doc_path(pc->doc->state, pc->fragment), pc->fragment, info.src);
        if (re_img_cache_find(cache, key, &view)) return MOGO_OK;
        /* Speculation must not evict an illustration still on screen. */
        if (!art_fits(cache, key)) {
            pc->block = ART_FULL;
            return MOGO_OK;
        }
        const struct pending_art *a = pc->eng->edge.art;
        if (pc->recent && a) return MOGO_ERR_NOT_FINISHED;
        if (a && a->key.resource == key.resource && a->key.width == key.width &&
            a->key.height == key.height) return MOGO_OK;
        if (!a && !pc->recent && pc->eng->edge.boundary) {
            const scoped_doc_t *sd = pc->doc->state;
            int id = epub_resource_id(sd, pc->fragment, info.src);
            const char *name = id < 0 ? NULL : re_zip_entry_name(sd->zip, id);
            const char *ext = name ? strrchr(name, '.') : NULL;
            size_t n = name ? re_zip_entry_size(sd->zip, id) : 0;
            if (ext && !strcasecmp(ext, ".png") && n >= 16384 && n <= RE_VIEW_IMG_BYTES) {
                if (mogo_available() < n + PNG_READ_SPARE) {
                    pc->retry_free = n + PNG_READ_SPARE;
                    return MOGO_ERR_NO_MEM;
                }
                if (!queue_png(&pc->eng->edge.art, key, sd->zip, id, n, pc->cancel, pc->cancel_ctx)
                    && !pc->cancel(pc->cancel_ctx)) pc->block = ART_FAILED;
                return MOGO_OK;
            }
        }
    }
    img_load_ctx_t ic = { .doc = pc->doc, .fragment = pc->fragment, .src = info.src,
        .recent = pc->recent,
        .defer = pc->cancel && (pc->recent || pc->eng->edge.boundary) ? pc->eng : NULL,
        .decode = pc->eng->decode, .cancel = pc->cancel, .cancel_ctx = pc->cancel_ctx };
    mogo_result_t rc = re_img_cache_prepare(cache, key, load_and_scale_img, &ic);
    if (pc->cancel && !pc->recent && rc != MOGO_OK) {
        if (ic.retry_free) {
            pc->retry_free = ic.retry_free;
            return MOGO_ERR_NO_MEM;
        }
        if (rc != MOGO_ERR_NOT_FINISHED) pc->block = ART_FAILED;
    }
    return MOGO_OK;
}

static bool page_art_ready(reader_engine_t *eng, const re_page_t *page) {
    if (!re_page_has_images(page)) return true;
    if (!eng->decode) return false;
    prep_img_ctx_t pc = { .eng = eng, .fragment = (uint16_t)eng->chapter_index };
    re_paint_cursor_t cur;
    re_paint_begin(page, &cur);
    bool done = false;
    return re_paint_replay(&cur, UINT32_MAX, prep_one_img, &pc, &done) == MOGO_OK && done;
}

static const re_page_t *active_page_ptr(const reader_engine_t *eng) {
    if (!eng || !eng->valid || eng->page_index >= eng->page_count) return NULL;
    const re_page_t *p = re_chapter_page(&eng->chapter, eng->page_index);
    return p ? p : eng->materialized.page;
}

/* The candidate is checked once per position. The pending job owns its
 * compressed bytes and inflater, never a pointer into the page or archive. */
static void drop_adjacent_art(reader_engine_t *e) {
    reader_engine_discard_art(&e->adjacent_art);
    e->art_checked=false;
    e->seek_pair=false;
}

static const re_page_t *near_page(reader_engine_t *e,uint32_t index) {
    if (index>=e->page_count) return NULL;
    if (e->ahead.page && e->ahead_index==index) return e->ahead.page;
    if (e->behind.page && e->behind_index==index) return e->behind.page;
    return re_chapter_page(&e->chapter,index);
}

bool reader_engine_art_pending(reader_engine_t *e,bool backward) {
    if (!e || !e->valid || !e->is_epub || !e->decode) return false;
    if (e->adjacent_art) return true;
    if (!e->warm_zip || e->art_checked || e->edge.art || e->other.art) return false;
    for (unsigned i=0;i<2;i++) {
        bool prev=i ? !backward : backward;
        if (prev && !e->page_index) continue;
        uint32_t index=prev ? e->page_index-1 : e->page_index+1;
        const re_page_t *page=near_page(e,index);
        if (page && re_page_has_images(page) && !page_art_ready(e,page)) {
            e->art_target=index;
            return true;
        }
    }
    return false;
}

bool reader_engine_art_reading(const reader_engine_t *e) {
    return e->adjacent_art && e->adjacent_art->cursor;
}

static void resume_art(struct pending_art **slot,const char *path,bool (*stop)(void *),void *ctx) {
    struct pending_art *a=*slot;
    mogo_result_t rc=re_zip_cursor_resume(a->cursor,path,stop,ctx);
    receive_art(slot,rc);
}

void reader_engine_read_art(reader_engine_t *e,const mogo_page_source_t *src,
                            bool (*stop)(void *),void *ctx) {
    if (!e || !e->valid || !src || !src->resident || !src->epub || !stop || stop(ctx)) return;
    if (e->adjacent_art) {
        if (reader_engine_art_reading(e)) resume_art(&e->adjacent_art,e->book_path,stop,ctx);
        return;
    }
    if (!e->warm_zip || e->art_checked) return;
    e->art_checked=true;
    const re_page_t *page=near_page(e,e->art_target);
    if (!page || !re_page_has_images(page)) return;
    prep_img_ctx_t pc={.eng=e,.fragment=(uint16_t)e->chapter_index};
    re_paint_cursor_t cur;
    re_paint_begin(page,&cur);
    bool done=false;
    if (re_paint_replay(&cur,UINT32_MAX,prep_one_img,&pc,&done)!=MOGO_ERR_NOT_FOUND ||
        !pc.missing_src || !art_fits(&e->images,pc.missing)) return;
    scoped_doc_t sd={.path=e->book_path,.src=src,.is_epub=true,.zip=e->warm_zip};
    int id=epub_resource_id(&sd,pc.fragment,pc.missing_src);
    if (id<0) return;
    const char *name=re_zip_entry_name(sd.zip,id);
    const char *ext=name?strrchr(name,'.'):NULL;
    size_t n=re_zip_entry_size(sd.zip,id);
    if (!ext || strcasecmp(ext,".png") || n<16384 || n>RE_VIEW_IMG_BYTES) return;
    /* Keep space for gray pixels, decoder, cursor and the reader reserve.
     * A scan that cannot admit the resource may retry after the driver frees it. */
    if (mogo_available()<n+PNG_READ_SPARE) {
        e->art_checked=false;
        return;
    }
    if (!epub_matches(src->epub,sd.zip) || !re_zip_resume_idle(sd.zip,e->book_path,stop,ctx)) {
        if (stop(ctx)) e->art_checked=false;
        return;
    }
    if (!queue_png(&e->adjacent_art,pc.missing,sd.zip,id,n,stop,ctx) && stop(ctx))
        e->art_checked=false;
    if (!re_zip_park(sd.zip)) {
        re_zip_close(sd.zip);
        e->warm_zip=NULL;
    }
}

static void release_view(reader_engine_t *eng,re_chapter_view_t *view);

static bool materialize_page(reader_engine_t *eng, const re_chapter_options_t *opt) {
    if (re_chapter_page(&eng->chapter, eng->page_index)) {
        release_view(eng,&eng->materialized);
        return true;
    }
    re_chapter_view_t next = {0};
    if (re_chapter_materialize(&eng->chapter, eng->page_index, opt, &next) != MOGO_OK || !next.page)
        return false;
    release_view(eng,&eng->materialized);
    eng->materialized = next;
    return true;
}

static void prepare_page_images(reader_engine_t *eng, const re_doc_t *doc, uint16_t fragment) {
    const re_page_t *page = active_page_ptr(eng);
    if (!re_page_has_images(page) || !eng->decode || !doc ||
        (doc->format != RE_DOC_EPUB && doc->format != RE_DOC_MOBI6 && doc->format != RE_DOC_KF8)) return;
    prep_img_ctx_t pc = { .eng = eng, .doc = doc, .fragment = fragment };
    re_paint_cursor_t cur;
    re_paint_begin(page, &cur);
    bool done = false;
    (void)re_paint_replay(&cur, UINT32_MAX, prep_one_img, &pc, &done);
}

/* ---- 页首源偏移表 / Per-page source byte offsets ---- */

static uint32_t page_source_offset(const reader_engine_t *eng, uint32_t page_idx) {
    const re_dom_t *dom = re_chapter_dom(&eng->chapter);
    uint32_t local = 0;
    uint32_t node = re_chapter_page_origin(&eng->chapter, page_idx, &local);
    if (!dom || !node) return eng->chapter_start;
    if (eng->has_pos_map) {
        uint32_t tbase = re_dom_text_offset(dom, node);
        uint32_t old_off = 0;
        if (tbase != RE_DOM_NO_OFFSET && re_position_to_old(&eng->pos_map, tbase + local, &old_off))
            return old_off;
        /* An illustration has no text byte of its own. Anchor to the end
         * of the preceding text, never to the raw XHTML tag offset. */
        if (tbase==RE_DOM_NO_OFFSET && eng->is_epub) {
            uint32_t next=re_dom_next_text(dom,node);
            uint32_t at=next?re_dom_text_offset(dom,next):re_dom_text_bytes(dom);
            return re_position_before(&eng->pos_map,at);
        }
    }
    if (eng->is_epub && !eng->chapter_end) return 0;
    uint32_t base = re_dom_source(dom, node);
    if (base == RE_DOM_NO_OFFSET) base = re_dom_text_offset(dom, node);
    uint32_t raw = (base == RE_DOM_NO_OFFSET ? 0 : base) + local;
    if (eng->is_txt) {
        uint32_t off = txt_utf8_to_raw(eng, raw);
        if (off >= eng->chapter_end) off = eng->chapter_end > eng->chapter_start ? eng->chapter_end - 1 : eng->chapter_start;
        return off;
    }
    return raw;
}

static bool rebuild_page_offsets(reader_engine_t *eng,uint32_t first) {
    uint32_t cap=re_chapter_pending(&eng->chapter)?RE_CHAPTER_PAGE_LIMIT:eng->page_count;
    if (cap > eng->page_offsets_cap) {
        uint32_t *buf = mogo_realloc(eng->page_offsets, cap * sizeof(uint32_t));
        if (!buf) return false;
        eng->page_offsets = buf;
        eng->page_offsets_cap = cap;
    }
    uint32_t span = eng->chapter_end > eng->chapter_start ? eng->chapter_end - eng->chapter_start : 0;
    for (uint32_t i = first; i < eng->page_count; i++) {
        uint32_t off = page_source_offset(eng, i);
        if (!eng->is_txt && !eng->has_pos_map && span && eng->page_count > 1) {
            off = eng->chapter_start + (uint32_t)((uint64_t)span * i / eng->page_count);
        }
        if (i && off < eng->page_offsets[i - 1]) off = eng->page_offsets[i - 1];
        eng->page_offsets[i] = off;
    }
    return true;
}

enum { FIRST_BATCH=8, RETAIN_PREFIX=96 };
/* Estimate only the work quantum. Stop exclusively on a confirmed page
 * start past the requested offset, including repeated offsets at images. */
static unsigned locate_batch(const reader_engine_t *e,uint32_t offset) {
    if (!e->has_pos_map) return RE_CHAPTER_PAGE_LIMIT;
    uint32_t last=e->page_offsets[e->page_count-1],first=e->page_offsets[0];
    if (last<=first || last>offset) return FIRST_BATCH;
    uint64_t pages=(uint64_t)(offset-last)*(e->page_count-1)/(last-first);
    return pages>=120?128:(unsigned)pages+FIRST_BATCH;
}
bool reader_engine_paginate(reader_engine_t *eng,const mogo_type_t *type,const reader_format_t *fmt,
                            uint32_t pages,bool (*stop)(void *),void *ctx) {
    if (!eng || !eng->valid || !type || !pages) return false;
    if (!re_chapter_pending(&eng->chapter)) return true;
    if (eng->style_sig!=reader_engine_style_sig(type,fmt,eng->font_gen) || (stop && stop(ctx))) return false;
    scoped_doc_t sd={.is_epub=true};
    metrics_ctx_t mc={.fragment=(uint16_t)eng->chapter_index};
    re_chapter_options_t opt;
    fill_options(type,fmt,&sd,&mc,&opt);
    opt.cancelled=stop;
    opt.cancel_ctx=ctx;
    uint32_t old=eng->page_count;
    if (re_chapter_extend(&eng->chapter,&opt,pages)!=MOGO_OK) return false;
    eng->page_count=re_chapter_page_count(&eng->chapter);
    return rebuild_page_offsets(eng,eng->has_pos_map || !eng->chapter_end?old:0);
}

static uint32_t find_page_for_offset(const reader_engine_t *eng, uint32_t offset) {
    if (!eng->page_count || !eng->page_offsets) return 0;
    uint32_t lo = 0, hi = eng->page_count;
    while (lo + 1 < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (eng->page_offsets[mid] <= offset) lo = mid;
        else hi = mid;
    }
    return lo;
}

/* ---- 公开生命周期与导航 API / Public lifecycle and navigation ---- */

void reader_engine_init(reader_engine_t *eng, reader_engine_decode_fn decode) {
    memset(eng, 0, sizeof(*eng));
    eng->decode = decode;
    eng->images.limit_bytes = 384u * 1024u;
    eng->images.limit_edge = MOGO_HEIGHT;
}

void reader_engine_note_close(reader_engine_t *eng) {
    if (!eng) return;
    re_arena_reset(&eng->note_layout);
    re_arena_reset(&eng->note_target);
    memset(eng->note_pages, 0, sizeof(eng->note_pages));
    eng->note_count = eng->note_page = 0;
    eng->note_open = eng->note_allow_jump = eng->note_plain = false;
}

/* The optional second page owns its view exclusively until promotion. */
static void drop_lookahead(reader_engine_t *e) {
    mogo_free(e->lookahead);
    e->lookahead=NULL;
    re_arena_reset(&e->lookahead_view.storage);
    e->lookahead_view=(re_chapter_view_t){0};
    e->lookahead_skip=false;
}

void reader_engine_drop_preview(reader_engine_t *eng) {
    if (!eng) return;
    drop_lookahead(eng);
    mogo_free(eng->preview);
    eng->preview = NULL;
    for (unsigned i = 0; i < 2; i++) {
        mogo_free(eng->recent[i]);
        eng->recent[i] = NULL;
    }
}

/* A staging view owns only the detached text, map, offsets and paint cursor.
 * Chapter pages and image pixels are borrowed from the parent for one step.
 * The book's spine and TOC stay with the live source throughout. */
struct reader_boundary {
    reader_engine_t view;
    const book_epub_t *book;
    uint32_t image_generation;
    char *bytes;
};

static void discard_boundary(reader_engine_t *eng) {
    eng->edge.art_retry_free = 0;
    eng->edge.art_block = ART_CLEAR;
    reader_engine_discard_art(&eng->edge.art);
    struct reader_boundary *b = eng->edge.boundary;
    if (!b) return;
    re_arena_reset(&b->view.pos_map_arena);
    mogo_free(b->view.page_offsets);
    mogo_free(b->view.preview);
    mogo_free(b->bytes);
    mogo_free(b);
    eng->edge.boundary = NULL;
}

static void discard_return_pages(reader_engine_t *eng);

static void swap_edges(reader_engine_t *eng) {
    reader_edge_t tmp = eng->edge;
    eng->edge = eng->other;
    eng->other = tmp;
}

static void drop_edge(reader_engine_t *eng) {
    discard_boundary(eng);
    if (eng->edge.chapter.data && eng->edge.returning) discard_return_pages(eng);
    re_chapter_reset(&eng->edge.chapter);
    eng->edge = (reader_edge_t){0};
}

static void drop_other(reader_engine_t *eng) {
    swap_edges(eng);
    drop_edge(eng);
    swap_edges(eng);
}

static void drop_neighbor(reader_engine_t *eng) {
    drop_edge(eng);
    drop_other(eng);
}

void reader_engine_select_edge(reader_engine_t *eng, uint32_t target) {
    if (!eng || (eng->edge.index == target && (eng->edge.chapter.data || eng->edge.tried))) return;
    /* A zeroed slot also has index zero. Prefer an actual cached chapter. */
    if (eng->other.index == target || eng->edge.chapter.data) swap_edges(eng);
    if (eng->edge.index != target) drop_edge(eng);
    eng->edge.index = target;
}

static void drop_warm_zip(reader_engine_t *eng) {
    drop_adjacent_art(eng);
    re_zip_close(eng->warm_zip);
    eng->warm_zip = NULL;
}

void reader_engine_clear_images(reader_engine_t *eng) {
    if (!eng) return;
    drop_warm_zip(eng);
    drop_neighbor(eng);
    reader_engine_drop_preview(eng);
    re_img_cache_reset(&eng->images);
}

void reader_engine_reset(reader_engine_t *eng) {
    if (!eng) return;
    reader_engine_decode_fn decode = eng->decode;
    drop_warm_zip(eng);
    reader_engine_drop_preview(eng);
    reader_engine_note_close(eng);
    ui_text_book_fonts_clear();
    re_arena_reset(&eng->pos_map_arena);
    re_arena_reset(&eng->materialized.storage);
    re_arena_reset(&eng->ahead.storage);
    re_arena_reset(&eng->behind.storage);
    re_chapter_reset(&eng->chapter);
    drop_neighbor(eng);
    re_img_cache_reset(&eng->images);
    re_nav_clear(&eng->nav_stack);
    mogo_free(eng->page_offsets);
    mogo_free(eng->txt_runs);
    memset(eng, 0, sizeof(*eng));
    eng->decode = decode;
    eng->images.limit_bytes = 384u * 1024u;
    eng->images.limit_edge = MOGO_HEIGHT;
}

uint32_t reader_engine_style_sig(const mogo_type_t *type, const reader_format_t *fmt,
                                 unsigned font_gen) {
    /* Hash explicit scalar fields so uninitialized struct padding never triggers spurious reflows. */
    uint32_t fields[36] = {
        type->size, type->margin, type->spacing, type->dark ? 1u : 0u,
        (uint32_t)type->body.top, (uint32_t)type->body.bottom,
        type->font_px, type->margin_left, type->margin_right,
        type->margin_top, type->margin_bottom, type->line_pct, type->para_pct,
        (uint32_t)(int32_t)type->tracking, type->indent, (uint32_t)(int32_t)type->indent_adjust,
        type->aa, type->title_style, type->title_size,
        type->vertical ? 1u : 0u, type->book_styles ? 1u : 0u, type->book_fonts ? 1u : 0u,
        type->compact_punct ? 1u : 0u, type->text_ink ? 1u : 0u, type->hide_images ? 1u : 0u,
        fmt ? fmt->title_style : 0u, fmt ? fmt->title_size : 0u,
        fmt ? fmt->vertical : 0u, fmt ? fmt->book_styles : 0u, fmt ? fmt->book_fonts : 0u,
        fmt ? fmt->compact_punct : 0u, fmt ? fmt->text_ink : 0u, fmt ? fmt->hide_images : 0u,
        fmt ? fmt->line : 0u, fmt ? fmt->follow : 0u, font_gen
    };
    uint32_t h = fnv32(2166136261u, fields, sizeof(fields));
    if (fmt) {
        int32_t off = fmt->offset;
        h = fnv32(h, &off, sizeof(off));
        h = fnv32(h, fmt->guide.level, sizeof(fmt->guide.level));
    }
    return h;
}

static bool index_chapter(reader_engine_t *eng, const char *bytes, size_t len) {
    if (bytes && len) {
        const re_dom_t *dom = re_chapter_dom(&eng->chapter);
        if (dom) {
            re_arena_init(&eng->pos_map_arena, RE_ARENA_BLOCK_SMALL, 256u * 1024u, RE_ARENA_READER_RESERVE);
            if (re_position_map_build(&eng->pos_map, &eng->pos_map_arena, dom,
                                      bytes, (uint32_t)len, NULL, NULL) == MOGO_OK) {
                eng->has_pos_map = true;
            } else {
                re_arena_reset(&eng->pos_map_arena);
            }
        }
    }

    return rebuild_page_offsets(eng,0);
}

/* Keep the same spare capacity as preview allocation. The mapping arena
 * is capped at 256 KiB, text at 64 KiB. Allow another 64 KiB for the view
 * and offsets. Layout is charged only for space available above this. */
enum {
    EDGE_SPARE = 2u * 1024u * 1024u,
    /* The driver temporarily holds part of EDGE_SPARE during draw_rect.
     * Keep 512 KiB above the normal arena floor even in that interval. */
    SCAN_PAGE_SPARE = RE_ARENA_READER_RESERVE + 512u * 1024u,
    EDGE_MAP_BYTES = (256u + 64u + 64u) * 1024u,
    EDGE_MIN_LAYOUT = 192u * 1024u,
    EDGE_MAX_LAYOUT = 1024u * 1024u
};

static size_t release_displayed_copy(reader_engine_t *eng, size_t need, size_t available);

static bool edge_near(const reader_engine_t *e) {
    return e->edge.index<e->chapter_index ? e->page_index<=1 :
        !re_chapter_pending(&e->chapter) && e->page_index+2>=e->page_count;
}

static size_t edge_room(reader_engine_t *eng, size_t need) {
    size_t free_bytes = mogo_available();
    if (free_bytes < need && eng->lookahead) {
        drop_lookahead(eng);
        /* Do not allocate and evict the same distant page every idle pass. */
        eng->lookahead_skip=true;
        free_bytes = mogo_available();
    }
    if (free_bytes >= need) return free_bytes;
    /* Preserve the immediately preceding page until the far edge yields. */
    struct reader_preview **slots[] = { edge_near(eng) ? &eng->recent[1] : NULL,
        eng->other.boundary ? &eng->other.boundary->view.preview : NULL };
    for (int i = 1; i >= 0 && free_bytes < need; --i) {
        if (!slots[i] || !*slots[i]) continue;
        mogo_free(*slots[i]);
        *slots[i] = NULL;
        free_bytes = mogo_available();
    }
    /* Close to a turn, a speculative chapter at the far end must not
     * block the requested boundary. Never discard a retained return
     * chapter or the adjacent page to satisfy this gate. */
    if (free_bytes < need && eng->page_index < eng->page_count && eng->page_count > 2 && edge_near(eng)) {
        if (!eng->other.returning && eng->other.chapter.data) {
            drop_other(eng);
            free_bytes = mogo_available();
        }
        free_bytes = release_displayed_copy(eng, need, free_bytes);
    }
    return free_bytes;
}

static void stage_boundary(reader_engine_t *eng, const mogo_page_source_t *src, scoped_doc_t *sd,
                           uint32_t target, bool last) {
    if (eng->edge.boundary) return;
    EDGE_NOTE(eng, EDGE_MAP);
    if (!src->resident) return;
    size_t available = edge_room(eng, EDGE_SPARE + EDGE_MAP_BYTES);
#ifdef MOGO_TURN_TRACE
    eng->probe.mapfree = (unsigned)available;
#endif
    if (available < EDGE_SPARE + EDGE_MAP_BYTES) {
        EDGE_NOTE(eng, EDGE_LOW_MAP);
        return;
    }
    const char *entry = doc_path(sd, target);
    if (!entry || strlen(entry) >= sizeof eng->chapter_entry) return;
    struct reader_boundary *b = mogo_calloc(1, sizeof(*b));
    if (!b) return;
    size_t len = 0;
    if (mogo_epub_text(src->epub, sd->zip, target, 64u * 1024u, &b->bytes, &len) != MOGO_OK) {
        mogo_free(b);
        return;
    }
    if (re_zip_interrupted(sd->zip)) {
        mogo_free(b->bytes);
        mogo_free(b);
        return;
    }
    eng->edge.boundary = b;
    b->book = src->epub;
    reader_engine_t *v = &b->view;
    v->chapter = eng->edge.chapter;
    v->chapter_index = target;
    v->chapter_end = (uint32_t)len;
    v->page_count = re_chapter_page_count(&v->chapter);
    v->vertical = eng->vertical;
    v->book_fonts_enabled = eng->book_fonts_enabled;
    v->is_epub = true;
    v->decode = eng->decode;
    strcpy(v->chapter_entry, entry);
    if (!v->page_count || !index_chapter(v, b->bytes, len)) {
        discard_boundary(eng);
        return;
    }
    v->page_index = last ? v->page_count - 1 : find_page_for_offset(v, 0);
    v->chapter = (re_chapter_t){0};
}

bool reader_engine_edge_needs_io(const reader_engine_t *eng) {
    const reader_edge_t *e = &eng->edge;
    if (e->art) return e->art->cursor != NULL;
    if (e->art_block != ART_CLEAR) {
        if (e->art_block != ART_WAIT || !e->art_retry_free || mogo_available() < e->art_retry_free) return false;
        if (!eng->warm_zip && mogo_available() < 4u * 1024u * 1024u) return false;
    }
    return !e->art_done && (e->chapter.data || !e->tried || e->attempt_page != eng->page_index);
}

/* The candidate owns its DOM, styles and sealed pages. Never borrow the
 * live position map, mutate the selected chapter or install new book fonts. */
void reader_engine_warm_neighbor(reader_engine_t *eng, const mogo_page_source_t *src,
                                 uint32_t target, const mogo_type_t *type, const reader_format_t *fmt,
                                 bool (*cancel)(void *), void *ctx) {
    if (!eng || eng->adjacent_art || !eng->valid || !eng->is_epub || !src || !src->epub || !type || !cancel ||
        target >= eng->chapter_count || target > UINT16_MAX ||
        (target + 1 != eng->chapter_index && target != eng->chapter_index + 1) ||
        eng->style_sig != reader_engine_style_sig(type, fmt, eng->font_gen) || cancel(ctx)) return;
    reader_engine_select_edge(eng, target);
    if (eng->edge.art) {
        EDGE_NOTE(eng, EDGE_ART);
        re_zip_cursor_t *cursor = eng->edge.art->cursor;
        if (cursor && eng->edge.boundary && eng->edge.boundary->book == src->epub) {
            resume_art(&eng->edge.art, eng->book_path, cancel, ctx);
            if (!eng->edge.art) {
                eng->edge.art_done = false;
                eng->edge.art_retry_free = 0;
                eng->edge.art_block = ART_FAILED;
            }
        }
        return;
    }
    if (!reader_engine_edge_needs_io(eng)) return;
    eng->edge.attempt_page = eng->page_index;
    eng->edge.tried = true;
    scoped_doc_t sd = { .path = eng->book_path, .src = src, .is_epub = true };
    re_doc_t doc = { .ops = &k_doc_ops, .state = &sd, .format = RE_DOC_EPUB };
    bool cached = eng->warm_zip != NULL;
    size_t base = EDGE_SPARE + EDGE_MAP_BYTES;
    size_t need = base + (eng->edge.chapter.data ? 0 : EDGE_MIN_LAYOUT);
    /* A cold central directory can be much larger than the retained one. */
    size_t gate = cached ? need : 4u * 1024u * 1024u;
    size_t available = edge_room(eng, gate);
#ifdef MOGO_TURN_TRACE
    eng->probe.gate = (unsigned)available;
    eng->probe.need = (unsigned)gate;
    eng->probe.cached = cached;
#endif
    bool low = available < gate;
    if (!low && cached) {
        if (re_zip_resume_idle(eng->warm_zip, eng->book_path, cancel, ctx)) {
            sd.zip = eng->warm_zip;
            eng->warm_zip = NULL;
        }
    } else if (!low) {
        (void)re_zip_open_idle(eng->book_path, &sd.zip, cancel, ctx);
    }
    if (low || !sd.zip) {
        EDGE_NOTE(eng, low ? EDGE_LOW_ZIP : EDGE_ZIP);
        if (cancel(ctx)) {
            eng->edge.tried = false;
            if (!low) EDGE_NOTE(eng, EDGE_STOP);
        } else if (!low && cached) drop_warm_zip(eng);
        if (low) eng->edge.tried = false; /* retry once scan memory is released */
        return;
    }
    if (!epub_matches(src->epub, sd.zip)) {
        EDGE_NOTE(eng, EDGE_MISMATCH);
        scoped_close(&sd);
        drop_neighbor(eng);
        eng->edge.tried = true;
        return;
    }
    bool last = target < eng->chapter_index;
    available = mogo_available();
    if (available < need) {
        EDGE_NOTE(eng, EDGE_LOW_MAP);
#ifdef MOGO_TURN_TRACE
        eng->probe.mapfree = (unsigned)available;
#endif
        eng->edge.tried = false;
        goto release;
    }
    if (!eng->edge.chapter.data) {
        /* EPUB here has no cumulative document offsets. Bound the actual
         * uncompressed spine entry, independent of referenced image sizes. */
        const char *entry = doc_path(&sd, target);
        int id = entry ? re_zip_find_compat(sd.zip, entry) : -1;
        size_t bytes = id < 0 ? 0 : re_zip_entry_size(sd.zip, id);
        EDGE_NOTE(eng, EDGE_ENTRY);
        if (bytes && bytes <= 64u * 1024u && !cancel(ctx)) {
            EDGE_NOTE(eng, EDGE_LAYOUT);
            metrics_ctx_t mc = { .doc = &doc, .fragment = (uint16_t)target };
            re_chapter_options_t opt;
            fill_options(type, fmt, &sd, &mc, &opt);
            opt.arena_budget = available - base;
            if (opt.arena_budget > EDGE_MAX_LAYOUT) opt.arena_budget = EDGE_MAX_LAYOUT;
            opt.index_on_pressure = false;
            opt.cancelled = cancel;
            opt.cancel_ctx = ctx;
            if (re_chapter_load(&eng->edge.chapter, &doc, (uint16_t)target, RE_CHAPTER_WHOLE, &opt) == MOGO_OK) {
                const re_page_t *first = re_chapter_page(&eng->edge.chapter, 0);
                /* A stop after the last sealed page need not undo the layout. */
                if (!first || re_zip_was_interrupted(sd.zip)) re_chapter_reset(&eng->edge.chapter);
            }
        }
    }
    if (eng->edge.chapter.data && !eng->edge.art_done && !cancel(ctx)) {
        stage_boundary(eng, src, &sd, target, last);
        if (!eng->edge.boundary) {
            eng->edge.tried = false;
            goto release;
        }
        if (eng->edge.boundary) EDGE_NOTE(eng, EDGE_STAGED);
        uint32_t index = eng->edge.boundary ? eng->edge.boundary->view.page_index :
                         last ? re_chapter_page_count(&eng->edge.chapter) - 1 : 0;
        prep_img_ctx_t pc = { .eng = eng, .doc = &doc, .fragment = (uint16_t)target,
            .cancel = cancel, .cancel_ctx = ctx };
        re_paint_cursor_t cur;
        re_paint_begin(re_chapter_page(&eng->edge.chapter, index), &cur);
        bool done = false;
        (void)re_paint_replay(&cur, UINT32_MAX, prep_one_img, &pc, &done);
        /* A temporary scan allocation must not turn a skipped image into
         * a successful replay. Retry once after recovery, without polling ZIP. */
        if (pc.retry_free) {
            eng->edge.art_retry_free = eng->edge.art_retry_free ? 0 : pc.retry_free;
            eng->edge.art_block = ART_WAIT;
        } else if (done && ((eng->edge.art && pc.count == 1) || !cancel(ctx))) {
            /* A sole image with a cursor no longer needs the ZIP directory. */
            eng->edge.art_retry_free = 0;
            eng->edge.art_block = pc.block;
            eng->edge.art_done = !pc.block;
        }
    }
release:
    if (mogo_available() >= EDGE_SPARE && re_zip_park(sd.zip)) {
        eng->warm_zip = sd.zip;
        sd.zip = NULL;
    }
    scoped_close(&sd);
    if (cancel(ctx)) {
        eng->edge.tried = false;
#ifdef MOGO_TURN_TRACE
        if (!eng->edge.boundary && eng->probe.reason != EDGE_LOW_MAP)
            EDGE_NOTE(eng, EDGE_STOP);
#endif
    }
}

/* The idle chapter is only a way to discover image resources and sizes.
 * Never install its layout, fonts or position as the active book. */
void reader_engine_prime_art(reader_engine_t *scratch, const char *path,
                             const mogo_page_source_t *src, mogo_position_t pos,
                             const mogo_type_t *type, const reader_format_t *fmt,
                             bool (*cancel)(void *), void *ctx) {
    if (!scratch || scratch->valid || scratch->chapter.data || !src || !src->epub ||
        !src->bytes || !type || type->hide_images || !cancel || cancel(ctx) ||
        pos.chapter >= epub_spine_count(src->epub) || pos.chapter > UINT16_MAX) return;
    scoped_doc_t sd = { .path = path, .src = src, .is_epub = true };
    if (re_zip_open_idle(path, &sd.zip, cancel, ctx) != MOGO_OK) return;
    re_doc_t doc = { .ops = &k_doc_ops, .state = &sd, .format = RE_DOC_EPUB };
    const char *entry = doc_path(&sd, pos.chapter);
    int id = entry ? re_zip_find_compat(sd.zip, entry) : -1;
    if (id >= 0 && re_zip_entry_size(sd.zip, id) <= 64u*1024u &&
        epub_matches(src->epub, sd.zip) && !cancel(ctx)) {
        metrics_ctx_t mc = { .doc = &doc, .fragment = (uint16_t)pos.chapter };
        re_chapter_options_t opt;
        fill_options(type, fmt, &sd, &mc, &opt);
        opt.arena_budget = 1024u*1024u;
        opt.index_on_pressure = false;
        opt.cancelled = cancel;
        opt.cancel_ctx = ctx;
        if (re_chapter_load(&scratch->chapter, &doc, mc.fragment, RE_CHAPTER_WHOLE, &opt) == MOGO_OK &&
            !cancel(ctx)) {
            scratch->page_count = re_chapter_page_count(&scratch->chapter);
            scratch->chapter_end = (uint32_t)src->len;
            scratch->is_epub = true;
            if (scratch->page_count && index_chapter(scratch, src->bytes, src->len)) {
                uint32_t at = find_page_for_offset(scratch, pos.offset);
                const re_page_t *page = re_chapter_page(&scratch->chapter, at);
                /* A chapter opener can be shared with the next spine entry. */
                if (at && page && !re_page_has_images(page) && !cancel(ctx))
                    page = re_chapter_page(&scratch->chapter, 0);
                if (page && re_page_has_images(page) && !cancel(ctx)) {
                    prep_img_ctx_t pc = { .recent = true, .eng = scratch, .doc = &doc, .fragment = mc.fragment,
                        .cancel = cancel, .cancel_ctx = ctx };
                    re_paint_cursor_t cur;
                    re_paint_begin(page, &cur);
                    bool done = false;
                    (void)re_paint_replay(&cur, UINT32_MAX, prep_one_img, &pc, &done);
                }
            }
        }
    }
    scoped_close(&sd);
}

bool reader_engine_load(reader_engine_t *eng, const char *path, const mogo_page_source_t *src,
                        mogo_position_t *pos, const mogo_type_t *type, const reader_format_t *fmt,
                        unsigned font_gen, bool last_page) {
    if (!eng || !path || !src || !pos || !type) return false;
    turn_mark(TT_DATA);
    reader_engine_note_close(eng);
    drop_warm_zip(eng);
    drop_lookahead(eng);
    /* Explicit jumps, font changes and cold loads rebuild their own source. */
    if (eng->other.chapter.data && eng->other.index == pos->chapter) swap_edges(eng);
    drop_other(eng);
    discard_boundary(eng);
    bool same_book = !strcmp(eng->book_path, path);
    bool adopt = same_book && eng->valid && eng->edge.chapter.data && src->epub &&
                 eng->edge.index == pos->chapter &&
                 eng->style_sig == reader_engine_style_sig(type, fmt, font_gen);
    bool swap = adopt && eng->chapter.data && !re_chapter_progressive(&eng->chapter) && eng->chapter.storage.committed <= 1024u * 1024u &&
                mogo_available() >= 4u * 1024u * 1024u && re_chapter_page(&eng->chapter, 0);
    if (!swap) reader_engine_drop_preview(eng);
    if (!adopt) drop_neighbor(eng);
    if (!same_book) {
        re_nav_clear(&eng->nav_stack);
        re_img_cache_reset(&eng->images);
    }
    scoped_doc_t sd;
    re_doc_t doc;
    if (!scoped_open(&sd, path, src, eng, &doc)) return false;

    turn_mark(TT_OPEN);
    metrics_ctx_t mc = { .doc = &doc, .fragment = (uint16_t)pos->chapter };
    re_chapter_options_t opt;
    fill_options(type, fmt, &sd, &mc, &opt);
    epub_load_embedded_fonts(eng, &sd, (uint16_t)pos->chapter, mc.book_fonts);

    release_view(eng,&eng->materialized);
    release_view(eng,&eng->ahead);
    release_view(eng,&eng->behind);
    re_arena_reset(&eng->pos_map_arena);
    eng->pos_map = (re_position_map_t){0};
    eng->has_pos_map = false;
    eng->txt_run_count = 0;

    turn_mark(TT_FONTS);
    mogo_result_t err = MOGO_OK;
    if (adopt) {
        /* Move ownership only after the normal source checks and reopen.
         * Rebuild the position map against the newly bound chapter below. */
        if (!swap) re_chapter_reset(&eng->chapter);
        re_chapter_t previous = eng->chapter;
        eng->chapter = eng->edge.chapter;
        eng->edge.chapter = previous;
        eng->edge.index = eng->chapter_index;
        eng->edge.returning = eng->edge.art_done = swap;
        eng->edge.tried = false;
        /* Keep only completed recent pages across the swap. Partial cursors
         * belong to the old source mapping and cannot be resumed here. */
        mogo_free(eng->preview);
        eng->preview = NULL;
        turn_neighbor(1);
    } else {
        if (sd.is_epub && src->resident) {
            opt.first_pages=last_page?RE_CHAPTER_PAGE_LIMIT:FIRST_BATCH;
            /* A deep restore only needs the starts and replay marks of
             * the skipped pages. Avoid cloning their display commands. */
            opt.keep_pages=pos->offset>64u*1024u && !last_page?FIRST_BATCH:RETAIN_PREFIX;
        }
        err = re_chapter_load(&eng->chapter, &doc, (uint16_t)pos->chapter, RE_CHAPTER_WHOLE, &opt);
    }
    if (err != MOGO_OK || !re_chapter_page_count(&eng->chapter)) {
        scoped_close(&sd);
        return false;
    }

    turn_mark(TT_LAYOUT);
    snprintf(eng->book_path, sizeof(eng->book_path), "%s", path);
    eng->chapter_index = pos->chapter;
    eng->chapter_count = src->chapters ? src->chapters : 1u;
    eng->page_count = re_chapter_page_count(&eng->chapter);
    eng->chapter_start = src->start;
    eng->chapter_end = src->end;
    eng->is_epub = sd.is_epub;
    const char *entry = doc_path(&sd, pos->chapter);
    eng->chapter_entry[0] = 0;
    if (entry && strlen(entry) < sizeof(eng->chapter_entry)) strcpy(eng->chapter_entry, entry);
    eng->is_txt = sd.is_txt;
    eng->is_palm = sd.is_palm;
    eng->vertical = opt.vertical;
    eng->body = type->body.bottom ? type->body : (mogo_body_t){ READER_TOP, READER_BOTTOM };
    eng->style_sig = reader_engine_style_sig(type, fmt, font_gen);
    eng->font_gen = font_gen;
    eng->valid = true;
    eng->generation++;

    if (!index_chapter(eng, src->resident ? src->bytes : NULL, src->len)) {
        scoped_close(&sd);
        eng->valid = false;
        return false;
    }
    /* Never expose an estimated byte projection for a changing denominator.
     * Keep one confirmed following start even when restoring near the frontier. */
    bool artwork_only=eng->is_epub && !eng->chapter_end;
    while (re_chapter_pending(&eng->chapter) && (last_page || (!artwork_only &&
           (!eng->has_pos_map || eng->page_offsets[eng->page_count-1]<=pos->offset)))) {
        if (!reader_engine_paginate(eng,type,fmt,locate_batch(eng,pos->offset),NULL,NULL)) {
            scoped_close(&sd);
            eng->valid=false;
            return false;
        }
    }
    if (last_page) eng->page_index = eng->page_count - 1;
    else eng->page_index = artwork_only?0:find_page_for_offset(eng, pos->offset);

    turn_mark(TT_PAGE);
    if (!materialize_page(eng, &opt)) {
        scoped_close(&sd);
        eng->valid = false;
        return false;
    }
    turn_mark(TT_IMAGES);
    prepare_page_images(eng, &doc, (uint16_t)pos->chapter);
    /* Only speculative reads borrow this index. Foreground loads always
     * reopen normally. Check the book fingerprint before first use. */
    if (sd.zip && src->resident && src->epub && (eng->chapter_count > 1 || eng->page_count > 1) &&
        mogo_available() >= 3u * 1024u * 1024u && re_zip_park(sd.zip)) {
        eng->warm_zip = sd.zip;
        sd.zip = NULL;
    }
    scoped_close(&sd);
    turn_mark(TT_CLOSE);

    if (last_page) pos->offset = reader_engine_page_start_offset(eng);
    return true;
}

bool reader_engine_reflow(reader_engine_t *eng, const char *path, const mogo_page_source_t *src,
                          mogo_position_t *pos, const mogo_type_t *type, const reader_format_t *fmt,
                          unsigned font_gen) {
    if (!eng || !eng->valid) return reader_engine_load(eng, path, src, pos, type, fmt, font_gen, false);
    re_xpointer_t anchor = {0};
    bool has_anchor = re_chapter_page_start(&eng->chapter, eng->page_index, &anchor);
    if (!reader_engine_load(eng, path, src, pos, type, fmt, font_gen, false)) return false;
    /* When exact byte offsets exist (TXT or verified EPUB position map), find_page_for_offset
     * preserves the user's exact reading offset across repeated reflows without drifting. */
    if (!eng->is_txt && !eng->has_pos_map && has_anchor) {
        uint32_t located = 0;
        if (re_chapter_locate(&eng->chapter, &anchor, &located) && located < eng->page_count &&
            located != eng->page_index) {
            (void)reader_engine_goto_page(eng, path, src, located, type, fmt, pos);
        }
    }
    return true;
}

/* The caller holds the storage lock and has checked the source/session.
 * Never reuse a projection after a style change or an archive replacement. */
bool reader_engine_seek_cached(reader_engine_t *e,const char *path,const mogo_page_source_t *src,
                               mogo_position_t pos,const mogo_type_t *type,const reader_format_t *fmt,unsigned font_gen) {
    if (!e || !e->valid || !e->is_epub || !e->has_pos_map || !src || !src->resident || !src->epub ||
        !path || !type || strcmp(path,e->book_path) || pos.chapter!=e->chapter_index ||
        src->start!=e->chapter_start || src->end!=e->chapter_end || pos.offset>=src->len ||
        font_gen!=e->font_gen || reader_engine_style_sig(type,fmt,font_gen)!=e->style_sig) return false;
    while (re_chapter_pending(&e->chapter) && e->page_offsets[e->page_count-1]<=pos.offset)
        if (!reader_engine_paginate(e,type,fmt,locate_batch(e,pos.offset),NULL,NULL)) return false;
    uint32_t target=find_page_for_offset(e,pos.offset);
    if (target!=e->page_index && !reader_engine_goto_page(e,path,src,target,type,fmt,NULL)) return false;
    reader_engine_note_close(e);
    drop_lookahead(e);
    e->seek_pair=target>0 && target+1<e->page_count && re_chapter_progressive(&e->chapter);
    return true;
}

/* Keep one previous and one speculative scratch view. Only rotate after
 * reconstruction and any required archive open have both succeeded. */
static bool progressive_goto(reader_engine_t *e,const char *path,const mogo_page_source_t *src,uint32_t page,
                             const mogo_type_t *type,const reader_format_t *fmt) {
    if (page==e->page_index) return true;
    const re_page_t *target=re_chapter_page(&e->chapter,page);
    re_chapter_view_t scratch={0}, *take=NULL;
    scoped_doc_t sd={.is_epub=true};
    re_doc_t doc={0};
    if (!target) {
        if (e->ahead.page && e->ahead_index==page) take=&e->ahead;
        else if (e->behind.page && e->behind_index==page) take=&e->behind;
        else {
            metrics_ctx_t mc={.fragment=(uint16_t)e->chapter_index};
            re_chapter_options_t opt;
            fill_options(type,fmt,&sd,&mc,&opt);
            if (re_chapter_materialize(&e->chapter,page,&opt,&scratch)!=MOGO_OK) return false;
            take=&scratch;
        }
        target=take->page;
    }
    bool needs_art=e->decode && !page_art_ready(e,target);
    if (needs_art && !scoped_open(&sd,path,src,NULL,&doc)) {
        re_arena_reset(&scratch.storage);
        return false;
    }
    re_chapter_view_t next={0};
    if (take) {
        next=*take;
        *take=(re_chapter_view_t){0};
    }
    release_view(e,&e->behind);
    e->behind=e->materialized;
    e->behind_index=e->page_index;
    e->materialized=next;
    e->page_index=page;
    if (needs_art) {
        prepare_page_images(e,&doc,(uint16_t)e->chapter_index);
        scoped_close(&sd);
    }
    return true;
}

bool reader_engine_goto_page(reader_engine_t *eng, const char *path, const mogo_page_source_t *src,
                             uint32_t page, const mogo_type_t *type, const reader_format_t *fmt,
                             mogo_position_t *out_pos) {
    if (!eng || !eng->valid || page>=RE_CHAPTER_PAGE_LIMIT) return false;
    turn_mark(TT_READY);
    turn_mark(TT_DATA);
    if (re_chapter_pending(&eng->chapter) && page+1>=eng->page_count) {
        if (!reader_engine_paginate(eng,type,fmt,page+FIRST_BATCH-eng->page_count,NULL,NULL)) return false;
    }
    if (page>=eng->page_count) return false;
    reader_engine_note_close(eng);
    /* The foreground already holds the card lock. Finish a valid partial
     * read once, then let the normal missing-image path handle any failure. */
    if (eng->adjacent_art && page==eng->art_target && src && src->epub && src->resident &&
        path && !strcmp(path,eng->book_path)) {
        if (reader_engine_art_reading(eng)) resume_art(&eng->adjacent_art,path,NULL,NULL);
        while (eng->adjacent_art) reader_engine_step_art(&eng->adjacent_art,&eng->images);
    }
    drop_adjacent_art(eng);
    /* Keep a prediction only across the intervening single step. */
    if (eng->lookahead_skip || (eng->lookahead &&
        !((eng->page_index+1==page && page+1==eng->lookahead_index) ||
          (page+1==eng->page_index && eng->lookahead_index+1==page))))
        drop_lookahead(eng);
    const re_page_t *retained = re_chapter_page(&eng->chapter, page);
    /* The caller verified the card session and source. No archive is
     * needed for retained pages whose illustrations are all resident. */
    if (re_chapter_progressive(&eng->chapter)) {
        if (!progressive_goto(eng,path,src,page,type,fmt)) return false;
    } else if (retained && page_art_ready(eng,retained)) {
        turn_mark(TT_OPEN);
        turn_mark(TT_FONTS);
        turn_mark(TT_LAYOUT);
        turn_mark(TT_PAGE);
        eng->page_index = page;
        turn_mark(TT_IMAGES);
        turn_mark(TT_CLOSE);
    } else {
        scoped_doc_t sd;
        re_doc_t doc;
        if (!scoped_open(&sd, path, src, NULL, &doc)) return false;
        turn_mark(TT_OPEN);
        metrics_ctx_t mc = { .doc = &doc, .fragment = (uint16_t)eng->chapter_index };
        re_chapter_options_t opt;
        fill_options(type, fmt, &sd, &mc, &opt);
        turn_mark(TT_FONTS);
        turn_mark(TT_LAYOUT);
        turn_mark(TT_PAGE);
        uint32_t previous = eng->page_index;
        eng->page_index = page;
        if (!materialize_page(eng, &opt)) {
            eng->page_index = previous;
            scoped_close(&sd);
            return false;
        }
        turn_mark(TT_IMAGES);
        prepare_page_images(eng, &doc, (uint16_t)eng->chapter_index);
        scoped_close(&sd);
        turn_mark(TT_CLOSE);
    }
    if (out_pos) {
        out_pos->chapter = eng->chapter_index;
        out_pos->offset = reader_engine_page_start_offset(eng);
    }
    return true;
}

bool reader_engine_step_page(reader_engine_t *eng, const char *path, const mogo_page_source_t *src,
                             int dir, const mogo_type_t *type, const reader_format_t *fmt,
                             mogo_position_t *out_pos) {
    if (!eng || !eng->valid || !dir) return false;
    if (dir > 0) {
        if (eng->page_index + 1 >= eng->page_count) return false;
        return reader_engine_goto_page(eng, path, src, eng->page_index + 1, type, fmt, out_pos);
    }
    if (eng->page_index == 0) return false;
    return reader_engine_goto_page(eng, path, src, eng->page_index - 1, type, fmt, out_pos);
}

uint32_t reader_engine_page_start_offset(const reader_engine_t *eng) {
    if (!eng || !eng->valid || !eng->page_offsets || eng->page_index >= eng->page_count)
        return eng ? eng->chapter_start : 0;
    return eng->page_offsets[eng->page_index];
}

uint32_t reader_engine_page_end_offset(const reader_engine_t *eng) {
    if (!eng || !eng->valid) return 0;
    if (eng->page_offsets && eng->page_index + 1 < eng->page_count)
        return eng->page_offsets[eng->page_index + 1];
    return eng->chapter_end;
}

bool reader_engine_has_next(const reader_engine_t *eng) {
    if (!eng || !eng->valid) return false;
    return eng->page_index + 1 < eng->page_count || eng->chapter_index + 1 < eng->chapter_count;
}

bool reader_engine_has_prev(const reader_engine_t *eng) {
    if (!eng || !eng->valid) return false;
    return eng->page_index > 0 || eng->chapter_index > 0;
}

mogo_position_t reader_engine_next_pos(const reader_engine_t *eng, const mogo_page_source_t *src) {
    if (!eng || !eng->valid) return (mogo_position_t){0};
    if (eng->page_index + 1 < eng->page_count)
        return (mogo_position_t){ eng->chapter_index, reader_engine_page_end_offset(eng) };
    if (eng->chapter_index + 1 < eng->chapter_count && src)
        return mogo_chapter_start(src, eng->chapter_index + 1);
    return (mogo_position_t){ eng->chapter_index, eng->chapter_end };
}

/* ---- 原生画布指令重放器 / Native GRAY4 re_paint_cmd_t renderer ---- */

typedef struct {
    mogo_canvas_t *c;
    const reader_engine_t *eng;
    const reader_format_t *fmt;
    mogo_page_map_t *map;
    int ox, oy;
    int tracking;
    bool dark, text_ink, vertical;
    uint16_t fragment;
    /* A speculative text command can yield between complete UTF-8 scalars. */
    size_t resume_at;
    int resume_x, resume_y;
    bool slicing;
    int filled_width, image_row;
    uint32_t last_block;
    uint32_t last_node;
    uint32_t last_end;
} paint_ctx_t;

static void fill_clipped(mogo_canvas_t *c, int x, int y, int w, int h, uint8_t gray) {
    int x0 = max_i(0, x), y0 = max_i(0, y);
    int x1 = min_i(MOGO_WIDTH, x + w), y1 = min_i(MOGO_HEIGHT, y + h);
    if (x1 > x0 && y1 > y0) mogo_fill(c, (mogo_rect_t){ x0, y0, x1 - x0, y1 - y0 }, gray);
}

static void round_fill_raw(mogo_canvas_t *c, int x, int y, int w, int h, int rad, uint8_t gray) {
    if (w <= 0 || h <= 0) return;
    int edge = min_i(rad, min_i(w, h) / 2);
    int inset = edge;
    for (int row = 0; row < edge; row++) {
        int dy = edge - row - 1;
        while (inset > 0 && (edge - inset + 1) * (edge - inset + 1) + dy * dy <= edge * edge) inset--;
        fill_clipped(c, x + inset, y + row, w - 2 * inset, 1, gray);
        fill_clipped(c, x + inset, y + h - 1 - row, w - 2 * inset, 1, gray);
    }
    fill_clipped(c, x, y + edge, w, h - 2 * edge, gray);
}

static void paint_rule(mogo_canvas_t *c, int ox, int oy, re_rect_t r, uint8_t gray, unsigned pat) {
    if (r.w <= 0 || r.h <= 0) return;
    if (pat != RE_CSS_DASHED && pat != RE_CSS_DOTTED) {
        fill_clipped(c, ox + r.x, oy + r.y, r.w, r.h, gray);
        return;
    }
    bool vert = r.h > r.w;
    int w = vert ? r.w : r.h, len = vert ? r.h : r.w;
    int dash = pat == RE_CSS_DASHED ? max_i(3, w * 3) : max_i(1, w);
    int step = dash + max_i(2, w);
    for (int i = 0; i < len; i += step) {
        int seg = min_i(dash, len - i);
        if (vert) fill_clipped(c, ox + r.x, oy + r.y + i, w, seg, gray);
        else fill_clipped(c, ox + r.x + i, oy + r.y, seg, w, gray);
    }
}

static void paint_classic_ornament(paint_ctx_t *pc, re_rect_t r, unsigned theme) {
    if (!r.w || !r.h) return;
    int x = pc->ox + r.x, y = pc->oy + r.y;
    uint8_t fg = pc->dark ? 15 : 0;
    uint8_t bg = pc->dark ? 0 : 15;
    if (theme == RE_HEADING_EMBLEM) {
        round_fill_raw(pc->c, x, y, r.w, r.h, r.h / 2, fg);
    } else if (theme == RE_HEADING_FRAME) {
        round_fill_raw(pc->c, x, y, r.w, r.h, 14, fg);
        round_fill_raw(pc->c, x + 2, y + 2, r.w - 4, r.h - 4, 12, bg);
        round_fill_raw(pc->c, x + 2, y + 2, 14, r.h - 4, 7, fg);
    } else {
        uint8_t ink = (theme == RE_HEADING_PLAIN && !pc->dark) ? 9 : fg;
        fill_clipped(pc->c, x, y, r.w, r.h, ink);
    }
}

static void paint_decorated_heading(paint_ctx_t *pc, re_rect_t r, unsigned theme, uint8_t gray, bool rotated) {
    int bx = pc->ox + r.x + (rotated ? r.w : 0);
    int by = pc->oy + r.y;
    int w = rotated ? r.h : r.w;
    int h = rotated ? r.w : r.h;
    if (w < 20 || h < 12) return;
    int mid = w / 2;
    #define OFILL(lx, ly, lw, lh) do { \
        if (rotated) fill_clipped(pc->c, bx - (ly) - (lh), by + (lx), (lh), (lw), gray); \
        else fill_clipped(pc->c, bx + (lx), by + (ly), (lw), (lh), gray); \
    } while (0)
    switch (theme) {
        case RE_HEADING_EMBLEM: {
            int pw = min_i(52, w / 3), ph = min_i(10, h / 6);
            if (rotated) round_fill_raw(pc->c, bx - ph, by + mid - pw / 2, ph, pw, ph / 2, gray);
            else round_fill_raw(pc->c, bx + mid - pw / 2, by, pw, ph, ph / 2, gray);
            break;
        }
        case RE_HEADING_DIAMOND: {
            int mk = min_i(8, h / 10), ln = min_i(64, w / 6);
            for (int i = 0; i < 2 * mk - 1; i++) {
                int reach = i < mk ? i : 2 * mk - 2 - i;
                OFILL(mid - reach, i, 2 * reach + 1, 1);
            }
            OFILL(mid - ln - 2 * mk, mk - 1, ln, 1);
            OFILL(mid + 2 * mk, mk - 1, ln, 1);
            break;
        }
        case RE_HEADING_FRAME:
            OFILL(0, 0, w, 1); OFILL(0, h - 1, w, 1);
            OFILL(0, 0, 1, h); OFILL(w - 1, 0, 1, h);
            OFILL(6, 0, min_i(44, w / 5), 3);
            break;
        case RE_HEADING_MARK:
            OFILL(0, 6, 4, h - 12);
            OFILL(4, h - 7, min_i(56, w / 4), 1);
            break;
        case RE_HEADING_PLAIN: {
            int hw = min_i(20, w / 8);
            OFILL(mid - hw, h - 3, 2 * hw, 1);
            break;
        }
        default: break;
    }
    #undef OFILL
}

static void paint_guide_cmd(paint_ctx_t *pc, const re_paint_cmd_t *c) {
    const reader_format_t *f = pc->fmt;
    if (!f || !f->line) return;
    bool dots = f->line == 2;
    bool vertical = (c->flags & RE_PAINT_VERTICAL) != 0;
    book_guide_field_t sz_k = dots ? BOOK_GUIDE_DOT_SIZE : BOOK_GUIDE_DASH_LENGTH;
    book_guide_field_t dn_k = dots ? BOOK_GUIDE_DOT_DENSITY : BOOK_GUIDE_DASH_DENSITY;
    int ink = pc->dark ? 15 : (book_guide_value(BOOK_GUIDE_INK, f->guide.level[BOOK_GUIDE_INK]) >> 4);
    int paper = pc->dark ? 0 : 15;
    static const uint8_t inset[7][6] = {
        {0}, {0}, {0}, {1,0,1}, {1,0,0,1}, {1,0,0,0,1}, {2,1,0,0,1,2}
    };
    if (!vertical) {
        int full_a = pc->ox + c->box.x, full_b = pc->ox + c->box.x + c->box.w;
        int span_a = pc->ox + (int)c->offset, span_b = pc->ox + (int)c->length;
        int start = f->follow && span_a > full_a ? span_a : full_a;
        int end = f->follow && span_b < full_b ? span_b : full_b;
        if (start >= end) return;
        int mark = f->line == 3 ? end - start : (int)book_guide_value(sz_k, f->guide.level[sz_k]);
        int step = mark + (int)book_guide_value(dn_k, f->guide.level[dn_k]);
        int thick = dots ? mark : 2;
        int origin = f->line == 3 ? start : full_a + (start - full_a) / step * step;
        int y = pc->oy + c->box.y + f->offset;
        y = clamp_i(y, 0, MOGO_HEIGHT - thick);
        for (int pos = origin; pos < end; pos += step) {
            for (int row = 0; row < thick; row++) {
                int trim = dots && mark < 7 ? inset[mark][row] : 0;
                int a = max_i(pos + trim, start);
                int b = min_i(pos + mark - trim, end);
                for (int x = a; x < b; x++)
                    if (mogo_gray(pc->c, x, y + row) == paper) mogo_pixel(pc->c, x, y + row, (uint8_t)ink);
            }
        }
    } else {
        int full_a = pc->oy + c->box.y, full_b = pc->oy + c->box.y + c->box.h;
        int span_a = pc->oy + (int)c->offset, span_b = pc->oy + (int)c->length;
        int start = f->follow && span_a > full_a ? span_a : full_a;
        int end = f->follow && span_b < full_b ? span_b : full_b;
        if (start >= end) return;
        int mark = f->line == 3 ? end - start : (int)book_guide_value(sz_k, f->guide.level[sz_k]);
        int step = mark + (int)book_guide_value(dn_k, f->guide.level[dn_k]);
        int thick = dots ? mark : 2;
        int origin = f->line == 3 ? start : full_a + (start - full_a) / step * step;
        int x = pc->ox + c->box.x + f->offset;
        x = clamp_i(x, 0, MOGO_WIDTH - thick);
        for (int pos = origin; pos < end; pos += step) {
            for (int col = 0; col < thick; col++) {
                int trim = dots && mark < 7 ? inset[mark][col] : 0;
                int a = max_i(pos + trim, start);
                int b = min_i(pos + mark - trim, end);
                for (int y = a; y < b; y++)
                    if (mogo_gray(pc->c, x + col, y) == paper) mogo_pixel(pc->c, x + col, y, (uint8_t)ink);
            }
        }
    }
}

static void paint_image_cmd(paint_ctx_t *pc, const re_page_t *page, const re_paint_cmd_t *c) {
    if (pc->dark || c->box.w <= 0 || c->box.h <= 0) return;
    re_dom_image_t info;
    if (!re_dom_image(re_page_dom(page), c->node, &info) || !info.src || !*info.src) return;
    re_img_key_t key = {
        .resource = image_resource(pc->eng->chapter_entry, pc->fragment, info.src),
        .width = (uint16_t)min_i(c->box.w, MOGO_WIDTH),
        .height = (uint16_t)min_i(c->box.h, MOGO_HEIGHT),
    };
    re_img_view_t v = {0};
    if (!re_img_cache_find(&pc->eng->images, key, &v) || !v.data || !v.width || !v.height) {
        /* Clean placeholder frame when image could not be decoded. */
        int x = pc->ox + c->box.x, y = pc->oy + c->box.y;
        fill_clipped(pc->c, x, y, c->box.w, 1, 10);
        fill_clipped(pc->c, x, y + c->box.h - 1, c->box.w, 1, 10);
        fill_clipped(pc->c, x, y, 1, c->box.h, 10);
        fill_clipped(pc->c, x + c->box.w - 1, y, 1, c->box.h, 10);
        return;
    }
    int ox = pc->ox + c->box.x, oy = pc->oy + c->box.y;
    int y0 = max_i(0, -oy), y1 = min_i(c->box.h, MOGO_HEIGHT - oy);
    int x0 = max_i(0, -ox), x1 = min_i(c->box.w, MOGO_WIDTH - ox);
    if (pc->image_row) y0 = pc->image_row;
    pc->image_row = 0;
    if (pc->slicing && y1 - y0 > 12) y1 = pc->image_row = y0 + 12;
    for (int y = y0; y < y1; y++) {
        const uint8_t *row = v.data + (size_t)(y * v.height / c->box.h) * v.stride;
        for (int x = x0; x < x1; x++) {
            unsigned sx = (unsigned)(x * v.width / c->box.w);
            uint8_t g = (uint8_t)((row[sx >> 1] >> (4 * (sx & 1))) & 0x0f);
            mogo_pixel(pc->c, ox + x, oy + y, g);
        }
    }
}

static void roman_marker(char out[24], unsigned val, bool upper) {
    static const struct { unsigned v; const char *s; } tab[] = {
        {1000,"M"},{900,"CM"},{500,"D"},{400,"CD"},{100,"C"},{90,"XC"},
        {50,"L"},{40,"XL"},{10,"X"},{9,"IX"},{5,"V"},{4,"IV"},{1,"I"}
    };
    if (!val || val > 3999) { snprintf(out, 24, "%u.", val); return; }
    unsigned n = 0;
    for (unsigned i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) {
        while (val >= tab[i].v) {
            val -= tab[i].v;
            for (const char *p = tab[i].s; *p; p++) out[n++] = (char)(upper ? *p : *p + 32);
        }
    }
    out[n++] = '.'; out[n] = 0;
}

static void format_marker(char out[24], const re_paint_cmd_t *c, const re_style_t *s) {
    if (c->flags & RE_PAINT_NOTE_FALLBACK) { strcpy(out, "*"); return; }
    unsigned v = c->aux;
    switch (s->value[RE_CSS_LIST_STYLE]) {
        case RE_CSS_CIRCLE: strcpy(out, "◦"); break;
        case RE_CSS_SQUARE: strcpy(out, "▪"); break;
        case RE_CSS_DECIMAL: snprintf(out, 24, "%u.", v); break;
        case RE_CSS_LOWER_ROMAN: case RE_CSS_UPPER_ROMAN:
            roman_marker(out, v, s->value[RE_CSS_LIST_STYLE] == RE_CSS_UPPER_ROMAN); break;
        case RE_CSS_LOWER_ALPHA: case RE_CSS_UPPER_ALPHA: {
            char rev[8]; unsigned n = 0;
            char a = s->value[RE_CSS_LIST_STYLE] == RE_CSS_LOWER_ALPHA ? 'a' : 'A';
            for (unsigned k = v ? v : 1; k; k = (k - 1) / 26u) rev[n++] = (char)(a + (k - 1) % 26u);
            for (unsigned k = 0; k < n; k++) out[k] = rev[n - 1 - k];
            out[n] = '.'; out[n + 1] = 0; break;
        }
        default: strcpy(out, "•"); break;
    }
}

static uint8_t resolve_bg(const re_page_t *page, uint32_t id, bool vertical) {
    const re_dom_t *dom = re_page_dom(page);
    const re_css_styles_t *styles = re_page_styles(page);
    for (uint32_t i = id; i;) {
        const re_node_t *n = re_dom_node(dom, i);
        const re_style_t *s = re_css_style(styles, i);
        int bg = s ? s->value[RE_CSS_BACKGROUND] : RE_CSS_GRAY_TRANSPARENT;
        if (n && n->tag != RE_TAG_TEXT && bg >= 0 && bg < 16 &&
            (!vertical || s->value[RE_CSS_DISPLAY] != RE_CSS_INLINE))
            return (uint8_t)bg;
        i = n ? n->parent : 0;
    }
    return 15;
}

static uint32_t block_ancestor(const re_dom_t *dom, const re_css_styles_t *styles, uint32_t id) {
    uint32_t cur = id;
    while (cur) {
        const re_node_t *n = re_dom_node(dom, cur);
        if (!n) break;
        if (n->tag != RE_TAG_TEXT) {
            const re_style_t *s = re_css_style(styles, cur);
            if (!s || s->value[RE_CSS_DISPLAY] != RE_CSS_INLINE) return cur;
        }
        cur = n->parent;
    }
    return id;
}

static bool span_has_break(const re_dom_t *dom, uint32_t node, uint32_t from, uint32_t to) {
    const re_node_t *n = re_dom_node(dom, node);
    if (!n || n->tag != RE_TAG_TEXT) return false;
    const char *t = re_dom_text(dom, node);
    if (!t) return false;
    if (to > n->text_len) to = n->text_len;
    for (uint32_t i = from; i < to; i++) {
        if (t[i] == '\n' || t[i] == '\r') return true;
    }
    return false;
}

static void map_begin_run(paint_ctx_t *pc, const re_page_t *page, uint32_t node, uint32_t offset) {
    if (!pc->map) return;
    const re_dom_t *dom = re_page_dom(page);
    uint32_t blk = block_ancestor(dom, re_page_styles(page), node);
    bool need_nl = false;
    if (pc->map->count > 0) {
        if (pc->last_block && blk && blk != pc->last_block) {
            need_nl = true;
        } else if (pc->last_node == node && offset > pc->last_end) {
            need_nl = span_has_break(dom, node, pc->last_end, offset);
        } else if (pc->last_node && pc->last_node != node) {
            const re_node_t *prev = re_dom_node(dom, pc->last_node);
            if ((prev && span_has_break(dom, pc->last_node, pc->last_end, prev->text_len)) ||
                span_has_break(dom, node, 0, offset)) {
                need_nl = true;
            }
        }
    }
    if (need_nl && pc->map->len + 1 < sizeof(pc->map->utf8) &&
        (!pc->map->len || pc->map->utf8[pc->map->len - 1] != '\n')) {
        pc->map->utf8[pc->map->len++] = '\n';
    }
    if (blk) pc->last_block = blk;
}

static void map_source_span(const reader_engine_t *eng, const re_dom_t *dom, uint32_t node,
                            uint32_t off, uint32_t len, uint32_t *out_s, uint32_t *out_e) {
    if (eng->has_pos_map) {
        uint32_t tbase = re_dom_text_offset(dom, node);
        if (tbase != RE_DOM_NO_OFFSET &&
            re_position_old_span(&eng->pos_map, tbase + off, tbase + off + len, out_s, out_e)) {
            return;
        }
    }
    uint32_t base = re_dom_source(dom, node);
    if (base == RE_DOM_NO_OFFSET) base = re_dom_text_offset(dom, node);
    if (base == RE_DOM_NO_OFFSET) base = 0;
    if (eng->is_txt) {
        *out_s = txt_utf8_to_raw(eng, base + off);
        *out_e = txt_utf8_to_raw(eng, base + off + len);
        return;
    }
    *out_s = base + off;
    *out_e = base + off + len;
}

static void record_space_cell(paint_ctx_t *pc, const re_page_t *page, const re_paint_cmd_t *c) {
    if (!pc->map || pc->map->count >= MOGO_GLYPHS || pc->map->len + 2 >= sizeof(pc->map->utf8))
        return;
    const re_dom_t *dom = re_page_dom(page);
    const re_node_t *n = re_dom_node(dom, c->node);
    if ((c->flags & RE_PAINT_TAB) && n && c->offset < n->text_len) {
        char ch = re_dom_text(dom, c->node)[c->offset];
        if (ch == '\r' || ch == '\n') return;
    }
    map_begin_run(pc, page, c->node, c->offset);
    uint32_t step = c->length ? c->length : 1u;
    uint32_t raw_s = 0, raw_e = 0;
    map_source_span(pc->eng, dom, c->node, c->offset, step, &raw_s, &raw_e);
    size_t start = pc->map->len;
    pc->map->utf8[pc->map->len++] = ' ';
    pc->map->source[pc->map->count].start = raw_s;
    pc->map->source[pc->map->count].end = raw_e;
    bool vertical = (c->flags & RE_PAINT_VERTICAL) != 0;
    const re_css_prefs_t *prefs = re_css_prefs(re_page_styles(page));
    const re_style_t *s = re_css_style(re_page_styles(page), c->node);
    int px = s ? style_px(s) : 32;
    int cell_x = pc->ox + c->box.x;
    int cell_y = pc->oy + c->box.y;
    int cell_w = max_i(1, c->box.w);
    int cell_h = max_i(1, c->box.h);
    if (!vertical && prefs && prefs->body_em && px == prefs->font_px) {
        cell_y = max_i(pc->oy, pc->oy + c->baseline - (c->pattern ? (int)c->pattern : (int)prefs->body_ascent));
        cell_h = (int)prefs->body_em;
    }
    pc->map->cells[pc->map->count++] = (book_layout_glyph_t){
        start, 1, (int16_t)cell_x, (int16_t)cell_y, (int16_t)cell_w, (int16_t)cell_h
    };
    pc->last_node = c->node;
    pc->last_end = c->offset + step;
}

static void paint_text_run(paint_ctx_t *pc, const re_page_t *page, const re_paint_cmd_t *c,
                           const char *text, size_t len, bool record_map) {
    const re_style_t *s = re_css_style(re_page_styles(page), c->node);
    if (!s || !text || !len) return;
    if (!pc->resume_at && record_map && pc->map) map_begin_run(pc, page, c->node, c->offset);
    bool classic = (c->flags & RE_PAINT_CLASSIC_HEADING) != 0;
    bool vertical = (c->flags & RE_PAINT_VERTICAL) != 0;
    int px = classic ? (int)c->aux : style_px(s);
    int extra_w = classic ? (c->pattern ? 0 : 8) : (s->value[RE_CSS_FONT_WEIGHT] >= 600 ? 6 : 0);
    unsigned gflags = s->value[RE_CSS_FONT_ITALIC] ? UI_GLYPH_ITALIC : 0;

    uint8_t fg = pc->dark ? 15 : (uint8_t)min_i(15, c->gray);
    uint8_t bg = pc->dark ? 0 : resolve_bg(page, c->node, vertical);
    if (classic) {
        fg = pc->dark ? (uint8_t)(15 - min_i(15, c->gray)) : (uint8_t)min_i(15, c->gray);
        bg = (uint8_t)(15 - fg);
    } else if (vertical && !pc->dark && bg >= 14 && fg >= 14) {
        fg = 0;
    } else if (pc->text_ink && !pc->dark && bg >= 12 && fg <= 10) {
        bool prose = fg >= 4 && fg <= 5 && c->kind == RE_PAINT_TEXT_RUN &&
                     re_css_prose_text(re_page_styles(page), re_page_dom(page), c->node);
        fg = (fg <= 3 || prose) ? 0 : (uint8_t)(fg - 3);
    }

    int x = pc->ox + c->box.x;
    int y = pc->oy + c->box.y;
    if (!vertical && c->kind == RE_PAINT_TEXT_RUN && !classic && c->aux)
        x -= (int)c->aux - 1;

    const re_dom_t *dom = re_page_dom(page);
    const re_css_prefs_t *prefs = re_css_prefs(re_page_styles(page));
    uint32_t fam_key = (pc->eng && pc->eng->book_fonts_enabled && !classic)
                       ? (uint32_t)s->value[RE_CSS_FONT_FAMILY] : 0u;
    if (fam_key) ui_text_book_font_select(fam_key);

    int cur_x = pc->resume_at ? pc->resume_x : x;
    int cur_y = pc->resume_at ? pc->resume_y : y;
    size_t i = pc->resume_at;
    pc->resume_at = 0;
    unsigned budget = 2;
    for (; i < len;) {
        uint32_t cp = 0;
        size_t step = re_utf8_read_scalar(text + i, len - i, &cp);
        if (!step || step > len - i) break;

        ui_glyph_metrics_t gm = {0};
        if (vertical) {
            bool rot = vertical_rotate_cp(cp) || (c->flags & RE_PAINT_ROTATE_CW);
            unsigned vf = gflags | (rot ? UI_GLYPH_ROTATE_CW : 0);
            int adv = ui_text_glyph_styled(pc->c, cur_x, cur_y, cp, (unsigned)px,
                                           fg, bg, true, extra_w, vf, &gm);
            int cell_h = rot ? (adv > 0 ? adv : px / 2) : px;
            if (record_map && pc->map && pc->map->count < MOGO_GLYPHS &&
                pc->map->len + 8 < sizeof(pc->map->utf8)) {
                size_t start = pc->map->len;
                pc->map->len += book_txt_utf8_encode(cp, pc->map->utf8 + pc->map->len);
                uint32_t raw_s = 0, raw_e = 0;
                map_source_span(pc->eng, dom, c->node, c->offset + (uint32_t)i, (uint32_t)step, &raw_s, &raw_e);
                pc->map->source[pc->map->count].start = raw_s;
                pc->map->source[pc->map->count].end = raw_e;
                pc->map->cells[pc->map->count++] = (book_layout_glyph_t){
                    start, pc->map->len - start,
                    (int16_t)cur_x, (int16_t)cur_y, (int16_t)px, (int16_t)cell_h
                };
            }
            cur_y += cell_h + pc->tracking;
        } else {
            int baseline = pc->oy + c->baseline;
            int adv = ui_text_glyph_styled(pc->c, cur_x, baseline, cp, (unsigned)px,
                                           fg, bg, true, extra_w, gflags | UI_GLYPH_BASELINE, &gm);
            int draw_y = baseline - (gm.ascent > 0 ? gm.ascent : px * 4 / 5);
            int cell_w = (c->aux && len == step) ? c->box.w : adv;
            int cell_y = (prefs && prefs->body_em && px == prefs->font_px)
                         ? max_i(pc->oy, pc->oy + c->baseline - (c->pattern ? (int)c->pattern : (int)prefs->body_ascent))
                         : draw_y;
            int cell_h = (prefs && prefs->body_em && px == prefs->font_px) ? (int)prefs->body_em : max_i(px, c->box.h);
            if (record_map && pc->map && pc->map->count < MOGO_GLYPHS &&
                pc->map->len + 8 < sizeof(pc->map->utf8)) {
                size_t start = pc->map->len;
                pc->map->len += book_txt_utf8_encode(cp, pc->map->utf8 + pc->map->len);
                uint32_t raw_s = 0, raw_e = 0;
                map_source_span(pc->eng, dom, c->node, c->offset + (uint32_t)i, (uint32_t)step, &raw_s, &raw_e);
                pc->map->source[pc->map->count].start = raw_s;
                pc->map->source[pc->map->count].end = raw_e;
                pc->map->cells[pc->map->count++] = (book_layout_glyph_t){
                    start, pc->map->len - start,
                    (int16_t)(c->aux ? pc->ox + c->box.x : cur_x), (int16_t)cell_y,
                    (int16_t)max_i(1, cell_w), (int16_t)max_i(1, cell_h)
                };
            }
            cur_x += max_i(1, adv + pc->tracking);
        }
        i += step;
        if (pc->slicing && !--budget && i < len) {
            pc->resume_at = i;
            pc->resume_x = cur_x;
            pc->resume_y = cur_y;
            break;
        }
    }
    if (fam_key) ui_text_book_font_select(0u);
    if (pc->resume_at) return;
    if (record_map && pc->map) {
        pc->last_node = c->node;
        pc->last_end = c->offset + (uint32_t)len;
    }
    if (!vertical) {
        int dec = s->value[RE_CSS_TEXT_DECORATION];
        if (dec & RE_CSS_UNDERLINE)
            fill_clipped(pc->c, pc->ox + c->box.x, pc->oy + c->baseline + max_i(1, px / 12),
                         c->box.w, max_i(1, px / 24), fg);
        if (dec & RE_CSS_STRIKE)
            fill_clipped(pc->c, pc->ox + c->box.x, pc->oy + c->baseline - max_i(1, px / 4),
                         c->box.w, max_i(1, px / 24), fg);
    }
}

static mogo_result_t emit_cmd(void *ctx, const re_page_t *page, const re_paint_cmd_t *c) {
    paint_ctx_t *pc = ctx;
    switch (c->kind) {
        case RE_PAINT_RECT_FILL:
            if (!pc->dark) {
                int left = pc->filled_width;
                int width = c->box.w - left;
                if (pc->slicing && c->box.h > 0)
                    width = min_i(width, max_i(1, 32768 / c->box.h));
                fill_clipped(pc->c, pc->ox + c->box.x + left, pc->oy + c->box.y,
                             width, c->box.h, (uint8_t)min_i(15, c->gray));
                pc->filled_width = left + width < c->box.w ? left + width : 0;
            }
            break;
        case RE_PAINT_LINE_RULE:
            paint_rule(pc->c, pc->ox, pc->oy, c->box, pc->dark ? 15 : (uint8_t)min_i(15, c->gray), c->pattern);
            break;
        case RE_PAINT_DECORATED_HEADING:
            if (c->flags & RE_PAINT_CLASSIC_HEADING)
                paint_classic_ornament(pc, c->box, c->aux);
            else
                paint_decorated_heading(pc, c->box, c->aux,
                                        pc->dark ? 15 : (uint8_t)min_i(15, c->gray),
                                        (c->flags & RE_PAINT_VERTICAL) != 0);
            break;
        case RE_PAINT_READING_GUIDE:
            paint_guide_cmd(pc, c);
            break;
        case RE_PAINT_INLINE_IMG:
        case RE_PAINT_BLOCK_IMG:
            paint_image_cmd(pc, page, c);
            break;
        case RE_PAINT_LIST_MARKER: {
            const re_style_t *s = re_css_style(re_page_styles(page), c->node);
            if (s) {
                char buf[24];
                format_marker(buf, c, s);
                paint_text_run(pc, page, c, buf, strlen(buf), false);
            }
            break;
        }
        case RE_PAINT_TEXT_RUN:
        case RE_PAINT_RUBY: {
            if (c->flags & (RE_PAINT_COLLAPSED_SPACE | RE_PAINT_TAB)) {
                if (c->kind == RE_PAINT_TEXT_RUN) record_space_cell(pc, page, c);
                break;
            }
            if (c->flags & RE_PAINT_GENERATED_HYPHEN) {
                paint_text_run(pc, page, c, "-", 1, false);
                break;
            }
            const re_node_t *n = re_dom_node(re_page_dom(page), c->node);
            if (!n || c->offset > n->text_len || c->length > n->text_len - c->offset) break;
            const char *src = re_dom_text(re_page_dom(page), c->node) + c->offset;
            paint_text_run(pc, page, c, src, c->length, c->kind == RE_PAINT_TEXT_RUN);
            break;
        }
        default:
            break;
    }
    return MOGO_OK;
}

static paint_ctx_t paint_context(reader_engine_t *eng, mogo_canvas_t *c, const mogo_type_t *type,
                                 const reader_format_t *fmt, bool dark, mogo_page_map_t *map) {
    if (map) { map->len = map->count = 0; }
    bool ext = type->font_px != 0;
    int ml = ext ? (int)type->margin_left : reader_margin(type->margin);
    int mr = ext ? (int)type->margin_right : reader_margin(type->margin);
    int mt = ext ? (int)type->margin_top : 0;
    int mb = ext ? (int)type->margin_bottom : 0;
    int px = ext ? (int)type->font_px : (int)reader_legacy_px(type->size);
    mogo_body_t body = type->body.bottom ? type->body : (mogo_body_t){ READER_TOP, READER_BOTTOM };
    if (MOGO_WIDTH - ml - mr < px + 16) { ml = 18; mr = 18; }
    if ((body.bottom - body.top) - mt - mb < px * 2) { mt = 0; mb = 0; }
    if (map) map->body = (mogo_body_t){ body.top + mt, body.bottom - mb };

    return (paint_ctx_t){
        .c = c,
        .eng = eng,
        .fmt = fmt,
        .map = map,
        .ox = ml,
        .oy = body.top + mt,
        .tracking = ext ? (int)type->tracking : 0,
        .dark = dark,
        .text_ink = fmt && fmt->title_size ? (fmt->text_ink != 0) : type->text_ink,
        .vertical = eng->vertical,
        .fragment = (uint16_t)eng->chapter_index,
    };
}

struct reader_preview {
    const re_chapter_data_t *owner;
    paint_ctx_t pc;
    re_paint_cursor_t cursor;
    int weight;
    bool done, stopped;
    mogo_canvas_t canvas;
    mogo_page_map_t map;
    uint8_t bits[MOGO_PIXELS / 2];
};

/* Pointer identity is a preview key. Invalidate every borrower before
 * the arena can recycle an address for another page of this chapter. */
static void release_view(reader_engine_t *eng,re_chapter_view_t *view) {
    if (view->page) {
        struct reader_preview *slots[]={eng->preview,eng->recent[0],eng->recent[1]};
        for (unsigned i=0;i<3;i++)
            if (slots[i] && slots[i]->cursor.page==view->page) slots[i]->cursor.page=NULL;
    }
    re_arena_reset(&view->storage);
    *view=(re_chapter_view_t){0};
}

/* A rendered page can be backed by a recent slot as well as the live
 * canvas. Only the exact current page is replaceable without losing a turn. */
static bool displayed_copy(const reader_engine_t *eng, const struct reader_preview *p) {
    return p && p->done && p->owner == eng->chapter.data && p->cursor.page &&
           p->cursor.page == active_page_ptr(eng);
}

bool reader_engine_reserve_space(reader_engine_t *eng) {
    if (eng->lookahead && mogo_available()<EDGE_SPARE+RE_ARENA_REPLAY_PAGE_BUDGET) {
        drop_lookahead(eng);
        eng->lookahead_skip=true;
    }
    /* Protect both directions while paging inside a long chapter. No
     * neighbor map is due until we actually approach a chapter edge. */
    if ((re_chapter_progressive(&eng->chapter) || (eng->is_epub && eng->page_index>=2)) &&
        (re_chapter_pending(&eng->chapter) || eng->page_index+2<eng->page_count) &&
        mogo_available()>=EDGE_SPARE) {
        /* Reserve before the display driver borrows its transient buffers.
         * Otherwise speculative work may evict the immediate reverse page. */
        if (!eng->preview && eng->recent[0] && eng->recent[1] &&
            mogo_available()>=EDGE_SPARE+RE_ARENA_REPLAY_PAGE_BUDGET+sizeof(*eng->preview)) {
            eng->preview=mogo_alloc(sizeof(*eng->preview));
            if (eng->preview) {
                eng->preview->cursor.page=NULL;
                eng->preview->owner=NULL;
                eng->preview->done=false;
            }
        }
        return true;
    }
    size_t need = 2560u * 1024u;
    if (eng->is_epub && eng->chapter_count > 1)
        need = eng->warm_zip ? EDGE_SPARE + EDGE_MAP_BYTES + EDGE_MIN_LAYOUT : 4u * 1024u * 1024u;
    if (mogo_available() >= need) return true;
    /* Keep both chapter layouts and the immediate reverse page. The far
     * edge can reconstruct its pixels when the reading direction changes. */
    struct reader_boundary *far = eng->other.boundary;
    if (far && far->view.preview && eng->page_count > 2 &&
        (eng->other.index < eng->chapter_index ? eng->page_index > 1 :
         eng->page_index + 2 < eng->page_count)) {
        mogo_free(far->view.preview);
        far->view.preview = NULL;
        if (mogo_available() >= need) return true;
    }
    /* The currently displayed pixels become the reverse page on the next
     * turn. Charge the chapter map and layout only in edge_room(), where
     * they are actually requested, not on every poll of an open book. */
    if (eng->warm_zip && mogo_available() >= EDGE_SPARE) return true;
    if (displayed_copy(eng, eng->recent[0])) {
        mogo_free(eng->recent[0]);
        eng->recent[0] = eng->recent[1];
        eng->recent[1] = NULL;
    }
    return mogo_available() >= (eng->warm_zip ? EDGE_SPARE : need);
}

/* The live canvas and hit map already own a copy of this page. A recent
 * slot can also hold the next page on reversal, so check both identities. */
static size_t release_displayed_copy(reader_engine_t *eng, size_t need, size_t available) {
    struct reader_preview *p = eng->recent[0];
    if (!p || available >= need || need - available > sizeof(*p) ||
        !displayed_copy(eng, p)) return available;
    eng->recent[0] = NULL;
    mogo_free(p);
    return mogo_available();
}

static void discard_return_pages(reader_engine_t *eng) {
    struct reader_preview **slots[] = { &eng->preview, &eng->recent[0], &eng->recent[1] };
    for (unsigned i = 0; i < 3; ++i) {
        struct reader_preview *p = *slots[i];
        if (p && p->owner == eng->edge.chapter.data) {
            mogo_free(p);
            *slots[i] = NULL;
        }
    }
    if (!eng->recent[0]) {
        eng->recent[0] = eng->recent[1];
        eng->recent[1] = NULL;
    }
}

/* Keep the scalar offset and pen or completed columns, never a pointer
 * to a decoded command or temporary marker. Replay retries on a yield. */
static mogo_result_t preview_emit(void *ctx, const re_page_t *page, const re_paint_cmd_t *cmd) {
    paint_ctx_t *pc = ctx;
    mogo_result_t result = emit_cmd(pc, page, cmd);
    return pc->resume_at || pc->filled_width || pc->image_row ? MOGO_ERR_NOT_FINISHED : result;
}

static bool preview_matches(const struct reader_preview *p, const re_page_t *page, int weight) {
    return p && page && p->cursor.page == page && p->weight == weight;
}

#ifdef MOGO_ACPU_FONT
typedef struct {
    font_plan_t plan;
    bool book_fonts;
} preview_plan_t;

static mogo_result_t plan_text(void *ctx, const re_page_t *page, const re_paint_cmd_t *cmd) {
    preview_plan_t *p = ctx;
    if (cmd->kind != RE_PAINT_TEXT_RUN ||
        (cmd->flags & (RE_PAINT_CLASSIC_HEADING | RE_PAINT_COLLAPSED_SPACE |
                       RE_PAINT_GENERATED_HYPHEN | RE_PAINT_TAB))) return MOGO_OK;
    const re_style_t *s = re_css_style(re_page_styles(page), cmd->node);
    if (!s || (p->book_fonts && font_family_embedded((uint32_t)s->value[RE_CSS_FONT_FAMILY])))
        return MOGO_OK;
    const re_node_t *n = re_dom_node(re_page_dom(page), cmd->node);
    if (!n || cmd->offset > n->text_len || cmd->length > n->text_len - cmd->offset) return MOGO_OK;
    const char *src = re_dom_text(re_page_dom(page), cmd->node) + cmd->offset;
    unsigned px = style_px(s);
    for (size_t i = 0; i < cmd->length;) {
        uint32_t cp;
        size_t step = re_utf8_read_scalar(src + i, cmd->length - i, &cp);
        if (!step || step > cmd->length - i) break;
        i += step;
        /* Give the worker a lead while the local painter handles the first lines. */
        if (++p->plan.seen > 32) font_prefetch_add(&p->plan, cp, px);
        if (p->plan.seen >= 240 || p->plan.count == FONT_BATCH) return MOGO_ERR_NOT_FINISHED;
    }
    return MOGO_OK;
}
static void plan_preview(const re_page_t *page, bool book_fonts) {
    preview_plan_t plan = { .book_fonts = book_fonts };
    if (!font_prefetch_begin(&plan.plan)) return;
    re_paint_cursor_t cursor;
    re_paint_begin(page, &cursor);
    bool done;
    mogo_result_t rc = re_paint_replay(&cursor, 256, plan_text, &plan, &done);
    font_prefetch_submit(&plan.plan, rc == MOGO_OK || rc == MOGO_ERR_NOT_FINISHED);
}
#endif

static bool warm_page(reader_engine_t *eng, const re_page_t *page, const re_chapter_data_t *owner,
                      const mogo_type_t *type, const reader_format_t *fmt, int weight) {
    if (!page || (!preview_matches(eng->preview, page, weight) && !page_art_ready(eng, page))) {
        mogo_free(eng->preview);
        eng->preview = NULL;
        return false;
    }
    if (preview_matches(eng->recent[0], page, weight) ||
        preview_matches(eng->recent[1], page, weight)) return false;
    struct reader_preview *p = eng->preview;
    if (!p) {
        if (mogo_available() >= sizeof(*p) + 2u * 1024u * 1024u)
            p = mogo_alloc(sizeof(*p));
        /* Under pressure recycle the oldest page before giving up prepainting. */
        if (!p) {
            unsigned i = eng->recent[1] ? 1 : 0;
            p = eng->recent[i];
            if (!i) eng->recent[0] = eng->recent[1];
            eng->recent[1] = NULL;
        }
        if (!p) return false;
        eng->preview = p;
        p->cursor.page = NULL;
    }
    if (p->cursor.page != page || p->weight != weight) {
        p->owner = owner;
        p->canvas = (mogo_canvas_t){ .bits = p->bits, .track_writes = true };
        memset(p->bits, type->dark ? 0 : 255, sizeof(p->bits));
        p->pc = paint_context(eng, &p->canvas, type, fmt, type->dark, &p->map);
        /* Include every possible overhang above the body in the damage. */
        int top = clamp_i(p->pc.oy, 0, MOGO_HEIGHT);
        p->canvas.dirty = (mogo_rect_t){0, top, MOGO_WIDTH, MOGO_HEIGHT - top};
#ifdef MOGO_ACPU_FONT
        plan_preview(page, eng->book_fonts_enabled);
#endif
        re_paint_begin(page, &p->cursor);
        p->weight = weight;
        p->done = p->stopped = false;
    }
    if (p->done || p->stopped) return false;
    p->pc.fmt = fmt;
    p->pc.slicing = true;
    mogo_result_t result = re_paint_replay(&p->cursor, 1, preview_emit, &p->pc, &p->done);
    p->stopped = result != MOGO_OK && result != MOGO_ERR_NOT_FINISHED;
    p->pc.fmt = NULL;
    return !p->done && !p->stopped;
}

/* On a cold open there is no previous speculative frame to move into
 * recent[]. Start in the normal private buffer so the very first direction
 * change can reuse this page too. release_view invalidates scratch keys. */
void reader_engine_prepare_open(reader_engine_t *eng, const mogo_type_t *type,
                                const reader_format_t *fmt, int weight) {
    if (!eng->valid || eng->preview || eng->recent[0] ||
        mogo_available() < EDGE_SPARE + EDGE_MAP_BYTES + EDGE_MIN_LAYOUT +
                           2 * sizeof(struct reader_preview)) return;
    const re_page_t *page = active_page_ptr(eng);
    if (page) warm_page(eng, page, eng->chapter.data, type, fmt, weight);
}

/* The normal preview was just consumed. Keep its recent/return slots and
 * move the predicted cursor and its page storage together, even mid-replay. */
static void promote_lookahead(reader_engine_t *e) {
    if (!e->lookahead || (e->lookahead_index!=e->page_index+1 &&
                          e->lookahead_index+1!=e->page_index)) return;
    if (e->lookahead_view.page) {
        release_view(e,&e->ahead);
        e->ahead=e->lookahead_view;
        e->ahead_index=e->lookahead_index;
        e->lookahead_view=(re_chapter_view_t){0};
    }
    mogo_free(e->preview);
    e->preview=e->lookahead;
    e->lookahead=NULL;
}

bool reader_engine_warm_adjacent(reader_engine_t *eng, const mogo_type_t *type,
                                 const reader_format_t *fmt, int weight, bool backward, size_t before_scan) {
    if (!eng || !eng->valid || !type) return false;
    uint32_t index = backward ? eng->page_index - 1 : eng->page_index + 1;
    if (eng->lookahead && eng->lookahead_index==index) promote_lookahead(eng);
    const re_page_t *page = backward && !eng->page_index ? NULL : re_chapter_page(&eng->chapter, index);
    if (!page && eng->behind.page && eng->behind_index==index) page=eng->behind.page;
    if (!page && index<eng->page_count && re_chapter_progressive(&eng->chapter)) {
        if (!eng->ahead.page || eng->ahead_index!=index) {
            /* Only a preallocated bitmap and a bounded same-chapter view
             * can use the pre-submit sample. Never relax idle admission. */
            bool reserved=eng->preview && before_scan>=EDGE_SPARE+RE_ARENA_REPLAY_PAGE_BUDGET;
            size_t spare=reserved ? SCAN_PAGE_SPARE : EDGE_SPARE;
            if (mogo_available()<spare+RE_ARENA_REPLAY_PAGE_BUDGET) return false;
            scoped_doc_t sd={.is_epub=true};
            metrics_ctx_t mc={.fragment=(uint16_t)eng->chapter_index};
            re_chapter_options_t opt;
            fill_options(type,fmt,&sd,&mc,&opt);
            opt.arena_budget=RE_ARENA_REPLAY_PAGE_BUDGET;
            release_view(eng,&eng->ahead);
            if (re_chapter_materialize(&eng->chapter,index,&opt,&eng->ahead)!=MOGO_OK) return false;
            eng->ahead_index=index;
        }
        page=eng->ahead.page;
    }
    return warm_page(eng, page, eng->chapter.data, type, fmt, weight);
}

bool reader_engine_warm_lookahead(reader_engine_t *e,const mogo_type_t *type,
                                  const reader_format_t *fmt,int weight,bool backward) {
    if (!e || !type || !e->valid || e->seek_pair || e->adjacent_art || e->lookahead_skip ||
        (backward && e->page_index<2)) return false;
    uint32_t index=backward?e->page_index-2:e->page_index+2;
    if (index>=e->page_count) return false;
    if (e->lookahead && (e->lookahead_index!=index || e->lookahead->weight!=weight))
        drop_lookahead(e);
    if (e->lookahead && mogo_available()<EDGE_SPARE) {
        drop_lookahead(e);
        e->lookahead_skip=true;
        return false;
    }
    if (e->lookahead && e->lookahead->done) return false;
    const re_page_t *next=near_page(e,backward?index+1:index-1);
    if (!preview_matches(e->preview,next,weight) || !e->preview->done) return false;
    if (!e->lookahead) {
        const re_page_t *page=re_chapter_page(&e->chapter,index);
        size_t need=EDGE_SPARE+sizeof(*e->lookahead);
        if (!page) need+=RE_ARENA_REPLAY_PAGE_BUDGET;
        if (mogo_available()<need) return false;
        if (!page && re_chapter_progressive(&e->chapter)) {
            scoped_doc_t sd={.is_epub=true};
            metrics_ctx_t mc={.fragment=(uint16_t)e->chapter_index};
            re_chapter_options_t opt;
            fill_options(type,fmt,&sd,&mc,&opt);
            opt.arena_budget=RE_ARENA_REPLAY_PAGE_BUDGET;
            if (re_chapter_materialize(&e->chapter,index,&opt,&e->lookahead_view)==MOGO_OK)
                page=e->lookahead_view.page;
        }
        /* No archive access, image replacement or eviction of a nearer page. */
        if (!page || re_page_has_images(page) || preview_matches(e->recent[0],page,weight) ||
            preview_matches(e->recent[1],page,weight) || mogo_available()<EDGE_SPARE+sizeof(*e->lookahead) ||
            !(e->lookahead=mogo_alloc(sizeof(*e->lookahead)))) {
            drop_lookahead(e);
            e->lookahead_skip=true;
            return false;
        }
        e->lookahead_index=index;
        e->lookahead->cursor.page=NULL;
    }
    const re_page_t *page=e->lookahead_view.page?e->lookahead_view.page:re_chapter_page(&e->chapter,index);
    struct reader_preview *saved=e->preview;
    e->preview=e->lookahead;
    bool more=warm_page(e,page,e->chapter.data,type,fmt,weight);
    e->lookahead=e->preview;
    e->preview=saved;
    if (!more && (!e->lookahead || !e->lookahead->done)) {
        drop_lookahead(e);
        e->lookahead_skip=true;
    }
    return more;
}

/* Before a normal turn, behind holds the immediate return page. A seek
 * leaves the old, usually distant position there. Reuse that single arena
 * without invalidating ahead, and never displace the forward bitmap. */
bool reader_engine_warm_seek_back(reader_engine_t *e,const mogo_type_t *type,
                                  const reader_format_t *fmt,int weight) {
    if (!e || !type || !e->valid || !e->seek_pair || !e->page_index ||
        e->page_index+1>=e->page_count || e->adjacent_art || mogo_available()<EDGE_SPARE)
        return false;
    const re_page_t *forward=near_page(e,e->page_index+1);
    if (!preview_matches(e->preview,forward,weight) || !e->preview->done) return false;
    uint32_t index=e->page_index-1;
    const re_page_t *page=near_page(e,index);
    if (!page) {
        if (mogo_available()<EDGE_SPARE+RE_ARENA_REPLAY_PAGE_BUDGET) return false;
        scoped_doc_t sd={.is_epub=true};
        metrics_ctx_t mc={.fragment=(uint16_t)e->chapter_index};
        re_chapter_options_t opt;
        fill_options(type,fmt,&sd,&mc,&opt);
        opt.arena_budget=RE_ARENA_REPLAY_PAGE_BUDGET;
        release_view(e,&e->behind);
        if (re_chapter_materialize(&e->chapter,index,&opt,&e->behind)!=MOGO_OK) {
            e->seek_pair=false;
            return false;
        }
        e->behind_index=index;
        page=e->behind.page;
    }
    if (!page || !page_art_ready(e,page)) return false;
    unsigned slot=preview_matches(e->recent[0],page,weight) || !e->recent[0]?0:1;
    struct reader_preview *back=e->recent[slot];
    if (back && displayed_copy(e,back)) return false;
    if (!back) {
        if (mogo_available()<EDGE_SPARE+sizeof(*back)) return false;
        back=mogo_alloc(sizeof(*back));
        if (!back) return false;
        back->cursor.page=NULL;
    }
    /* warm_page must always have a private slot, even under pressure.
     * A partial cursor remains usable through reader_engine_use_preview. */
    struct reader_preview *saved=e->preview;
    e->recent[slot]=NULL;
    e->preview=back;
    bool more=warm_page(e,page,e->chapter.data,type,fmt,weight);
    e->recent[slot]=e->preview;
    e->preview=saved;
    if (!more) e->seek_pair=false;
    return more;
}

unsigned reader_engine_edge_stage(const reader_engine_t *eng) {
    const reader_edge_t *e = &eng->edge;
    if (!e->boundary) return e->chapter.data ? 1 : 0;
    if (e->art) return e->art->cursor ? 2 : 3;
    const struct reader_preview *p = e->boundary->view.preview;
    return p && p->done ? 5 : 4;
}

bool reader_engine_warm_boundary(reader_engine_t *eng, const mogo_type_t *type,
                                 const reader_format_t *fmt, int weight) {
    if (!eng || !eng->valid || !eng->edge.boundary || !type) return false;
    if (eng->edge.art) {
        if (eng->edge.art->cursor) return false;
        re_img_key_t key = eng->edge.art->key;
        reader_engine_step_art(&eng->edge.art, &eng->images);
        re_img_view_t view;
        if (!eng->edge.art && !re_img_cache_find(&eng->images, key, &view)) {
            eng->edge.art_done = false;
            eng->edge.art_retry_free = 0;
            eng->edge.art_block = art_fits(&eng->images, key) ? ART_FAILED : ART_FULL;
        }
        return true;
    }
    if (!eng->edge.art_done) return false;
    reader_engine_t *v = &eng->edge.boundary->view;
    const re_page_t *page = re_chapter_page(&eng->edge.chapter, v->page_index);
    if (!page || preview_matches(eng->recent[0], page, weight) ||
        preview_matches(eng->recent[1], page, weight)) return false;
    if (preview_matches(v->preview, page, weight) && (v->preview->done || v->preview->stopped)) return false;
    /* The image cache is read-only for a paint step. Recheck at admission
     * and handoff, as a foreground illustration can evict an idle entry. */
    v->images = eng->images;
    if (v->preview && eng->edge.boundary->image_generation != eng->images.counter &&
        !page_art_ready(v, page)) {
        mogo_free(v->preview);
        v->preview = NULL;
    }
    eng->edge.boundary->image_generation = eng->images.counter;
    /* A speculative boundary may use spare space above the hard reserve.
     * Do not steal the displayed copy just to reserve a second map. */
    if (!v->preview && page_art_ready(v, page)) {
        size_t free_bytes = mogo_available();
        if (free_bytes < EDGE_SPARE + sizeof(*v->preview) && eng->recent[1] && edge_near(eng)) {
            v->preview = eng->recent[1];
            eng->recent[1] = NULL;
        }
        if (v->preview) v->preview->cursor.page = NULL;
    }
    bool more = warm_page(v, page, eng->edge.chapter.data, type, fmt, weight);
    v->images = (re_img_cache_t){0};
    return more;
}

static void exchange_bytes(void *a, void *b, size_t n) {
    unsigned char *x = a, *y = b;
    for (size_t i = 0; i < n; ++i) {
        unsigned char tmp = x[i];
        x[i] = y[i];
        y[i] = tmp;
    }
}

bool reader_engine_cross(reader_engine_t *eng, const char *path, mogo_page_source_t *src,
                         mogo_position_t *pos, const mogo_type_t *type, const reader_format_t *fmt,
                         unsigned font_gen, bool last) {
    if (!eng || !eng->valid || !eng->is_epub || !path || strcmp(eng->book_path, path) ||
        !src || !src->resident || !src->epub || !pos || pos->offset || !type ||
        eng->style_sig != reader_engine_style_sig(type, fmt, font_gen) ||
        src->chapters != eng->chapter_count) return false;
    if (last ? (eng->page_index || pos->chapter + 1 != eng->chapter_index) :
               (eng->page_index + 1 != eng->page_count || pos->chapter != eng->chapter_index + 1))
        return false;
    drop_adjacent_art(eng);
    drop_lookahead(eng);
    if (eng->other.chapter.data && eng->other.index == pos->chapter) swap_edges(eng);
    struct reader_boundary *b = eng->edge.boundary;
    if (!b || !eng->edge.chapter.data || b->book != src->epub || eng->edge.index != pos->chapter)
        return false;
    reader_engine_t *v = &b->view;
    const re_page_t *page = re_chapter_page(&eng->edge.chapter, v->page_index);
    if (!page || v->chapter_index != pos->chapter ||
        v->page_index != (last ? v->page_count - 1 : find_page_for_offset(v, 0))) return false;
    if (eng->edge.art) {
        turn_mark(TT_DATA);
        turn_mark(TT_IMAGES);
        if (eng->edge.art->cursor)
            resume_art(&eng->edge.art, path, NULL, NULL);
        while (eng->edge.art) reader_engine_step_art(&eng->edge.art, &eng->images);
    }
    v->images = eng->images;
    bool ready = page_art_ready(v, page);
    v->images = (re_img_cache_t){0};
    if (!ready) return false;

    /* All fallible checks precede ownership transfer. The active book keeps
     * its navigation, style, font generation, image cache and recent frames. */
    turn_mark(TT_DATA);
    reader_engine_note_close(eng);
    /* The far side of the old chapter is no longer adjacent. */
    drop_other(eng);
    /* Count scratch space before deciding whether a reverse turn can
     * reuse the chapter. Prefer its text and layout over an older frame. */
    mogo_free(eng->preview);
    eng->preview = NULL;
    const size_t return_space = 3u * 1024u * 1024u;
    bool eligible = eng->chapter.storage.committed <= 1024u * 1024u &&
                    eng->chapter_end <= 64u * 1024u &&
                    re_chapter_page(&eng->chapter, eng->page_index);
    size_t available = mogo_available();
    if (eligible && available < return_space && eng->recent[1] &&
        return_space - available <= sizeof(*eng->recent[1]) &&
        eng->recent[1]->cursor.page != page) {
        mogo_free(eng->recent[1]);
        eng->recent[1] = NULL;
        available = mogo_available();
    }
    bool retain = eligible && available >= return_space;
    release_view(eng,&eng->materialized);
    release_view(eng,&eng->ahead);
    release_view(eng,&eng->behind);
    exchange_bytes(&eng->chapter, &eng->edge.chapter, sizeof eng->chapter);
    exchange_bytes(&src->bytes, &b->bytes, sizeof src->bytes);
#define SWAP_FIELD(field) exchange_bytes(&eng->field, &v->field, sizeof eng->field)
    SWAP_FIELD(chapter_entry);
    SWAP_FIELD(chapter_index);
    SWAP_FIELD(chapter_end);
    SWAP_FIELD(page_index);
    SWAP_FIELD(page_count);
    SWAP_FIELD(page_offsets);
    SWAP_FIELD(page_offsets_cap);
    SWAP_FIELD(pos_map_arena);
    SWAP_FIELD(pos_map);
    SWAP_FIELD(has_pos_map);
#undef SWAP_FIELD
    src->len = src->source_size = src->end = eng->chapter_end;
    eng->edge.index = v->chapter_index;
    eng->edge.art_retry_free = 0;
    eng->edge.art_block = ART_CLEAR;
    eng->edge.returning = eng->edge.art_done = true;
    eng->edge.tried = false;
    ++eng->generation;
    eng->preview = v->preview;
    v->preview = NULL;
    if (eng->preview) eng->preview->pc.eng = eng;
    if (last) pos->offset = reader_engine_page_start_offset(eng);
    if (!retain) drop_neighbor(eng);
    turn_neighbor(2);
    turn_mark(TT_CLOSE);
    return true;
}

bool reader_engine_use_preview(reader_engine_t *eng, mogo_canvas_t *c, int header_end,
                               const reader_format_t *fmt, int weight, mogo_page_map_t *map) {
    const re_page_t *page = active_page_ptr(eng);
    if (!page || !map || !c || c->rotation || !c->bits) return false;
    struct reader_preview *p = eng->preview;
    if (!preview_matches(p, page, weight)) {
        p = preview_matches(eng->recent[0], page, weight) ? eng->recent[0] : eng->recent[1];
        if (!preview_matches(p, page, weight)) return false;
    }
    if (header_end > (p->canvas.dirty.y & ~1)) return false;
    bool partial = !p->done;
    if (partial) {
        if (!page_art_ready(eng, page)) return false;
        /* Finish in the private buffer so a reverse turn can reuse this page.
         * A late overhang must never erase the live header. */
        p->pc.slicing = false;
        p->pc.fmt = fmt;
        mogo_result_t err = re_paint_replay(&p->cursor, UINT32_MAX, emit_cmd, &p->pc, &p->done);
        p->pc.fmt = NULL;
        if (err != MOGO_OK || !p->done) {
            p->cursor.page = NULL;
            return false;
        }
    }
    int first = p->canvas.dirty.y & ~1;
    if (header_end > first) return false;
    /* Each column starts on a complete GRAY4 byte below the header. */
    for (unsigned x = 0; x < MOGO_WIDTH; ++x) {
        size_t off = (x * MOGO_HEIGHT + first) / 2;
        memcpy(c->bits + off, p->bits + off, (MOGO_HEIGHT - first) / 2);
    }
    map->body = p->map.body;
    map->count = p->map.count;
    map->len = p->map.len;
    memcpy(map->cells, p->map.cells, map->count * sizeof(*map->cells));
    memcpy(map->source, p->map.source, map->count * sizeof(*map->source));
    memcpy(map->utf8, p->map.utf8, map->len);
    if (p == eng->preview) {
        turn_preview(partial ? 1 : 2);
        eng->preview = eng->recent[1];
        /* Preserve the displaced edge in the existing boundary slot. It can
         * survive several turns without replaying glyphs or adding a slot. */
        if (eng->preview && eng->edge.boundary && !eng->edge.boundary->view.preview &&
            eng->preview->owner == eng->edge.chapter.data && eng->preview->done &&
            eng->preview->cursor.page == re_chapter_page(&eng->edge.chapter, eng->edge.boundary->view.page_index)) {
            eng->edge.boundary->view.preview = eng->preview;
            eng->edge.boundary->image_generation = eng->images.counter;
            eng->preview = NULL;
        }
        eng->recent[1] = eng->recent[0];
        eng->recent[0] = p;
    } else {
        turn_preview(3);
        if (p == eng->recent[1]) {
            eng->recent[1] = eng->recent[0];
            eng->recent[0] = p;
        }
    }
    promote_lookahead(eng);
    map->utf8[map->len] = 0;
    return true;
}

bool reader_engine_paint(reader_engine_t *eng, mogo_canvas_t *c, const mogo_type_t *type,
                         const reader_format_t *fmt, bool dark, mogo_page_map_t *map) {
    const re_page_t *page = active_page_ptr(eng);
    if (!page || !c || !type) return false;
#ifdef MOGO_ACPU_FONT
    /* A cold foreground miss can overlap later glyphs with the first lines.
     * The local renderer never waits for the worker. */
    if (map && (!eng->preview || eng->preview->cursor.page != page))
        plan_preview(page, eng->book_fonts_enabled);
#endif
    paint_ctx_t pc = paint_context(eng, c, type, fmt, dark, map);
    re_paint_cursor_t cur;
    re_paint_begin(page, &cur);
    bool done = false;
    mogo_result_t err = re_paint_replay(&cur, UINT32_MAX, emit_cmd, &pc, &done);
    if (map) map->utf8[map->len] = 0;
    return err == MOGO_OK;
}

/* ---- 脚注弹层与文内跳转栈 / Footnote popup sheet and return history ---- */

typedef struct {
    reader_engine_t *eng;
    const re_doc_t *doc;
    uint16_t fragment;
} note_load_ctx_t;

static mogo_result_t note_load_target(void *ctx, uint16_t origin, const char *href,
                                      re_note_destination_t *out) {
    note_load_ctx_t *nc = ctx;
    if (!nc->doc || !href || !*href) return MOGO_ERR_NOT_FOUND;
    const char *src_path = nc->doc->ops && nc->doc->ops->path
                           ? nc->doc->ops->path(nc->doc->state, origin) : NULL;
    size_t fragment = origin;
    char wanted[RE_ZIP_PATH_CAP];
    if (*href != '#') {
        if (!src_path || !re_zip_path_resolve(src_path, href, wanted)) return MOGO_ERR_NOT_FOUND;
        size_t total = re_doc_count(nc->doc);
        for (fragment = 0; fragment < total && fragment <= UINT16_MAX; fragment++) {
            const char *p = nc->doc->ops->path(nc->doc->state, fragment);
            if (p && !strcmp(p, wanted)) break;
        }
        if (fragment >= total || fragment > UINT16_MAX) return MOGO_ERR_NOT_FOUND;
    }
    re_arena_init(&nc->eng->note_target, RE_ARENA_BLOCK_SMALL, RE_VIEW_NOTE_BUDGET, RE_ARENA_READER_RESERVE);
    re_html_slice_t slice = {0};
    uint32_t node = 0;
    char anchor[RE_NOTE_ID_BYTES];
    mogo_result_t err = strchr(href, '#')
        ? (re_footnote_anchor(href, anchor)
           ? re_html_find_slice(nc->doc, fragment, anchor, UINT32_MAX, &nc->eng->note_target, &slice, &node)
           : MOGO_ERR_NOT_FOUND)
        : re_html_read_slice(nc->doc, fragment, 0, &nc->eng->note_target, &slice);
    if (err == MOGO_OK) {
        *out = (re_note_destination_t){
            .dom = slice.dom,
            .path = nc->doc->ops->path ? nc->doc->ops->path(nc->doc->state, fragment) : NULL,
            .fragment = (uint16_t)fragment,
            .node = node,
        };
    }
    return err;
}

static mogo_result_t keep_note_page(void *ctx, uint32_t index, const re_page_t *page) {
    reader_engine_t *eng = ctx;
    if (index >= RE_VIEW_NOTE_PAGES) return MOGO_ERR_INVALID_SIZE;
    mogo_result_t err = re_page_clone(&eng->note_layout, page, &eng->note_pages[index]);
    if (err == MOGO_OK) eng->note_count = index + 1;
    return err;
}

static mogo_result_t measure_note_bottom(void *ctx, const re_page_t *page, const re_paint_cmd_t *c) {
    (void)page;
    int *bottom = ctx;
    if (c->box.y + c->box.h > *bottom) *bottom = c->box.y + c->box.h;
    return MOGO_OK;
}

uint32_t reader_engine_link_hit(const reader_engine_t *eng, const mogo_type_t *type, int x, int y) {
    const re_page_t *page = active_page_ptr(eng);
    if (!page || !type) return 0;
    bool ext = type->font_px != 0;
    int ml = ext ? (int)type->margin_left : reader_margin(type->margin);
    int mr = ext ? (int)type->margin_right : reader_margin(type->margin);
    int mt = ext ? (int)type->margin_top : 0;
    int mb = ext ? (int)type->margin_bottom : 0;
    int px = ext ? (int)type->font_px : (int)reader_legacy_px(type->size);
    mogo_body_t body = type->body.bottom ? type->body : (mogo_body_t){ READER_TOP, READER_BOTTOM };
    if (MOGO_WIDTH - ml - mr < px + 16) ml = 18;
    if ((body.bottom - body.top) - mt - mb < px * 2) mt = 0;

    return re_page_hit(page, x - ml, y - (body.top + mt));
}

reader_engine_link_t reader_engine_tap_link(reader_engine_t *eng, const char *path,
                                            const mogo_page_source_t *src, int x, int y,
                                            const mogo_type_t *type, const reader_format_t *fmt,
                                            mogo_position_t *jump_pos) {
    const re_page_t *page = active_page_ptr(eng);
    uint32_t hit = reader_engine_link_hit(eng, type, x, y);
    if (!hit) return RE_ENGINE_LINK_NONE;

    scoped_doc_t sd;
    re_doc_t doc;
    if (!scoped_open(&sd, path, src, NULL, &doc)) return RE_ENGINE_LINK_NONE;
    reader_engine_note_close(eng);
    note_load_ctx_t nc = { eng, &doc, (uint16_t)eng->chapter_index };
    const char *src_path = doc.ops->path ? doc.ops->path(doc.state, eng->chapter_index) : NULL;
    re_note_result_t res = {0};
    mogo_result_t err = re_footnote_resolve(re_page_dom(page), (uint16_t)eng->chapter_index,
                                            src_path, hit, note_load_target, &nc, &res);
    if (err != MOGO_OK) {
        reader_engine_note_close(eng);
        scoped_close(&sd);
        return RE_ENGINE_LINK_NONE;
    }
    if (res.kind == RE_LINK_EXTERNAL) {
        reader_engine_note_close(eng);
        scoped_close(&sd);
        return RE_ENGINE_LINK_EXTERNAL;
    }
    if (res.kind == RE_LINK_JUMP && res.has_landing) {
        re_xpointer_t origin = {0};
        if (re_chapter_page_start(&eng->chapter, eng->page_index, &origin))
            re_nav_push(&eng->nav_stack, &origin);
        reader_engine_note_close(eng);
        scoped_close(&sd);
        if (jump_pos) {
            jump_pos->chapter = res.landing.fragment;
            jump_pos->offset = 0;
        }
        return RE_ENGINE_LINK_JUMPED;
    }
    if (res.kind != RE_LINK_NOTE) {
        reader_engine_note_close(eng);
        scoped_close(&sd);
        return RE_ENGINE_LINK_NONE;
    }

    int cap = MOGO_HEIGHT / 2;
    eng->note_sheet = (mogo_rect_t){ 0, MOGO_HEIGHT - cap, MOGO_WIDTH, cap };
    eng->note_body = (mogo_rect_t){ 44, eng->note_sheet.y + 84, MOGO_WIDTH - 88, cap - 84 - 76 };
    re_arena_init(&eng->note_layout, RE_ARENA_BLOCK_SMALL, RE_VIEW_NOTE_BUDGET, RE_ARENA_READER_RESERVE);

    unsigned px = type->font_px ? type->font_px : reader_legacy_px(type->size);
    unsigned note_px = (px * 8u + 5u) / 10u;
    note_px = (unsigned)clamp_i((int)note_px, 28, 48);
    re_css_prefs_t np = {
        .book_style = fmt && fmt->title_size ? (fmt->book_styles != 0) : true,
        .force_size = true,
        .font_px = (uint16_t)note_px,
        .line_percent = 125,
        .antialias = true,
    };
    re_arena_t rules;
    re_arena_init(&rules, RE_ARENA_BLOCK_SMALL, 256u * 1024u, RE_ARENA_READER_RESERVE);
    re_css_t *css = np.book_style ? re_css_create(&rules) : NULL;
    if (css) (void)re_css_add_dom(css, &doc, res.has_landing ? res.landing.fragment : (uint16_t)eng->chapter_index, res.view.dom);
    re_css_styles_t *styles = NULL;
    bool ok = re_css_compute(&eng->note_layout, css, res.view.dom, &np, &styles) == MOGO_OK;
    re_arena_reset(&rules);

    if (ok) {
        metrics_ctx_t mc = { .doc = &doc, .fragment = res.has_landing ? res.landing.fragment : (uint16_t)eng->chapter_index };
        re_layout_geometry_t ngeo = {
            .width = (uint16_t)eng->note_body.w,
            .height = (uint16_t)eng->note_body.h,
            .hide_images = true,
            .english_hyphen = true,
        };
        re_layout_metrics_t nmet = { .ctx = &mc, .glyph = engine_glyph, .hyphen = book_hyphen_en_breaks };
        ok = re_layout_h(res.view.dom, styles, mc.fragment, &res.view, &ngeo, &nmet, keep_note_page, eng) == MOGO_OK &&
             eng->note_count > 0;
    }
    scoped_close(&sd);
    if (!ok) {
        reader_engine_note_close(eng);
        return RE_ENGINE_LINK_NONE;
    }
    if (eng->note_count == 1) {
        int bottom = 0; bool done = false;
        re_paint_cursor_t cur;
        re_paint_begin(eng->note_pages[0], &cur);
        if (re_paint_replay(&cur, UINT32_MAX, measure_note_bottom, &bottom, &done) == MOGO_OK && done) {
            int trim = eng->note_body.h - bottom - 16;
            if (trim > 0) {
                eng->note_sheet.y += trim;
                eng->note_sheet.h -= trim;
                eng->note_body.y += trim;
                eng->note_body.h -= trim;
            }
        }
    }
    eng->note_landing = res.landing;
    eng->note_allow_jump = res.has_landing;
    eng->note_plain = !res.has_landing;
    eng->note_page = 0;
    eng->note_open = true;
    return RE_ENGINE_LINK_NOTE_OPENED;
}

static mogo_rect_t note_control_rect(const reader_engine_t *eng, reader_note_action_t act) {
    if (!eng || !eng->note_open) return (mogo_rect_t){0};
    if (act == RE_NOTE_ACT_JUMP && !eng->note_allow_jump) return (mogo_rect_t){0};
    int cols = eng->note_allow_jump ? 3 : 2;
    int part = eng->note_sheet.w / cols;
    int idx = act == RE_NOTE_ACT_PREV ? 0 : act == RE_NOTE_ACT_NEXT ? 1 : 2;
    return (mogo_rect_t){ eng->note_sheet.x + idx * part, eng->note_sheet.y + eng->note_sheet.h - 68, part, 68 };
}

void reader_engine_note_paint(const reader_engine_t *eng, mogo_canvas_t *c, bool english) {
    if (!eng || !eng->note_open || !c || eng->note_page >= eng->note_count) return;
    mogo_rect_t s = eng->note_sheet;
    round_fill_raw(c, s.x, s.y, s.w, s.h + 16, 18, 5);
    round_fill_raw(c, s.x + 2, s.y + 2, s.w - 4, s.h + 14, 16, 15);
    ui_line(c, s.x + s.w / 2, s.y + 44, s.w - 80, 52, 30, english ? "Footnote" : "注释", ALIGN_CENTER, 0, 15);
    fill_clipped(c, s.x + 36, s.y + 76, s.w - 72, 1, 11);

    paint_ctx_t pc = {
        .c = c, .eng = eng, .ox = eng->note_body.x, .oy = eng->note_body.y,
        .dark = false, .text_ink = true,
    };
    re_paint_cursor_t cur;
    re_paint_begin(eng->note_pages[eng->note_page], &cur);
    bool done = false;
    (void)re_paint_replay(&cur, UINT32_MAX, emit_cmd, &pc, &done);

    if (eng->note_plain && eng->note_count == 1) {
        ui_line(c, s.x + s.w / 2, s.y + s.h - 34, s.w - 84, 40, 24,
                english ? "Tap anywhere to close" : "点击任意处关闭", ALIGN_CENTER, 5, 15);
        return;
    }
    const char *labels[3] = {
        english ? "Prev" : "上一页",
        english ? "Next" : "下一页",
        english ? "Go to note" : "跳转原处"
    };
    reader_note_action_t acts[3] = { RE_NOTE_ACT_PREV, RE_NOTE_ACT_NEXT, RE_NOTE_ACT_JUMP };
    for (int i = 0; i < 3; i++) {
        if ((acts[i] == RE_NOTE_ACT_PREV && eng->note_page == 0) ||
            (acts[i] == RE_NOTE_ACT_NEXT && eng->note_page + 1 >= eng->note_count)) continue;
        mogo_rect_t r = note_control_rect(eng, acts[i]);
        if (!r.w) continue;
        r.x += 12; r.y += 6; r.w -= 24; r.h -= 14;
        round_fill_raw(c, r.x, r.y, r.w, r.h, 12, 5);
        round_fill_raw(c, r.x + 2, r.y + 2, r.w - 4, r.h - 4, 10, 15);
        ui_line(c, r.x + r.w / 2, r.y + r.h / 2, r.w - 16, r.h - 8, 24, labels[i], ALIGN_CENTER, 0, 15);
    }
}

reader_note_action_t reader_engine_note_hit(const reader_engine_t *eng, int x, int y) {
    if (!eng || !eng->note_open) return RE_NOTE_ACT_NONE;
    mogo_rect_t s = eng->note_sheet;
    if (y < s.y) return RE_NOTE_ACT_DISMISS;
    reader_note_action_t acts[3] = { RE_NOTE_ACT_PREV, RE_NOTE_ACT_NEXT, RE_NOTE_ACT_JUMP };
    for (int i = 0; i < 3; i++) {
        if ((acts[i] == RE_NOTE_ACT_PREV && eng->note_page == 0) ||
            (acts[i] == RE_NOTE_ACT_NEXT && eng->note_page + 1 >= eng->note_count)) continue;
        mogo_rect_t r = note_control_rect(eng, acts[i]);
        if (r.w && x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) return acts[i];
    }
    return eng->note_plain && eng->note_count == 1 ? RE_NOTE_ACT_DISMISS : RE_NOTE_ACT_NONE;
}

bool reader_engine_note_step(reader_engine_t *eng, int dir) {
    if (!eng || !eng->note_open || !dir) return false;
    if (dir < 0 && eng->note_page > 0) { eng->note_page--; return true; }
    if (dir > 0 && eng->note_page + 1 < eng->note_count) { eng->note_page++; return true; }
    return false;
}

bool reader_engine_note_jump(reader_engine_t *eng, const char *path, const mogo_page_source_t *src,
                             const mogo_type_t *type, const reader_format_t *fmt,
                             mogo_position_t *out_pos) {
    if (!eng || !eng->note_open || !eng->note_allow_jump) return false;
    re_xpointer_t landing = eng->note_landing;
    re_xpointer_t origin = {0};
    if (re_chapter_page_start(&eng->chapter, eng->page_index, &origin))
        re_nav_push(&eng->nav_stack, &origin);
    reader_engine_note_close(eng);
    mogo_position_t p = { landing.fragment, 0 };
    if (!reader_engine_load(eng, path, src, &p, type, fmt, eng->font_gen, false)) return false;
    if (!reader_engine_paginate(eng,type,fmt,RE_CHAPTER_PAGE_LIMIT,NULL,NULL)) return false;
    uint32_t located = 0;
    if (re_chapter_locate(&eng->chapter, &landing, &located) && located < eng->page_count)
        (void)reader_engine_goto_page(eng, path, src, located, type, fmt, &p);
    if (out_pos) *out_pos = p;
    return true;
}

bool reader_engine_has_return(const reader_engine_t *eng) {
    re_xpointer_t dummy;
    return eng && eng->valid && re_nav_peek(&eng->nav_stack, &dummy);
}

mogo_rect_t reader_engine_return_rect(const reader_engine_t *eng) {
    int y = eng && eng->body.bottom ? eng->body.bottom - 72 : READER_BOTTOM - 72;
    return (mogo_rect_t){ MOGO_WIDTH - 196, y, 168, 52 };
}

void reader_engine_return_paint(const reader_engine_t *eng, mogo_canvas_t *c, bool english) {
    if (!reader_engine_has_return(eng) || !c) return;
    mogo_rect_t r = reader_engine_return_rect(eng);
    round_fill_raw(c, r.x, r.y, r.w, r.h, 26, 0);
    round_fill_raw(c, r.x + 2, r.y + 2, r.w - 4, r.h - 4, 24, 15);
    ui_line(c, r.x + r.w / 2, r.y + r.h / 2, r.w - 20, r.h - 10, 22,
            english ? "Back" : "返回原处", ALIGN_CENTER, 0, 15);
}

bool reader_engine_return_hit(const reader_engine_t *eng, int x, int y) {
    if (!reader_engine_has_return(eng)) return false;
    mogo_rect_t r = reader_engine_return_rect(eng);
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

bool reader_engine_return_back(reader_engine_t *eng, const char *path, const mogo_page_source_t *src,
                               const mogo_type_t *type, const reader_format_t *fmt,
                               mogo_position_t *out_pos) {
    re_xpointer_t origin = {0};
    if (!eng || !re_nav_peek(&eng->nav_stack, &origin)) return false;
    mogo_position_t p = { origin.fragment, 0 };
    if (!reader_engine_load(eng, path, src, &p, type, fmt, eng->font_gen, false)) return false;
    if (!reader_engine_paginate(eng,type,fmt,RE_CHAPTER_PAGE_LIMIT,NULL,NULL)) return false;
    uint32_t located = 0;
    if (re_chapter_locate(&eng->chapter, &origin, &located) && located < eng->page_count)
        (void)reader_engine_goto_page(eng, path, src, located, type, fmt, &p);
    re_nav_consume(&eng->nav_stack, &origin);
    if (out_pos) *out_pos = p;
    return true;
}

typedef struct {
    reader_text_t *out;
    uint32_t block,node,end;
} speech_text_t;

static mogo_result_t speech_command(void *context,const re_page_t *page,const re_paint_cmd_t *cmd) {
    speech_text_t *s=context;
    if (cmd->kind!=RE_PAINT_TEXT_RUN || (cmd->flags&RE_PAINT_GENERATED_HYPHEN) || s->out->more)
        return MOGO_OK;
    const re_dom_t *dom=re_page_dom(page);
    const re_node_t *node=re_dom_node(dom,cmd->node);
    if (!node || cmd->offset>node->text_len || cmd->length>node->text_len-cmd->offset) return MOGO_OK;
    uint32_t block=block_ancestor(dom,re_page_styles(page),cmd->node);
    if ((s->block && block && block!=s->block) ||
        (s->node==cmd->node && cmd->offset>s->end && span_has_break(dom,cmd->node,s->end,cmd->offset)))
        reader_text_append(s->out,"\n",1);
    if (cmd->flags&(RE_PAINT_COLLAPSED_SPACE|RE_PAINT_TAB)) reader_text_append(s->out," ",1);
    else if (cmd->length) reader_text_append(s->out,re_dom_text(dom,cmd->node)+cmd->offset,cmd->length);
    s->block=block;
    s->node=cmd->node;
    s->end=cmd->offset+cmd->length;
    return MOGO_OK;
}

static bool speech_page(void *out,const re_page_t *page) {
    if (!page) return false;
    speech_text_t s={.out=out};
    re_paint_cursor_t cur;
    re_paint_begin(page,&cur);
    bool done=false;
    return re_paint_replay(&cur,UINT32_MAX,speech_command,&s,&done)==MOGO_OK && done;
}

bool reader_engine_text(reader_engine_t *e,const mogo_type_t *type,
                        const reader_format_t *fmt,bool ahead,reader_text_t *out) {
    if (!e || !e->valid || !out) return false;
    uint32_t index=e->page_index+(ahead?1:0);
    if (index>=e->page_count) return false;
    const re_page_t *page=ahead?re_chapter_page(&e->chapter,index):active_page_ptr(e);
    if (!page && e->ahead.page && e->ahead_index==index) page=e->ahead.page;
    re_chapter_view_t scratch={0};
    if (!page && ahead && re_chapter_progressive(&e->chapter)) {
        scoped_doc_t sd={.is_epub=true};
        metrics_ctx_t mc={.fragment=(uint16_t)e->chapter_index};
        re_chapter_options_t opt;
        fill_options(type,fmt,&sd,&mc,&opt);
        opt.arena_budget=RE_ARENA_REPLAY_PAGE_BUDGET;
        if (re_chapter_materialize(&e->chapter,index,&opt,&scratch)==MOGO_OK) page=scratch.page;
    }
    bool done=speech_page(out,page);
    re_arena_reset(&scratch.storage);
    return done;
}

bool reader_engine_chapter_text(reader_engine_t *e,const mogo_page_source_t *src,
    const mogo_type_t *type,const reader_format_t *fmt,reader_text_t *out,
    bool (*cancel)(void *),void *ctx) {
    if (!e || !e->valid || !src || !type || !out || !cancel || cancel(ctx) ||
        e->page_index+1!=e->page_count || re_chapter_pending(&e->chapter) ||
        e->chapter_count!=src->chapters || e->chapter_index+1>=e->chapter_count ||
        e->chapter_index>=UINT16_MAX || e->style_sig!=reader_engine_style_sig(type,fmt,e->font_gen))
        return false;
    uint16_t target=(uint16_t)(e->chapter_index+1);
    if (e->is_epub && src->epub) {
        const reader_edge_t *edge=e->edge.index==target?&e->edge:&e->other;
        const struct reader_boundary *b=edge->boundary;
        if (edge->index==target && b && b->book==src->epub && b->view.chapter_index==target &&
            b->view.page_index==find_page_for_offset(&b->view,0))
            return speech_page(out,re_chapter_page(&edge->chapter,b->view.page_index));
    } else if (!e->is_txt || !src->index || target>=src->index->count) return false;

    // A cold preview borrows the book index, never the live TXT byte map.
    // Bound both the uncompressed input and temporary layout independently.
    size_t available=mogo_available();
    if (available<EDGE_SPARE+EDGE_MIN_LAYOUT) return false;
    scoped_doc_t sd={.path=e->book_path,.src=src,.is_epub=e->is_epub,.is_txt=e->is_txt};
    re_doc_t doc={.ops=&k_doc_ops,.state=&sd,.format=e->is_epub?RE_DOC_EPUB:RE_DOC_TXT};
    bool ok=false;
    size_t bytes=0;
    if (e->is_epub) {
        if (e->warm_zip) {
            if (!re_zip_resume_idle(e->warm_zip,e->book_path,cancel,ctx)) return false;
            sd.zip=e->warm_zip;
            e->warm_zip=NULL;
        } else if (available<4u*1024u*1024u ||
                   re_zip_open_idle(e->book_path,&sd.zip,cancel,ctx)!=MOGO_OK) return false;
        if (!epub_matches(src->epub,sd.zip)) {
            scoped_close(&sd);
            return false;
        }
        const char *entry=doc_path(&sd,target);
        int id=entry?re_zip_find_compat(sd.zip,entry):-1;
        if (id>=0) bytes=re_zip_entry_size(sd.zip,id);
    } else {
        const mogo_index_t *idx=src->index;
        uint32_t end=target+1u<idx->count?idx->items[target+1].source:idx->total;
        if (end>idx->items[target].source) bytes=end-idx->items[target].source;
    }
    available=mogo_available();
    if (bytes && bytes<=64u*1024u && available>=EDGE_SPARE+EDGE_MIN_LAYOUT && !cancel(ctx)) {
        metrics_ctx_t mc={.doc=&doc,.fragment=target};
        re_chapter_options_t opt;
        fill_options(type,fmt,&sd,&mc,&opt);
        opt.arena_budget=available-EDGE_SPARE;
        if (opt.arena_budget>EDGE_MAX_LAYOUT) opt.arena_budget=EDGE_MAX_LAYOUT;
        opt.cancelled=cancel;
        opt.cancel_ctx=ctx;
        ok=re_chapter_visit_first(&doc,target,&opt,speech_page,out) && !cancel(ctx) &&
           (!sd.zip || !re_zip_was_interrupted(sd.zip));
    }
    if (sd.zip && re_zip_park(sd.zip)) {
        e->warm_zip=sd.zip;
        sd.zip=NULL;
    }
    scoped_close(&sd);
    return ok;
}
