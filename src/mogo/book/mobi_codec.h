/* SPDX-License-Identifier: LGPL-3.0-or-later
 * PalmDOC decoder adapted from libmobi, Copyright (c) 2014 Bartek Fabiszewski.
 * Clean-room HUFF/CDIC interface declared separately; see README.md.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool mobi_codec_palmdoc(uint8_t *out, size_t *out_len, const uint8_t *in, size_t in_len);

typedef struct mobi_huff_ctx mobi_huff_ctx_t;
typedef struct {
    const uint8_t *data; ///< 只读 CDIC 记录字节 / Read-only CDIC record bytes
    size_t len;          ///< 记录长度 / Record length
} mobi_codec_slice_t;

/// 校验 CDIC 列表并返回初始化所需工作区字节数；无效返回 0。
/// Validate CDIC records and return required workspace bytes; 0 if invalid.
size_t mobi_codec_huff_needed(const mobi_codec_slice_t *cdics, size_t cdic_count);
/// 在调用方单块工作区中初始化 HUFF/CDIC 只读解压上下文；失败返回 NULL。
/// Initialize a read-only HUFF/CDIC context inside one caller-owned buffer; NULL on error.
mobi_huff_ctx_t *mobi_codec_huff_init(void *workspace, size_t workspace_size,
                                      const uint8_t *huff, size_t huff_len,
                                      const mobi_codec_slice_t *cdics, size_t cdic_count);
/// 解压单条 HUFF/CDIC 正文记录至调用方缓冲；越界或递归过深返回 false。
/// Decode one HUFF/CDIC record into a caller buffer; false on bounds or recursion errors.
bool mobi_codec_huff_decode(const mobi_huff_ctx_t *ctx, uint8_t *out, size_t *out_len,
                            const uint8_t *in, size_t in_len);
