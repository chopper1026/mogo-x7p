// SPDX-License-Identifier: GPL-3.0-only
// 中文：MOBI/KF8（AZW3）正文解码、章节目录切分与内嵌图片记录读取。
// English: MOBI/KF8 (AZW3) text decoding, chapter/TOC splitting, and embedded image record reads.
#pragma once
#include "document.h"

typedef struct {
    uint32_t start;
    uint32_t end;
} mogo_palm_flow_t;

typedef struct {
    uint32_t version;        ///< 6 = MOBI6, 8 = KF8 / AZW3
    uint32_t first_image;    ///< 首个图片记录的 0 基 PDB 记录号（无则为 UINT32_MAX）/ First image PDB record index or UINT32_MAX
    uint32_t record_count;   ///< PDB 总记录数 / Total PDB record count
    uint32_t body_len;       ///< Flow 0（HTML 正文）字节长度 / Flow 0 HTML body byte length
    uint32_t stream_len;     ///< 全部 FDST 流解压后的总字节长度 / Total decoded length across all FDST flows
    uint32_t flow_count;     ///< FDST 流数量（无 FDST 时为 1）/ Number of FDST flows (1 when absent)
    mogo_palm_flow_t *flows; ///< 可选：FDST 流偏移表，由 mogo_palm_meta_free 释放 / Optional FDST flow table freed via mogo_palm_meta_free
    bool is_kf8;             ///< 是否为 KF8（含混合包的 KF8 分支）/ True for KF8 or hybrid KF8 branch
} mogo_palm_meta_t;

mogo_result_t mogo_palm_load(const char *path, char **out, size_t *out_len, mogo_palm_meta_t *meta);
void mogo_palm_meta_free(mogo_palm_meta_t *meta);
mogo_result_t mogo_palm_text(const char *path, char **out);

/// 根据解码后的 HTML 标记切分章节并构建目录索引（仅内存，不写盘）。
/// Split decoded MOBI/KF8 HTML into chapters and build an in-memory TOC index.
mogo_result_t mogo_palm_chapters(const char *html, size_t len, mogo_index_t **out);

/// 将 recindex / kindle:embed 引用转为 0 基 PDB 记录号；无效返回 -1。
/// Resolve recindex or kindle:embed reference to a 0-based PDB record number, or -1 if invalid.
int mogo_palm_image_record(const mogo_palm_meta_t *meta, const char *ref, size_t len);

/// 解析 kindle:flow:XXXX 引用为非零 FDST 流序号；无效返回 -1。
/// Parse a kindle:flow:XXXX URI into a nonzero FDST flow index, or -1 if invalid.
int mogo_palm_flow_index(const mogo_palm_meta_t *meta, const char *href, size_t len);

/// 改写 KF8 外部样式流中的 url(kindle:embed:...) 为 url('mobi-<rec>')（有界）。
/// Rewrite url(kindle:embed:...) references inside a KF8 CSS flow to url('mobi-<rec>').
mogo_result_t mogo_palm_rewrite_css(const mogo_palm_meta_t *meta, const char *css, size_t len,
                                    size_t limit, char **out, size_t *out_len);

/// 查询或提取单个绝对 PDB 记录中的图片字节（支持 JPEG/PNG/GIF 校验）。
/// Query size or extract bytes of a single absolute PDB image record (validated JPEG/PNG/GIF).
size_t mogo_palm_record_size(const char *path, uint32_t record);
mogo_result_t mogo_palm_record_read(const char *path, uint32_t record, size_t limit,
                                    uint8_t **out_data, size_t *out_len);
