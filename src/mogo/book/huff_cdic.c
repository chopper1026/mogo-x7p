/* SPDX-FileCopyrightText: 2026 chopper1026
 * SPDX-License-Identifier: GPL-3.0-only
 * 中文：按公开 MOBI/KF8 HUFF/CDIC 规范独立实现的有界只读解压器；使用调用方单块缓冲，无内部堆分配。
 * English: Clean-room bounded read-only MOBI/KF8 HUFF/CDIC decompressor using one caller-owned buffer with no internal heap allocations.
 */
#include "mobi_codec.h"
#include <string.h>

#define HUFF_TABLE1_COUNT 256u
#define HUFF_TABLE2_COUNT 64u
#define HUFF_PHRASE_MAX 65536u
#define HUFF_CDIC_BYTES_MAX (1024u * 1024u)
#define HUFF_RECURSION_MAX 32u

typedef struct {
    uint32_t offset; ///< 相对数据区的短语字节起点 / Phrase byte start relative to data blob
    uint16_t len;    ///< 短语字节数 / Phrase byte length
    uint8_t literal; ///< 非零表示未压缩字面字节，零表示需递归解码 / Nonzero for literal bytes, zero for recursive bits
} huff_phrase_t;

typedef struct {
    uint64_t maxcode; ///< 左对齐 32 位码上界 / Left-aligned 32-bit upper bound
    uint8_t codelen;  ///< 码长（1..32），0 表示无效 / Code bit length (1..32), 0 if invalid
    uint8_t term;     ///< 非零表示 8 位内直接定长 / Nonzero when resolved within 8 bits
} huff_t1_t;

struct mobi_huff_ctx {
    huff_t1_t table1[HUFF_TABLE1_COUNT];
    uint64_t mincode[33];
    uint64_t maxcode[33];
    uint32_t phrase_count;
    size_t data_bytes;
    huff_phrase_t *phrases;
    uint8_t *data;
};

static uint16_t be16(const uint8_t *p) { return (uint16_t)((uint16_t)p[0] << 8 | p[1]); }
static uint32_t be32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}
static size_t align8(size_t n) { return (n + 7u) & ~(size_t)7u; }

/* 中文：校验全部 CDIC 头并计算所需短语表与词典字节数。
 * English: Validate all CDIC headers and compute required phrase-table and payload sizes. */
static bool inspect_cdics(const mobi_codec_slice_t *cdics, size_t cdic_count,
                          uint32_t *out_phrases, uint32_t *out_bits, size_t *out_data_bytes) {
    if (!cdics || !cdic_count) return false;
    uint32_t total_phrases = 0, bits = 0;
    size_t data_bytes = 0;
    uint32_t covered = 0;
    for (size_t i = 0; i < cdic_count; ++i) {
        const uint8_t *p = cdics[i].data;
        size_t len = cdics[i].len;
        if (!p || len < 16u || memcmp(p, "CDIC", 4) != 0) return false;
        uint32_t hdr_len = be32(p + 4);
        uint32_t phrases = be32(p + 8);
        uint32_t code_bits = be32(p + 12);
        if (hdr_len < 16u || hdr_len > len || !phrases || phrases > HUFF_PHRASE_MAX) return false;
        if (!code_bits || code_bits > 16u) return false;
        if (i == 0) {
            total_phrases = phrases;
            bits = code_bits;
        } else if (phrases != total_phrases || code_bits != bits) {
            return false;
        }
        if (covered >= total_phrases) return false;
        uint32_t per_rec = 1u << bits;
        uint32_t count = total_phrases - covered;
        if (count > per_rec) count = per_rec;
        if ((size_t)count * 2u > len - hdr_len) return false;
        for (uint32_t j = 0; j < count; ++j) {
            uint16_t off = be16(p + hdr_len + (size_t)j * 2u);
            if ((size_t)off > len - hdr_len || len - hdr_len - off < 2u) return false;
            uint16_t blen = be16(p + hdr_len + off);
            uint16_t plen = (uint16_t)(blen & 0x7fffu);
            if (plen > len - hdr_len - off - 2u) return false;
            if (plen > HUFF_CDIC_BYTES_MAX - data_bytes) return false;
            data_bytes += plen;
        }
        covered += count;
    }
    if (covered != total_phrases) return false;
    *out_phrases = total_phrases;
    *out_bits = bits;
    *out_data_bytes = data_bytes;
    return true;
}

size_t mobi_codec_huff_needed(const mobi_codec_slice_t *cdics, size_t cdic_count) {
    uint32_t phrases = 0, bits = 0;
    size_t data_bytes = 0;
    if (!inspect_cdics(cdics, cdic_count, &phrases, &bits, &data_bytes)) return 0;
    size_t base = align8(sizeof(struct mobi_huff_ctx));
    size_t table = align8((size_t)phrases * sizeof(huff_phrase_t));
    if (data_bytes > SIZE_MAX - base - table) return 0;
    return base + table + data_bytes;
}

mobi_huff_ctx_t *mobi_codec_huff_init(void *workspace, size_t workspace_size,
                                      const uint8_t *huff, size_t huff_len,
                                      const mobi_codec_slice_t *cdics, size_t cdic_count) {
    if (!workspace || !huff || huff_len < 24u || memcmp(huff, "HUFF", 4) != 0) return NULL;
    uint32_t hdr_len = be32(huff + 4);
    uint32_t off1 = be32(huff + 8);
    uint32_t off2 = be32(huff + 12);
    if (hdr_len < 24u || hdr_len > huff_len) return NULL;
    if (off1 > huff_len || huff_len - off1 < HUFF_TABLE1_COUNT * 4u) return NULL;
    if (off2 > huff_len || huff_len - off2 < HUFF_TABLE2_COUNT * 4u) return NULL;

    uint32_t total_phrases = 0, bits = 0;
    size_t data_bytes = 0;
    if (!inspect_cdics(cdics, cdic_count, &total_phrases, &bits, &data_bytes)) return NULL;
    size_t base = align8(sizeof(struct mobi_huff_ctx));
    size_t table = align8((size_t)total_phrases * sizeof(huff_phrase_t));
    if (workspace_size < base + table + data_bytes) return NULL;

    mobi_huff_ctx_t *ctx = (mobi_huff_ctx_t *)workspace;
    memset(ctx, 0, sizeof(*ctx));
    ctx->phrase_count = total_phrases;
    ctx->data_bytes = data_bytes;
    ctx->phrases = (huff_phrase_t *)((uint8_t *)workspace + base);
    ctx->data = (uint8_t *)workspace + base + table;

    /* 中文：解析 HUFF 一级 8 位查找表与二级 1..32 位上下界表。
     * English: Parse HUFF primary 8-bit cache table and secondary 1..32-bit bounds table. */
    for (size_t i = 0; i < HUFF_TABLE1_COUNT; ++i) {
        uint32_t v = be32(huff + off1 + i * 4u);
        uint8_t codelen = (uint8_t)(v & 0x1fu);
        uint8_t term = (uint8_t)((v & 0x80u) != 0);
        uint32_t raw_max = v >> 8;
        ctx->table1[i].codelen = codelen;
        ctx->table1[i].term = term;
        if (codelen >= 1u && codelen <= 32u) {
            ctx->table1[i].maxcode = (((uint64_t)raw_max + 1u) << (32u - codelen)) - 1u;
        }
    }
    ctx->mincode[0] = 0;
    ctx->maxcode[0] = 0;
    for (unsigned len = 1; len <= 32u; ++len) {
        uint32_t raw_min = be32(huff + off2 + (size_t)(len - 1u) * 8u);
        uint32_t raw_max = be32(huff + off2 + (size_t)(len - 1u) * 8u + 4u);
        ctx->mincode[len] = (uint64_t)raw_min << (32u - len);
        ctx->maxcode[len] = (((uint64_t)raw_max + 1u) << (32u - len)) - 1u;
    }

    /* 中文：将全部 CDIC 短语紧致拷贝进调用方工作区。
     * English: Pack all CDIC phrase slices contiguously into the caller workspace. */
    uint32_t idx = 0;
    size_t used = 0;
    uint32_t per_rec = 1u << bits;
    for (size_t i = 0; i < cdic_count; ++i) {
        const uint8_t *p = cdics[i].data;
        uint32_t rec_hdr = be32(p + 4);
        uint32_t count = total_phrases - idx;
        if (count > per_rec) count = per_rec;
        for (uint32_t j = 0; j < count; ++j) {
            uint16_t off = be16(p + rec_hdr + (size_t)j * 2u);
            uint16_t blen = be16(p + rec_hdr + off);
            uint16_t plen = (uint16_t)(blen & 0x7fffu);
            ctx->phrases[idx].offset = (uint32_t)used;
            ctx->phrases[idx].len = plen;
            ctx->phrases[idx].literal = (uint8_t)((blen & 0x8000u) != 0);
            if (plen) {
                memcpy(ctx->data + used, p + rec_hdr + off + 2u, plen);
                used += plen;
            }
            ++idx;
        }
    }
    return ctx;
}

static uint32_t peek32(const uint8_t *in, size_t in_len, size_t bit_pos) {
    size_t byte_pos = bit_pos >> 3;
    unsigned shift = (unsigned)(bit_pos & 7u);
    uint64_t acc = 0;
    for (size_t i = 0; i < 5u; ++i) {
        acc = (acc << 8) | (byte_pos + i < in_len ? in[byte_pos + i] : 0u);
    }
    return (uint32_t)((acc >> (8u - shift)) & 0xffffffffu);
}

static bool decode_bits(const mobi_huff_ctx_t *ctx, uint8_t *out, size_t cap, size_t *used,
                        const uint8_t *in, size_t in_len, unsigned depth) {
    if (depth > HUFF_RECURSION_MAX) return false;
    if (in_len > SIZE_MAX / 8u) return false;
    size_t total_bits = in_len * 8u;
    size_t bit_pos = 0;
    while (bit_pos < total_bits) {
        uint32_t code = peek32(in, in_len, bit_pos);
        const huff_t1_t *t1 = &ctx->table1[code >> 24];
        unsigned codelen = t1->codelen;
        uint64_t maxcode = t1->maxcode;
        if (!codelen || codelen > 32u) return false;
        if (!t1->term) {
            while (codelen < 32u && (uint64_t)code < ctx->mincode[codelen]) ++codelen;
            if ((uint64_t)code < ctx->mincode[codelen]) return false;
            maxcode = ctx->maxcode[codelen];
        }
        if ((uint64_t)code > maxcode) return false;
        bit_pos += codelen;
        if (bit_pos > total_bits) break;
        uint64_t index = (maxcode - (uint64_t)code) >> (32u - codelen);
        if (index >= ctx->phrase_count) return false;
        const huff_phrase_t *phrase = &ctx->phrases[index];
        if (phrase->literal) {
            if (phrase->len > cap - *used) return false;
            if (phrase->len) {
                memcpy(out + *used, ctx->data + phrase->offset, phrase->len);
                *used += phrase->len;
            }
        } else {
            if (!decode_bits(ctx, out, cap, used, ctx->data + phrase->offset, phrase->len, depth + 1u)) {
                return false;
            }
        }
    }
    return true;
}

bool mobi_codec_huff_decode(const mobi_huff_ctx_t *ctx, uint8_t *out, size_t *out_len,
                            const uint8_t *in, size_t in_len) {
    if (!ctx || !out || !out_len || (!in && in_len)) return false;
    size_t cap = *out_len;
    size_t used = 0;
    *out_len = 0;
    if (!decode_bits(ctx, out, cap, &used, in, in_len, 0)) return false;
    *out_len = used;
    return true;
}
