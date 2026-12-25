// SPDX-License-Identifier: GPL-3.0-only
#include "palm_reader.h"
#include "mogo_memory.h"
#include "mobi_codec.h"
#include "re_html_entity.h"
#include "re_legacy_text.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <limits.h>

enum { PALM_MAX=2*1024*1024, RECORD_LIMIT=65536, MAX_DICTIONARIES=32, PALM_FLOW_MAX=1024 };
static uint32_t be16(const unsigned char *p) { return (p[0]<<8)|p[1]; }
static uint32_t be32(const unsigned char *p) { return (be16(p)<<16)|be16(p+2); }
static bool read_at(FILE *f,uint32_t pos,void *dst,size_t n) {
    return pos<=INT32_MAX && !fseek(f,pos,SEEK_SET) && fread(dst,1,n,f)==n;
}
static bool strip_extra(const uint8_t *data,size_t *len,uint16_t flags) {
    for (unsigned bit=15;bit;bit--) if (flags&(1u<<bit)) {
        size_t count=0,total=0;
        for (;;) {
            if (count>=*len || count==4) return false;
            uint8_t byte=data[*len-count-1];
            total|=(size_t)(byte&127)<<(count*7);
            count++;
            if (byte&128) break;
        }
        if (total<count || total>*len) return false;
        *len-=total;
    }
    if (flags&1) {
        if (!*len) return false;
        size_t overlap=(data[*len-1]&3)+1;
        if (overlap>*len) return false;
        *len-=overlap;
    }
    return true;
}

void mogo_palm_meta_free(mogo_palm_meta_t *meta) {
    if (!meta) return;
    mogo_free(meta->flows);
    meta->flows = NULL;
    meta->flow_count = 0;
}

static bool parse_fdst(FILE *f, const uint32_t *offset, unsigned count,
                       unsigned fdst_rec, uint32_t header_text,
                       mogo_palm_flow_t **out_flows, uint32_t *out_count, uint32_t *out_total) {
    *out_flows = NULL;
    *out_count = 0;
    *out_total = header_text;
    if (fdst_rec >= count) return false;
    size_t len = offset[fdst_rec + 1] - offset[fdst_rec];
    if (len < 12u || len > 128u * 1024u) return false;
    uint8_t *raw = mogo_alloc(len);
    if (!raw) return false;
    bool ok = read_at(f, offset[fdst_rec], raw, len) && !memcmp(raw, "FDST", 4);
    uint32_t off = ok ? be32(raw + 4) : 0;
    uint32_t fcnt = ok ? be32(raw + 8) : 0;
    if (!ok || !fcnt || fcnt > PALM_FLOW_MAX || off < 12u || off > len ||
        (size_t)fcnt * 8u > len - off) {
        mogo_free(raw);
        return false;
    }
    mogo_palm_flow_t *flows = mogo_alloc((size_t)fcnt * sizeof(*flows));
    if (!flows) { mogo_free(raw); return false; }
    uint32_t prev = 0;
    for (uint32_t i = 0; i < fcnt; i++) {
        uint32_t s = be32(raw + off + (size_t)i * 8u);
        uint32_t e = be32(raw + off + (size_t)i * 8u + 4u);
        if (s < prev || e < s || e > PALM_MAX) {
            mogo_free(flows);
            mogo_free(raw);
            return false;
        }
        flows[i] = (mogo_palm_flow_t){ s, e };
        prev = e;
    }
    mogo_free(raw);
    if (flows[0].start != 0u || flows[0].end == 0u || prev < header_text) {
        mogo_free(flows);
        return false;
    }
    *out_flows = flows;
    *out_count = fcnt;
    *out_total = prev;
    return true;
}

static bool decode_stream(FILE *f, const uint32_t *offset, unsigned count,
                          unsigned base_rec, char **out, size_t *out_len,
                          mogo_palm_meta_t *meta, uint32_t *kf8_boundary) {
    if (base_rec + 1 >= count) return false;
    size_t header = offset[base_rec + 1] - offset[base_rec];
    if (header < 132) return false;
    uint8_t head[244] = {0};
    if (!read_at(f, offset[base_rec], head, header < sizeof head ? header : sizeof head) ||
        memcmp(head + 16, "MOBI", 4)) return false;
    uint32_t mobi_len = be32(head + 20);
    if (mobi_len > header - 16 || mobi_len < 116) return false;
    unsigned codec = be16(head), encoding = be32(head + 28), version = be32(head + 36);
    unsigned n = be16(head + 8), total = be32(head + 4);
    unsigned extra = mobi_len >= 228 ? be16(head + 242) : 0;
    if (be16(head + 12) || (version != 6 && version != 8) || (encoding != 65001 && encoding != 1252) ||
        (codec != 1 && codec != 2 && codec != 17480)) return false;
    if (!n || base_rec + n >= count || !total || total > PALM_MAX) return false;

    /* Parse optional KF8 FDST flow table (Flow 0 = HTML body, Flows 1..N = CSS/auxiliary). */
    mogo_palm_flow_t *flows = NULL;
    uint32_t flow_count = 0;
    uint32_t stream_total = total;
    if (version >= 8 && mobi_len >= 184 && header >= 200) {
        uint32_t fdst_rel = be32(head + 192);
        uint32_t fdst_cnt = be32(head + 196);
        if (fdst_rel != UINT32_MAX && fdst_cnt > 1u &&
            base_rec < count && fdst_rel < count - base_rec) {
            (void)parse_fdst(f, offset, count, base_rec + fdst_rel, total,
                             &flows, &flow_count, &stream_total);
        }
    }

    /* Check EXTH type 121 (KF8 boundary record) when decoding primary MOBI6 header. */
    if (kf8_boundary && version == 6 && (be32(head + 128) & 0x40) &&
        header <= 256u * 1024u && header > 16u + mobi_len + 12u) {
        uint8_t *full_hdr = mogo_alloc(header);
        if (full_hdr && read_at(f, offset[base_rec], full_hdr, header)) {
            const uint8_t *exth = full_hdr + 16u + mobi_len;
            uint32_t ex_tot = be32(exth + 4), ex_cnt = be32(exth + 8), at = 12;
            if (!memcmp(exth, "EXTH", 4) && ex_tot >= 12 && ex_tot <= header - 16u - mobi_len && ex_cnt <= 4096) {
                for (uint32_t i = 0; i < ex_cnt && ex_tot - at >= 8; i++) {
                    uint32_t k = be32(exth + at), sz = be32(exth + at + 4);
                    if (sz < 8 || sz > ex_tot - at) break;
                    if (k == 121 && sz == 12) {
                        uint32_t bnd = be32(exth + at + 8);
                        if (bnd > base_rec + n && bnd + 1 < count) *kf8_boundary = bnd;
                    }
                    at += sz;
                }
            }
        }
        mogo_free(full_hdr);
    }

    uint8_t *record = mogo_alloc(RECORD_LIMIT);
    uint8_t *dict = NULL;
    void *workspace = NULL;
    char *text = NULL;
    bool ok = false;
    if (!record) { mogo_free(flows); return false; }

    mobi_huff_ctx_t *huff = NULL;
    if (codec == 17480) {
        uint32_t start = be32(head + 112), records = be32(head + 116);
        if (start <= n || start >= count || records < 2 || records > MAX_DICTIONARIES + 1 ||
            records > count - start || offset[start + records] - offset[start] > PALM_MAX) goto fail;
        size_t length_dict = offset[start + records] - offset[start];
        dict = mogo_alloc(length_dict);
        if (!dict || !read_at(f, offset[start], dict, length_dict)) goto fail;
        mobi_codec_slice_t slices[MAX_DICTIONARIES];
        for (unsigned j = 1; j < records; j++) {
            unsigned idx = start + j;
            slices[j - 1] = (mobi_codec_slice_t){ dict + (offset[idx] - offset[start]), offset[idx + 1] - offset[idx] };
        }
        size_t need = mobi_codec_huff_needed(slices, records - 1);
        if (!need || need > PALM_MAX) goto fail;
        workspace = mogo_alloc(need);
        if (!workspace) goto fail;
        huff = mobi_codec_huff_init(workspace, need, dict, offset[start + 1] - offset[start], slices, records - 1);
        if (!huff) goto fail;
    }

    text = mogo_alloc(stream_total + 1);
    if (!text) goto fail;
    size_t used = 0;
    for (unsigned i = 1; i <= n; i++) {
        unsigned rec_i = base_rec + i;
        size_t size = offset[rec_i + 1] - offset[rec_i], written = stream_total - used;
        if (size > RECORD_LIMIT || !read_at(f, offset[rec_i], record, size) ||
            !strip_extra(record, &size, extra)) goto fail;
        uint8_t *dst = (uint8_t *)text + used;
        if (codec == 1) {
            if (size > written) goto fail;
            memcpy(dst, record, size);
            written = size;
        } else if (codec == 2) {
            if (!mobi_codec_palmdoc(dst, &written, record, size)) goto fail;
        } else if (!mobi_codec_huff_decode(huff, dst, &written, record, size)) goto fail;
        used += written;
    }
    if (used != stream_total || memchr(text, 0, used)) goto fail;
    size_t body_len = (flows && flow_count) ? (size_t)flows[0].end : used;
    if (encoding == 1252) {
        char *utf = mogo_alloc(used * 3 + 1);
        if (!utf) goto fail;
        size_t j = 0;
        size_t utf_body_len = 0;
        uint32_t fidx = 0;
        for (unsigned i = 0; i < used; i++) {
            if (flows && flow_count) {
                while (fidx < flow_count && flows[fidx].start == i) {
                    flows[fidx].start = (uint32_t)j;
                    fidx++;
                }
            }
            char unit[4];
            size_t k = book_txt_utf8_encode(re_html_cp1252((uint8_t)text[i]), unit);
            memcpy(utf + j, unit, k);
            j += k;
            if (i + 1u == body_len) utf_body_len = j;
            if (flows && flow_count) {
                for (uint32_t q = 0; q < fidx; q++) {
                    if (flows[q].end == i + 1u) flows[q].end = (uint32_t)j;
                }
            }
        }
        mogo_free(text);
        text = utf;
        used = j;
        body_len = utf_body_len ? utf_body_len : j;
    }
    text[used] = 0;
    if (!meta && body_len < used) {
        text[body_len] = 0;
    }
    *out = text;
    text = NULL;
    if (out_len) *out_len = body_len;
    if (meta) {
        uint32_t fi = be32(head + 108);
        meta->version = version;
        meta->is_kf8 = version >= 8;
        meta->record_count = count;
        meta->first_image = (fi > n && fi < count) ? fi : UINT32_MAX;
        meta->body_len = (uint32_t)body_len;
        meta->stream_len = (uint32_t)used;
        meta->flow_count = flow_count ? flow_count : 1u;
        meta->flows = flows;
        flows = NULL;
    }
    ok = true;
fail:
    mogo_free(flows);
    mogo_free(text);
    mogo_free(record);
    mogo_free(workspace);
    mogo_free(dict);
    return ok;
}

/* Decode unencrypted MOBI6 or KF8 stream (preferring the KF8 branch in combo files). */
mogo_result_t mogo_palm_load(const char *path, char **out, size_t *out_len, mogo_palm_meta_t *meta) {
    if (!path || !out) return MOGO_ERR_INVALID_ARG;
    *out = NULL;
    if (out_len) *out_len = 0;
    if (meta) memset(meta, 0, sizeof(*meta));
    FILE *f = fopen(path, "rb");
    if (!f) return MOGO_ERR_IO;
    uint8_t pdb[78];
    uint32_t *offset = NULL;
    long length;
    mogo_result_t err = MOGO_ERR_INVALID_RESPONSE;
    if (fseek(f, 0, SEEK_END) || (length = ftell(f)) <= 0 || length > INT32_MAX ||
        !read_at(f, 0, pdb, sizeof pdb) || memcmp(pdb + 60, "BOOKMOBI", 8)) goto done;
    unsigned count = be16(pdb + 76);
    if (count < 2 || count > 16384 || length < (long)(78 + count * 8)) goto done;
    offset = mogo_alloc((count + 1) * sizeof(*offset));
    if (!offset) { err = MOGO_ERR_NO_MEM; goto done; }
    for (unsigned i = 0; i < count; i++) {
        uint8_t row[8];
        if (fread(row, 1, 8, f) != 8) goto done;
        offset[i] = be32(row);
        if (offset[i] < 78 + count * 8 || offset[i] >= (uint32_t)length ||
            (i && offset[i] <= offset[i - 1])) goto done;
    }
    offset[count] = (uint32_t)length;

    /* Check encryption upfront so protected books always report MOGO_ERR_NOT_SUPPORTED. */
    uint8_t check[40] = {0};
    if (offset[1] - offset[0] < 132 || !read_at(f, offset[0], check, sizeof check) ||
        memcmp(check + 16, "MOBI", 4)) goto done;
    unsigned codec = be16(check), enc = be32(check + 28), ver = be32(check + 36);
    if (be16(check + 12) || (ver != 6 && ver != 8) || (enc != 65001 && enc != 1252) ||
        (codec != 1 && codec != 2 && codec != 17480)) {
        err = MOGO_ERR_NOT_SUPPORTED;
        goto done;
    }

    uint32_t kf8_bnd = 0;
    mogo_palm_meta_t m = { .first_image = UINT32_MAX };
    char *primary = NULL;
    size_t primary_len = 0;
    if (!decode_stream(f, offset, count, 0, &primary, &primary_len, &m, &kf8_bnd)) {
        err = MOGO_ERR_INVALID_SIZE;
        goto done;
    }
    /* If a combo file exposes a valid KF8 branch at kf8_bnd, keep the primary image base and try KF8. */
    if (kf8_bnd) {
        char *kf8_html = NULL;
        size_t kf8_len = 0;
        mogo_palm_meta_t km = { .first_image = m.first_image };
        if (decode_stream(f, offset, count, kf8_bnd, &kf8_html, &kf8_len, &km, NULL)) {
            if (km.first_image == UINT32_MAX) km.first_image = m.first_image;
            mogo_free(primary);
            mogo_palm_meta_free(&m);
            primary = kf8_html;
            primary_len = kf8_len;
            m = km;
        }
    }
    *out = primary;
    if (out_len) *out_len = primary_len;
    if (meta) *meta = m;
    else {
        if (primary && primary_len < m.stream_len) primary[primary_len] = 0;
        mogo_palm_meta_free(&m);
    }
    err = MOGO_OK;
done:
    mogo_free(offset);
    fclose(f);
    return err;
}

mogo_result_t mogo_palm_text(const char *path, char **out) {
    return mogo_palm_load(path, out, NULL, NULL);
}

static bool palm_heading_tag(const char *name, uint8_t *level) {
    if (name[0] == 'h' && name[1] >= '1' && name[1] <= '3' && !name[2]) {
        *level = (uint8_t)(name[1] - '1');
        return true;
    }
    return false;
}

mogo_result_t mogo_palm_chapters(const char *html, size_t len, mogo_index_t **out) {
    if (!html || !len || !out) return MOGO_ERR_INVALID_ARG;
    *out = NULL;
    enum { MAX_CAP = 512 };
    mogo_heading_t *found = mogo_calloc(MAX_CAP, sizeof(*found));
    if (!found) return MOGO_ERR_NO_MEM;
    unsigned count = 0;
    re_markup_xhtml_t it = { .cursor = html, .end = html + len };
    re_markup_token_t t;
    const char *attrs = NULL;
    bool in_heading = false, in_head = false, in_style = false, in_script = false;
    uint8_t h_level = 0;
    uint32_t h_start = 0, pending_break = UINT32_MAX;
    char title[MOGO_TITLE_BYTES];
    size_t title_len = 0, pre_visible = 0;

    for (;;) {
        re_markup_buffer_result_t r = re_markup_xhtml_next(&it, &t, &attrs);
        if (r == RE_MARKUP_BUFFER_END) break;
        if (r == RE_MARKUP_BUFFER_TAG) {
            uint8_t lvl = 0;
            if (!strcmp(t.name, "head")) { in_head = !t.closing; continue; }
            if (!strcmp(t.name, "style")) { in_style = !t.closing; continue; }
            if (!strcmp(t.name, "script")) { in_script = !t.closing; continue; }
            if (!t.closing && (!strcmp(t.name, "mbp:pagebreak") || !strcmp(t.name, "pagebreak"))) {
                uint32_t off = (uint32_t)(t.bytes + t.len - html);
                if (off < len) pending_break = off;
                continue;
            }
            if (palm_heading_tag(t.name, &lvl)) {
                if (!t.closing) {
                    in_heading = true;
                    h_level = lvl;
                    h_start = pending_break != UINT32_MAX &&
                              (uint32_t)(t.bytes - html) >= pending_break &&
                              (uint32_t)(t.bytes - html) - pending_break < 256u
                              ? pending_break : (uint32_t)(t.bytes - html);
                    pending_break = UINT32_MAX;
                    title_len = 0;
                    title[0] = 0;
                } else if (in_heading) {
                    in_heading = false;
                    while (title_len && (unsigned char)title[title_len - 1] <= ' ') title[--title_len] = 0;
                    if (title_len && count < MAX_CAP) {
                        uint32_t start = h_start;
                        if (!count) {
                            if (pre_visible >= 32u) {
                                found[count++] = (mogo_heading_t){ .source = 0, .level = 0 };
                            } else {
                                /* Keep <head> stylesheets inside chapter 0 instead of spawning an empty ghost chapter. */
                                start = 0;
                            }
                        }
                        if (!count || start >= found[count - 1].source + 16) {
                            if (count < MAX_CAP) {
                                found[count] = (mogo_heading_t){ .source = start, .level = h_level };
                                memcpy(found[count].title, title, title_len + 1);
                                count++;
                            }
                        }
                    }
                }
            }
            continue;
        }
        if (r == RE_MARKUP_BUFFER_TEXT && !in_heading && !count && !in_head && !in_style && !in_script) {
            for (size_t i = 0; i < t.len && pre_visible < 32u; i++) {
                if ((unsigned char)t.bytes[i] > ' ') pre_visible++;
            }
            continue;
        }
        if (r == RE_MARKUP_BUFFER_TEXT && in_heading && title_len + 4 < sizeof title) {
            for (size_t i = 0; i < t.len;) {
                uint32_t cp = 0;
                size_t step = re_legacy_scalar_next(t.bytes + i, t.len - i, false, false, &cp);
                if (!step || step > t.len - i) break;
                i += step;
                if (cp <= 32) {
                    if (title_len && title[title_len - 1] != ' ' && title_len + 1 < sizeof title)
                        title[title_len++] = ' ';
                } else {
                    char enc[4];
                    size_t k = book_txt_utf8_encode(cp, enc);
                    if (title_len + k >= sizeof title) break;
                    memcpy(title + title_len, enc, k);
                    title_len += k;
                }
            }
            title[title_len] = 0;
        }
    }
    if (!count) {
        found[0] = (mogo_heading_t){ .source = 0, .level = 0 };
        count = 1;
    }
    mogo_index_t *idx = mogo_calloc(1, sizeof(*idx) + count * sizeof(mogo_heading_t));
    if (!idx) { mogo_free(found); return MOGO_ERR_NO_MEM; }
    idx->total = (uint32_t)len;
    idx->count = count;
    idx->encoding = BOOK_TXT_UTF8;
    memcpy(idx->items, found, count * sizeof(mogo_heading_t));
    mogo_free(found);
    *out = idx;
    return MOGO_OK;
}

int mogo_palm_image_record(const mogo_palm_meta_t *meta, const char *ref, size_t len) {
    if (!meta || meta->first_image == UINT32_MAX || !ref || !len) return -1;
    uint32_t one_based = 0;
    if (len > 13 && !strncasecmp(ref, "kindle:embed:", 13)) {
        /* Base-32 (0-9, A-V) or decimal index up to '?' */
        size_t i = 13;
        while (i < len && ref[i] != '?' && ref[i] != '#') {
            char ch = ref[i++];
            unsigned d;
            if (ch >= '0' && ch <= '9') d = (unsigned)(ch - '0');
            else if (ch >= 'a' && ch <= 'v') d = (unsigned)(ch - 'a' + 10);
            else if (ch >= 'A' && ch <= 'V') d = (unsigned)(ch - 'A' + 10);
            else return -1;
            if (one_based > 65536u) return -1;
            one_based = one_based * 32u + d;
        }
    } else {
        for (size_t i = 0; i < len; i++) {
            if (ref[i] < '0' || ref[i] > '9') return -1;
            if (one_based > 65536u) return -1;
            one_based = one_based * 10u + (uint32_t)(ref[i] - '0');
        }
    }
    if (!one_based) return -1;
    uint32_t rec = meta->first_image + (one_based - 1u);
    if (rec >= meta->record_count || rec > INT_MAX) return -1;
    return (int)rec;
}

int mogo_palm_flow_index(const mogo_palm_meta_t *meta, const char *href, size_t len) {
    if (!meta || !meta->flows || meta->flow_count <= 1u || !href || len < 13u) return -1;
    if (strncasecmp(href, "kindle:flow:", 12) != 0) return -1;
    size_t i = 12;
    uint32_t flow = 0;
    size_t digits = 0;
    while (i < len && href[i] != '?' && href[i] != '#' && (unsigned char)href[i] > ' ') {
        char ch = href[i++];
        unsigned d;
        if (ch >= '0' && ch <= '9') d = (unsigned)(ch - '0');
        else if (ch >= 'a' && ch <= 'v') d = (unsigned)(ch - 'a' + 10);
        else if (ch >= 'A' && ch <= 'V') d = (unsigned)(ch - 'A' + 10);
        else return -1;
        if (digits++ >= 8u || flow > (UINT32_MAX - d) / 32u) return -1;
        flow = flow * 32u + d;
    }
    if (!digits || !flow || flow >= meta->flow_count || flow > INT_MAX) return -1;
    return (int)flow;
}

static bool palm_css_append(char **buf, size_t *len, size_t *cap, const char *src, size_t n, size_t limit) {
    if (*len + n > limit) return false;
    if (*len + n + 1u > *cap) {
        size_t next = *cap ? *cap * 2u : 256u;
        while (next < *len + n + 1u) next *= 2u;
        if (next > limit + 1u) next = limit + 1u;
        char *p = mogo_realloc(*buf, next);
        if (!p) return false;
        *buf = p;
        *cap = next;
    }
    if (n) memcpy(*buf + *len, src, n);
    *len += n;
    (*buf)[*len] = 0;
    return true;
}

mogo_result_t mogo_palm_rewrite_css(const mogo_palm_meta_t *meta, const char *css, size_t len,
                                    size_t limit, char **out, size_t *out_len) {
    if (!out || !out_len) return MOGO_ERR_INVALID_ARG;
    *out = NULL;
    *out_len = 0;
    if (!css || !len) return MOGO_OK;
    if (len > limit) return MOGO_ERR_INVALID_SIZE;
    char *buf = NULL;
    size_t blen = 0, bcap = 0;
    char quote = 0;
    bool comment = false;
    size_t i = 0;
    while (i < len) {
        if (!quote && !comment && i + 4u <= len && !strncasecmp(css + i, "url(", 4) &&
            (!i || !(isalnum((unsigned char)css[i - 1u]) || css[i - 1u] == '_' || css[i - 1u] == '-'))) {
            size_t at = i + 4u;
            while (at < len && (unsigned char)css[at] <= ' ') at++;
            char q = at < len && (css[at] == '\'' || css[at] == '"') ? css[at++] : 0;
            size_t start = at;
            while (at < len && (q ? css[at] != q : css[at] != ')')) at++;
            size_t stop = at;
            if (q && at < len) at++;
            while (at < len && (unsigned char)css[at] <= ' ') at++;
            while (stop > start && (unsigned char)css[stop - 1u] <= ' ') stop--;
            int rec = (at < len && css[at] == ')' && meta)
                      ? mogo_palm_image_record(meta, css + start, stop - start) : -1;
            if (rec >= 0) {
                char rep[32];
                int n = snprintf(rep, sizeof rep, "url('mobi-%d')", rec);
                if (n <= 0 || !palm_css_append(&buf, &blen, &bcap, rep, (size_t)n, limit)) {
                    mogo_free(buf);
                    return MOGO_ERR_NO_MEM;
                }
                i = at + 1u;
                continue;
            }
        }
        char c = css[i++];
        if (!palm_css_append(&buf, &blen, &bcap, &c, 1u, limit)) {
            mogo_free(buf);
            return MOGO_ERR_NO_MEM;
        }
        if (comment) {
            if (c == '/' && i >= 2u && css[i - 2u] == '*') comment = false;
        } else if (quote) {
            if (c == '\\' && i < len) {
                char esc = css[i++];
                if (!palm_css_append(&buf, &blen, &bcap, &esc, 1u, limit)) {
                    mogo_free(buf);
                    return MOGO_ERR_NO_MEM;
                }
            } else if (c == quote) quote = 0;
        } else if (c == '/' && i < len && css[i] == '*') comment = true;
        else if (c == '\'' || c == '"') quote = c;
    }
    *out = buf;
    *out_len = blen;
    return MOGO_OK;
}

static bool palm_record_bounds(FILE *f, uint32_t record, uint32_t *begin, uint32_t *end) {
    uint8_t pdb[78], row[16];
    long size;
    if (fseek(f, 0, SEEK_END) || (size = ftell(f)) < 94 || size > INT32_MAX ||
        !read_at(f, 0, pdb, sizeof pdb) || memcmp(pdb + 60, "BOOKMOBI", 8)) return false;
    unsigned count = be16(pdb + 76);
    if (count < 2 || count > 16384 || record >= count) return false;
    size_t need = (record + 1 == count) ? 8 : 16;
    if (!read_at(f, 78u + record * 8u, row, need)) return false;
    uint32_t b = be32(row);
    uint32_t e = (record + 1 == count) ? (uint32_t)size : be32(row + 8);
    if (b < 78u + count * 8u || e <= b || e > (uint32_t)size) return false;
    *begin = b;
    *end = e;
    return true;
}

size_t mogo_palm_record_size(const char *path, uint32_t record) {
    if (!path) return SIZE_MAX;
    FILE *f = fopen(path, "rb");
    if (!f) return SIZE_MAX;
    uint32_t b = 0, e = 0;
    size_t sz = palm_record_bounds(f, record, &b, &e) ? (size_t)(e - b) : SIZE_MAX;
    fclose(f);
    return sz;
}

mogo_result_t mogo_palm_record_read(const char *path, uint32_t record, size_t limit,
                                    uint8_t **out_data, size_t *out_len) {
    if (!path || !out_data || !out_len) return MOGO_ERR_INVALID_ARG;
    *out_data = NULL;
    *out_len = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return MOGO_ERR_IO;
    uint32_t b = 0, e = 0;
    mogo_result_t err = MOGO_ERR_NOT_FOUND;
    if (!palm_record_bounds(f, record, &b, &e)) goto done;
    size_t n = (size_t)(e - b);
    if (!n || n > limit) { err = MOGO_ERR_INVALID_SIZE; goto done; }
    uint8_t *buf = mogo_alloc(n);
    if (!buf) { err = MOGO_ERR_NO_MEM; goto done; }
    if (!read_at(f, b, buf, n)) { mogo_free(buf); err = MOGO_ERR_IO; goto done; }
    /* Validate image signature (JPEG / PNG / GIF). */
    bool img = (n >= 3 && buf[0] == 0xff && buf[1] == 0xd8 && buf[2] == 0xff) ||
               (n >= 8 && !memcmp(buf, "\x89PNG\r\n\x1a\n", 8)) ||
               (n >= 6 && (!memcmp(buf, "GIF87a", 6) || !memcmp(buf, "GIF89a", 6)));
    if (!img) { mogo_free(buf); err = MOGO_ERR_INVALID_RESPONSE; goto done; }
    *out_data = buf;
    *out_len = n;
    err = MOGO_OK;
done:
    fclose(f);
    return err;
}

#include "book_art.h"
#include "cover/thumbnail.h"
#include "re_utf8_scalar.h"

/* MOBI and standalone KF8 share the first PDB record and the EXTH cover
 * offset. Treat records as opaque data and reject protected books. */
bool palm_art(const char *path,book_art_t *out,size_t limit) {
    FILE *f=fopen(path,"rb");
    if (!f) return false;
    uint8_t pdb[78],offsets[16],*header=NULL;
    long size;
    bool ok=false;
    if (fseek(f,0,SEEK_END) || (size=ftell(f))<94 || size>INT32_MAX ||
        !read_at(f,0,pdb,sizeof pdb) || memcmp(pdb+60,"BOOKMOBI",8)) goto done_art;
    unsigned count=be16(pdb+76);
    if (count<2 || count>16384 || !read_at(f,78,offsets,sizeof offsets)) goto done_art;
    uint32_t start=be32(offsets),next=be32(offsets+8);
    if (start<78+count*8 || next<=start || next>(uint32_t)size ||
        next-start<132 || next-start>256*1024) goto done_art;
    header=mogo_alloc(next-start);
    if (!header || !read_at(f,start,header,next-start) || be16(header+12) ||
        memcmp(header+16,"MOBI",4) || !(be32(header+128)&0x40)) goto done_art;
    uint32_t len=be32(header+20);
    if (len<116 || len>next-start-28) goto done_art;
    uint32_t first=be32(header+108),image=count;
    const uint8_t *exth=header+16+len;
    unsigned total=be32(exth+4),records=be32(exth+8),at=12;
    if (memcmp(exth,"EXTH",4) || total<12 || total>next-start-16-len || records>4096) goto done_art;
    for (unsigned i=0;i<records;i++) {
        if (total-at<8) goto done_art;
        unsigned key=be32(exth+at),n=be32(exth+at+4);
        if (n<8 || n>total-at) goto done_art;
        const uint8_t *value=exth+at+8;
        if (key==201 && n==12 && first>be16(header+8) && first<count && be32(value)<count-first)
            image=first+be32(value);
        if (key==100 && !*out->author && be32(header+28)==65001) {
            size_t used=0;
            while (used<n-8) {
                uint32_t cp;
                size_t k=re_utf8_read_scalar((const char *)value+used,n-8-used,&cp);
                if (!k || cp<32 || used+k>=sizeof out->author) break;
                used+=k;
            }
            memcpy(out->author,value,used);
            out->author[used]=0;
        }
        at+=n;
    }
    ok=*out->author!=0;
    if (!limit || image>=count || !read_at(f,78+image*8,offsets,image+1==count?8:16)) goto done_art;
    uint32_t begin=be32(offsets),end=image+1==count?(uint32_t)size:be32(offsets+8);
    if (begin<next || end<=begin || end>(uint32_t)size || end-begin>limit || end-begin>COVER_BYTES_LIMIT) goto done_art;
    out->data=mogo_alloc(end-begin);
    if (out->data && read_at(f,begin,out->data,end-begin)) {
        out->size=end-begin;
        ok=true;
    } else { mogo_free(out->data); out->data=NULL; }
done_art:
    if (!ok) out->author[0]=0;
    mogo_free(header);
    fclose(f);
    return ok;
}
