/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 *
 * 验证 ZIP 中央目录与本地头，用 miniz 解压到调用方缓冲。
 * Validate ZIP central/local headers and inflate through miniz into caller buffers.
 *
 * 冻结：只读且有界；拒绝加密、多磁盘及重复路径。通用入口保持经典 ZIP 严格校验。
 * Frozen: Read-only and bounded; reject encryption, multiple disks and duplicate paths. Generic open stays strict ZIP32.
 * EPUB 阅读接受配额内的 ZIP64，并以已验证中央目录为准容忍局部 CRC/长度差异；完整读取仍校验载荷。
 * EPUB reading accepts bounded ZIP64 and tolerates local CRC/size mismatches against a validated directory; full reads still verify the payload.
 * 仅缺失结束记录时可从连续本地头重建，重建路径不适用上述放宽。
 * Rebuild from contiguous local headers only if the end record is missing; no relaxed checks on that path.
 * 原因：兼容使用 ZIP64 或写错局部数值元数据的 EPUB，不放宽无中央目录时的校验。
 * Rationale: Read EPUBs packed as ZIP64 or with bad local numeric metadata without weakening recovery checks.
 * 为避免反复扫描 TF 卡，仅允许将验证过的重建索引写入独立缓存流，不写原书。
 * To avoid rescanning the card, only the verified rebuilt index may be written to a separate cache stream; never write the book.
 */
#include "re_zip_archive.h"
#include "re_zip.h"
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mogo_memory.h"
#include "miniz.h"

#define NAME_MAX_BYTES 1024U
#define DIRECTORY_MAX (4U * 1024U * 1024U)
#define ARCHIVE_ENTRY_MAX (256U * 1024U * 1024U)
#define INFLATE_CHUNK 32768U
#define LARGE_DEFLATE_MIN (1024U * 1024U)
#define TRAILING_WHITESPACE_MAX 4096U
#define RECOVERY_HEAD_BYTES 4096U

static const char epub_mime[] = "application/epub+zip";

typedef struct {
    char* name;
    uint32_t offset, packed, unpacked, crc;
    uint16_t method, flags;
} zip_entry_t;

struct re_zip_archive {
    FILE* file;
    bool (*cancel)(void *);
    void *cancel_ctx;
    bool interrupted;
    zip_entry_t* entries;
    uint16_t* slots;
    uint16_t slot_mask;
    uint16_t *path_slots; ///< 延迟创建的路径别名索引 / Lazily built path alias index
    uint16_t path_slot_mask;
    bool path_index_attempted;
    uint32_t size, directory;
    uint16_t count;
    bool fingerprint_valid, rebuilt, trusted_directory;
    uint32_t head_crc, tail_crc;
    // 中央目录整块缓冲；分配失败时为空，逐条读取回退。
    // Whole central-directory buffer; NULL falls back to per-entry reads.
    uint8_t* dir_buf;
    uint32_t dir_size;
};

static uint32_t name_hash(const char* name) {
    uint32_t hash = UINT32_C(2166136261);
    for (const unsigned char* p = (const unsigned char*)name; *p; ++p)
        hash = (hash ^ *p) * UINT32_C(16777619);
    return hash;
}

static uint16_t u16(const uint8_t* p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t u32(const uint8_t* p) { return (uint32_t)u16(p) | ((uint32_t)u16(p + 2) << 16); }
bool re_zip_interrupted(re_zip_archive_t *z) {
    if (!z || !z->cancel) return false;
    if (!z->interrupted) z->interrupted=z->cancel(z->cancel_ctx);
    return z->interrupted;
}

bool re_zip_was_interrupted(const re_zip_archive_t *z) {
    return z && z->interrupted;
}

bool re_zip_park(re_zip_archive_t *z) {
    /* Exclude rebuilt and unusually large indexes. The count also bounds
     * the hash tables and per-allocation overhead of the entry names. */
    if (!z || !z->file || !z->trusted_directory || z->rebuilt ||
        z->count > 2048 || z->dir_size > 192u * 1024u) return false;
    int err = fclose(z->file);
    z->file = NULL;
    z->cancel = NULL;
    z->cancel_ctx = NULL;
    z->interrupted = false;
    return !err;
}

bool re_zip_resume_idle(re_zip_archive_t *z, const char *path, bool (*stop)(void *), void *ctx) {
    if (!z || z->file || !path || !stop || stop(ctx)) return false;
    z->file = fopen(path, "rb");
    if (!z->file) return false;
    z->cancel = stop;
    z->cancel_ctx = ctx;
    return true;
}

static bool read_at(re_zip_archive_t* z, uint32_t pos, void* dst, size_t size) {
    if (!z->file || pos > z->size || size > z->size - pos || re_zip_interrupted(z) ||
        fseek(z->file, (long)pos, SEEK_SET)) return false;
    if (!z->cancel) return fread(dst, 1, size, z->file) == size;
    for (size_t at=0;at<size;) {
        size_t n=size-at>16384u?16384u:size-at;
        if (re_zip_interrupted(z) || fread((uint8_t *)dst+at,1,n,z->file)!=n) return false;
        at+=n;
    }
    return true;
}

// 中央目录已经整块读入 PSRAM 时直接从缓冲取；否则回退到逐条 seek+read。
// Serve central-directory reads from the whole-directory buffer; otherwise fall back to seek+read.
static bool dir_read(re_zip_archive_t* z, uint32_t pos, void* dst, size_t size) {
    if (z->dir_buf && pos >= z->directory && size <= z->dir_size &&
        pos - z->directory <= z->dir_size - (uint32_t)size) {
        memcpy(dst, z->dir_buf + (pos - z->directory), size);
        return true;
    }
    return read_at(z, pos, dst, size);
}

static bool zip_read_at(void* ctx, uint32_t pos, void* dst, size_t size) {
    return read_at(ctx, pos, dst, size);
}

// 扩展字段必须完整；仅在 EPUB 中央目录路径接受所需的 ZIP64 扩展。
// Extra fields must be complete; only the EPUB directory path accepts required ZIP64 extras.
static bool extras_read(re_zip_archive_t* z, uint32_t pos, uint16_t len,
                        re_zip_entry_fields_t* central, bool local64) {
    bool need64 = local64 || (central && (central->unpacked == UINT32_MAX ||
        central->packed == UINT32_MAX || central->offset == UINT32_MAX || central->disk == UINT16_MAX));
    bool seen64 = false;
    while (len) {
        uint8_t h[4];
        if (len < 4 || !dir_read(z, pos, h, 4) || u16(h + 2) > len - 4) return false;
        uint16_t size = u16(h + 2);
        if (u16(h) == 1) {
            if (!need64 || seen64) return false;
            seen64 = true;
            if (central) {
                uint8_t ext[28];
                if (size > sizeof(ext) || !dir_read(z, pos + 4, ext, size) ||
                    !re_zip_entry64(ext, size, central)) return false;
            } else if (size != 16) return false;
        }
        uint32_t step = 4U + size;
        pos += step;
        len = (uint16_t)(len - step);
    }
    return seen64 == need64;
}

static bool extras_valid(re_zip_archive_t* z, uint32_t pos, uint16_t len) {
    return extras_read(z, pos, len, NULL, false);
}

// 兼容误把空目录的直存长度写成 2 的打包器；确认目录头后没有数据。
// Some packagers write a stored size of 2 for an empty directory; verify that no data follows its header.
static bool empty_directory_size_quirk(re_zip_archive_t *z, const zip_entry_t *entry, uint16_t name_len) {
    if (entry->name[name_len - 1] != '/' || entry->unpacked || entry->packed != 2 ||
        entry->crc || (entry->flags & 8)) return false;
    uint8_t h[30];
    if (!read_at(z, entry->offset, h, sizeof(h)) || u32(h) != UINT32_C(0x04034b50) ||
        u16(h + 6) != entry->flags || u16(h + 8) != 0 || u32(h + 14) != 0 ||
        u32(h + 18) != 2 || u32(h + 22) != 0 || u16(h + 26) != name_len) return false;
    uint16_t extra_len = u16(h + 28);
    uint32_t after_name = entry->offset + 30U + name_len;
    if (after_name > z->directory || extra_len > z->directory - after_name ||
        !extras_valid(z, after_name, extra_len)) return false;
    for (size_t i = 0; i < name_len;) {
        size_t n = name_len - i < sizeof(h) ? name_len - i : sizeof(h);
        if (!read_at(z, entry->offset + 30U + (uint32_t)i, h, n) || memcmp(h, entry->name + i, n)) return false;
        i += n;
    }
    uint32_t next = after_name + extra_len;
    return next == z->directory || (z->directory - next >= sizeof(h) &&
        read_at(z, next, h, 4) && u32(h) == UINT32_C(0x04034b50));
}

static bool trailing_whitespace(const uint8_t* data, size_t len) {
    if (len > TRAILING_WHITESPACE_MAX) return false;
    for (size_t i = 0; i < len; ++i)
        if (data[i] != ' ' && data[i] != '\t' && data[i] != '\r' && data[i] != '\n') return false;
    return true;
}

static void clear_index(re_zip_archive_t* z) {
    if (z->entries) for (unsigned i = 0; i < z->count; ++i) mogo_free(z->entries[i].name);
    mogo_free(z->entries);
    mogo_free(z->slots);
    mogo_free(z->path_slots);
    z->path_slots = NULL;
    z->path_index_attempted = false;
    z->entries = NULL;
    z->slots = NULL;
    z->count = 0;
    z->directory = 0;
}

void re_zip_close(re_zip_archive_t* z) {
    if (!z) return;
    if (z->file) fclose(z->file);
    clear_index(z);
    mogo_free(z->dir_buf);
    mogo_free(z);
}

static bool allocate_slots(re_zip_archive_t* z) {
    unsigned slots = 16;
    while (slots < (unsigned)z->count * 2) slots *= 2;
    z->slots = mogo_calloc(slots, sizeof(*z->slots));
    z->slot_mask = (uint16_t)(slots - 1);
    return z->slots != NULL;
}

static bool index_entry(re_zip_archive_t* z, unsigned i) {
    const char* name = z->entries[i].name;
    uint16_t slot = (uint16_t)(name_hash(name) & z->slot_mask);
    while (z->slots[slot]) {
        if (!strcmp(name, z->entries[z->slots[slot] - 1].name)) return false;
        slot = (uint16_t)((slot + 1) & z->slot_mask);
    }
    z->slots[slot] = (uint16_t)(i + 1);
    return true;
}

// 不使用残留目录条目来定位正文；完整记录必须与本地头相符。
// Never locate body data through the remaining directory; its complete records must match local headers.
static bool recovery_directory_prefix(re_zip_archive_t* z, char* name) {
    static const uint8_t signature[] = {0x50, 0x4b, 0x01, 0x02};
    uint32_t pos = z->directory;
    if (z->size - pos > DIRECTORY_MAX) return false;
    for (unsigned i = 0; pos < z->size; ++i) {
        uint8_t h[46];
        uint32_t left = z->size - pos;
        size_t n = left < sizeof(h) ? left : sizeof(h);
        if (i >= z->count || !read_at(z, pos, h, n) ||
            memcmp(h, signature, n < sizeof(signature) ? n : sizeof(signature))) return false;
        if (n < sizeof(h)) return true;
        uint16_t len = u16(h + 28), extra = u16(h + 30), comment = u16(h + 32);
        if (!len || len > NAME_MAX_BYTES || u16(h + 34)) return false;
        if (left - sizeof(h) < len) return true;
        if (fread(name, 1, len, z->file) != len || memchr(name, 0, len)) return false;
        name[len] = 0;
        int index = re_zip_find(z, name);
        if (index < 0) return false;
        const zip_entry_t* entry = &z->entries[index];
        if (entry->flags != u16(h + 8) || entry->method != u16(h + 10) || entry->crc != u32(h + 16) ||
            entry->packed != u32(h + 20) || entry->unpacked != u32(h + 24) || entry->offset != u32(h + 42)) return false;
        if (left - sizeof(h) - len < extra) return true;
        if (!extras_valid(z, pos + sizeof(h) + len, extra)) return false;
        uint32_t step = sizeof(h) + (uint32_t)len + extra + comment;
        if (step > left) return true;
        pos += step;
    }
    return true;
}

// 只沿本地头声明的边界前进，不扫描压缩载荷找签名；解压时仍校验 CRC。
// Follow only the declared local-record boundaries, never search compressed data for signatures; extraction still verifies CRC.
static mogo_result_t rebuild_epub_directory(re_zip_archive_t* z) {
    char* name = mogo_alloc(NAME_MAX_BYTES + 1U);
    if (!name) return MOGO_ERR_NO_MEM;
    mogo_result_t err = MOGO_ERR_INVALID_SIZE;
    unsigned capacity = 0;
    uint32_t pos = 0, directory_bytes = 0;
    bool incomplete_ncx = false;
    while (pos < z->size) {
        uint8_t h[30];
        uint32_t left = z->size - pos;
        size_t n = left < sizeof(h) ? left : sizeof(h);
        if (n < 4 || !read_at(z, pos, h, n)) goto done;
        if (u32(h) == UINT32_C(0x02014b50)) break;
        if (u32(h) != UINT32_C(0x04034b50) || n < sizeof(h) || z->count == RE_ZIP_ENTRY_MAX) goto done;
        zip_entry_t entry = { .offset = pos, .flags = u16(h + 6), .method = u16(h + 8),
                              .crc = u32(h + 14), .packed = u32(h + 18), .unpacked = u32(h + 22) };
        uint16_t len = u16(h + 26), extra = u16(h + 28);
        uint32_t header = sizeof(h) + (uint32_t)len + extra;
        if ((entry.flags & ~UINT16_C(0x0816)) || (entry.method != 0 && entry.method != 8) ||
            entry.packed > ARCHIVE_ENTRY_MAX || entry.unpacked > ARCHIVE_ENTRY_MAX ||
            (entry.method == 0 && entry.packed != entry.unpacked) || !len || len > NAME_MAX_BYTES || header > left ||
            fread(name, 1, len, z->file) != len || memchr(name, 0, len) ||
            !extras_valid(z, pos + sizeof(h) + len, extra)) goto done;
        name[len] = 0;
        if (!z->count) {
            char value[sizeof(epub_mime) - 1U];
            if (strcmp(name, "mimetype") || entry.method || extra || entry.packed != sizeof(value) ||
                entry.packed > left - header || !read_at(z, pos + header, value, sizeof(value)) ||
                memcmp(value, epub_mime, sizeof(value)) || mz_crc32(MZ_CRC32_INIT, (const uint8_t*)value, sizeof(value)) != entry.crc)
                goto done;
        }
        if (entry.packed > left - header) {
            // 只丢弃最后一个不完整的 NCX；正文是否齐全由 EPUB spine 校验。
            // Discard only a final incomplete NCX; EPUB spine validation still requires all body entries.
            if (len < 4 || strcmp(name + len - 4, ".ncx")) goto done;
            incomplete_ncx = true;
            break;
        }
        directory_bytes += 46U + len + extra;
        if (directory_bytes > DIRECTORY_MAX) goto done;
        if (z->count == capacity) {
            capacity = capacity ? capacity * 2U : 16U;
            zip_entry_t* entries = mogo_realloc(z->entries, capacity * sizeof(*entries));
            if (!entries) { err = MOGO_ERR_NO_MEM; goto done; }
            z->entries = entries;
        }
        entry.name = mogo_alloc((size_t)len + 1U);
        if (!entry.name) { err = MOGO_ERR_NO_MEM; goto done; }
        memcpy(entry.name, name, (size_t)len + 1U);
        z->entries[z->count++] = entry;
        pos += header + entry.packed;
    }
    if (!z->count) goto done;
    z->directory = pos;
    if (!allocate_slots(z)) { err = MOGO_ERR_NO_MEM; goto done; }
    for (unsigned i = 0; i < z->count; ++i) if (!index_entry(z, i)) goto done;
    if (incomplete_ncx ? re_zip_find(z, name) >= 0 : !recovery_directory_prefix(z, name)) goto done;
    err = MOGO_OK;
done:
    mogo_free(name);
    return err;
}

// 小端载荷只存标量与路径，不存指针；CRC 覆盖整个载荷（不含自身）。
// The little-endian payload stores only scalars and paths; its CRC covers everything but itself.
static void recovery_put32(uint8_t* p, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) p[i] = (uint8_t)(value >> (8U * i));
}

static bool recovery_cache_io(FILE* f, void* data, size_t len, uint32_t* crc, bool write) {
    if ((write ? fwrite(data, 1, len, f) : fread(data, 1, len, f)) != len) return false;
    if (crc) *crc = (uint32_t)mz_crc32(*crc, data, len);
    return true;
}

bool re_zip_write_epub_recovery_cache(const re_zip_archive_t* z, FILE* cache) {
    if (!z || !z->rebuilt || !z->fingerprint_valid || !cache) return false;
    uint8_t header[20], record[24], checksum[4];
    uint32_t crc = MZ_CRC32_INIT;
    recovery_put32(header, z->size);
    recovery_put32(header + 4, z->head_crc);
    recovery_put32(header + 8, z->tail_crc);
    recovery_put32(header + 12, z->directory);
    recovery_put32(header + 16, z->count);
    if (!recovery_cache_io(cache, header, sizeof(header), &crc, true)) return false;
    for (unsigned i = 0; i < z->count; ++i) {
        const zip_entry_t* entry = &z->entries[i];
        size_t len = strlen(entry->name);
        uint32_t next = i + 1U < z->count ? z->entries[i + 1U].offset : z->directory;
        recovery_put32(record, next);
        recovery_put32(record + 4, entry->packed);
        recovery_put32(record + 8, entry->unpacked);
        recovery_put32(record + 12, entry->crc);
        recovery_put32(record + 16, (uint32_t)entry->method | ((uint32_t)entry->flags << 16));
        recovery_put32(record + 20, (uint32_t)len);
        if (!recovery_cache_io(cache, record, sizeof(record), &crc, true) ||
            !recovery_cache_io(cache, entry->name, len, &crc, true)) return false;
    }
    recovery_put32(checksum, crc);
    return recovery_cache_io(cache, checksum, sizeof(checksum), NULL, true);
}

static bool recovery_cache_load(re_zip_archive_t* z, FILE* cache) {
    uint8_t header[20], record[24], checksum[4];
    uint32_t crc = MZ_CRC32_INIT;
    if (!recovery_cache_io(cache, header, sizeof(header), &crc, false) ||
        u32(header) != z->size || u32(header + 4) != z->head_crc || u32(header + 8) != z->tail_crc) return false;
    uint32_t directory = u32(header + 12), count = u32(header + 16);
    if (!directory || directory > z->size || !count || count > RE_ZIP_ENTRY_MAX) return false;
    z->directory = directory;
    z->count = (uint16_t)count;
    z->entries = mogo_calloc(count, sizeof(*z->entries));
    if (!z->entries || !allocate_slots(z)) return false;
    uint32_t pos = 0, directory_bytes = 0;
    for (unsigned i = 0; i < count; ++i) {
        if (!recovery_cache_io(cache, record, sizeof(record), &crc, false)) return false;
        uint32_t next = u32(record), len = u32(record + 20);
        zip_entry_t* entry = &z->entries[i];
        *entry = (zip_entry_t){ .offset = pos, .packed = u32(record + 4), .unpacked = u32(record + 8),
            .crc = u32(record + 12), .method = u16(record + 16), .flags = u16(record + 18) };
        if (next <= pos || next > directory || !len || len > NAME_MAX_BYTES ||
            (entry->flags & ~UINT16_C(0x0816)) || (entry->method != 0 && entry->method != 8) ||
            entry->packed > ARCHIVE_ENTRY_MAX || entry->unpacked > ARCHIVE_ENTRY_MAX ||
            (entry->method == 0 && entry->packed != entry->unpacked) ||
            next - pos < 30U + len + entry->packed) return false;
        uint32_t extra = next - pos - 30U - len - entry->packed;
        if (extra > UINT16_MAX) return false;
        directory_bytes += 46U + len + extra;
        if (directory_bytes > DIRECTORY_MAX) return false;
        entry->name = mogo_alloc(len + 1U);
        if (!entry->name || !recovery_cache_io(cache, entry->name, len, &crc, false) ||
            memchr(entry->name, 0, len)) return false;
        entry->name[len] = 0;
        if (!i && (extra || entry->method || entry->packed != sizeof(epub_mime) - 1U ||
                   strcmp(entry->name, "mimetype"))) return false;
        if (!index_entry(z, i)) return false;
        pos = next;
    }
    if (pos != directory || !recovery_cache_io(cache, checksum, sizeof(checksum), NULL, false) ||
        u32(checksum) != crc || fgetc(cache) != EOF || ferror(cache)) return false;
    char mime[sizeof(epub_mime) - 1U];
    return re_zip_extract(z, 0, mime, sizeof(mime)) == MOGO_OK && !memcmp(mime, epub_mime, sizeof(mime));
}

static mogo_result_t zip_open_impl(const char* path, re_zip_archive_t** out, re_zip_epub_open_mode_t* mode,
                               re_zip_epub_cache_open_fn open_cache, void* ctx, bool recover, bool (*cancel)(void *)) {
    if (mode) *mode = RE_ZIP_EPUB_STRICT;
    if (!out) return MOGO_ERR_INVALID_ARG;
    *out = NULL;
    if (!path || !*path) return MOGO_ERR_INVALID_ARG;
    re_zip_archive_t* z = mogo_calloc(1, sizeof(*z));
    if (!z) return MOGO_ERR_NO_MEM;
    z->cancel=cancel;
    z->cancel_ctx=ctx;
    const bool epub = mode != NULL;
    mogo_result_t err = MOGO_ERR_INVALID_SIZE;
    uint8_t* tail = NULL;
    z->file = fopen(path, "rb");
    if (!z->file) { err = MOGO_ERR_NOT_FOUND; goto fail; }
    if (fseek(z->file, 0, SEEK_END)) goto fail;
    long size = ftell(z->file);
    if (size < 22 || (uint64_t)size > UINT32_MAX || (uint64_t)size > INT32_MAX) goto fail;
    z->size = (uint32_t)size;
    size_t tail_len = z->size < 22U + UINT16_MAX + TRAILING_WHITESPACE_MAX ?
        z->size : 22U + UINT16_MAX + TRAILING_WHITESPACE_MAX;
    tail = mogo_alloc(tail_len);
    if (!tail) { err = MOGO_ERR_NO_MEM; goto fail; }
    uint32_t tail_pos = z->size - tail_len;
    if (!read_at(z, tail_pos, tail, tail_len)) goto fail;
    size_t end = tail_len - 4;
    bool end_marker_seen = false;
    for (;;) {
        if (u32(tail + end) == UINT32_C(0x06054b50)) {
            end_marker_seen = true;
            if (tail_len - end >= 22U) {
                size_t declared_end = end + 22U + u16(tail + end + 20);
                if (declared_end <= tail_len &&
                    trailing_whitespace(tail + declared_end, tail_len - declared_end)) break;
            }
        }
        if (!end) {
            if (!recover || !mode || end_marker_seen) goto fail;
            // 复用已读尾部；首部采样额外最多读 4 KiB，不通读正文。
            // Reuse the already-read tail; sampling the head costs at most another 4 KiB, not a body scan.
            z->tail_crc = (uint32_t)mz_crc32(MZ_CRC32_INIT, tail, tail_len);
            size_t head_len = z->size < RECOVERY_HEAD_BYTES ? z->size : RECOVERY_HEAD_BYTES;
            z->fingerprint_valid = !tail_pos || read_at(z, 0, tail, head_len);
            if (z->fingerprint_valid) z->head_crc = (uint32_t)mz_crc32(MZ_CRC32_INIT, tail, head_len);
            mogo_free(tail); tail = NULL;
            FILE* cache = z->fingerprint_valid && open_cache ? open_cache(ctx) : NULL;
            if (cache) {
                bool ok = recovery_cache_load(z, cache);
                fclose(cache);
                if (ok) {
                    *mode = RE_ZIP_EPUB_CACHED;
                    *out = z;
                    return MOGO_OK;
                }
                clear_index(z);
            }
            err = rebuild_epub_directory(z);
            if (err != MOGO_OK) goto fail;
            z->rebuilt = true;
            *mode = RE_ZIP_EPUB_REBUILT;
            *out = z;
            return MOGO_OK;
        }
        --end;
    }
    const uint8_t* eocd = tail + end;
    uint32_t count = u16(eocd + 10), dir_size = u32(eocd + 12), eocd_pos = tail_pos + end;
    z->directory = u32(eocd + 16);
    uint32_t dir_end = eocd_pos;
    err = MOGO_ERR_NOT_SUPPORTED;
    if (u16(eocd + 4) || u16(eocd + 6)) goto fail;
    if (count == UINT16_MAX || u16(eocd + 8) == UINT16_MAX || dir_size == UINT32_MAX ||
        z->directory == UINT32_MAX || (epub && z->directory <= eocd_pos &&
        dir_size < eocd_pos - z->directory)) {
        re_zip_directory_t extended;
        if (!epub || !re_zip_directory64(zip_read_at, z, eocd_pos, eocd, &extended)) goto fail;
        count = extended.count;
        dir_size = extended.size;
        z->directory = extended.offset;
        dir_end = extended.end;
    } else if (u16(eocd + 8) != count) goto fail;
    if (count > RE_ZIP_ENTRY_MAX) goto fail;
    z->count = (uint16_t)count;
    err = MOGO_ERR_INVALID_SIZE;
    if (dir_size > DIRECTORY_MAX || z->directory > dir_end || dir_size != dir_end - z->directory ||
        count > dir_size / 46U) goto fail;
    mogo_free(tail); tail = NULL;
    if (z->count) {
        z->entries = mogo_calloc(z->count, sizeof(*z->entries));
        if (!z->entries || !allocate_slots(z)) { err = MOGO_ERR_NO_MEM; goto fail; }
        // 整块读入中央目录，避免每个条目一次 seek+read；分配失败时逐条回退。
        // Read the whole central directory once instead of one seek+read per entry;
        // a failed allocation falls back to per-entry reads.
        z->dir_size = dir_size;
        z->dir_buf = mogo_alloc(dir_size);
        if (z->dir_buf && !read_at(z, z->directory, z->dir_buf, dir_size)) {
            mogo_free(z->dir_buf);
            z->dir_buf = NULL;
        }
    }
    uint32_t pos = z->directory;
    for (unsigned i = 0; i < z->count; ++i) {
        if (!(i%64) && re_zip_interrupted(z)) { err=MOGO_ERR_NOT_FINISHED; goto fail; }
        uint8_t h[46];
        err = MOGO_ERR_INVALID_SIZE;
        if (pos > dir_end || dir_end - pos < sizeof(h) || !dir_read(z, pos, h, sizeof(h)) ||
            u32(h) != UINT32_C(0x02014b50)) goto fail;
        zip_entry_t* entry = &z->entries[i];
        entry->flags = u16(h + 8); entry->method = u16(h + 10);
        entry->crc = u32(h + 16);
        re_zip_entry_fields_t fields = {.packed = u32(h + 20), .unpacked = u32(h + 24),
                                       .offset = u32(h + 42), .disk = u16(h + 34)};
        uint16_t name_len = u16(h + 28), extra_len = u16(h + 30), comment_len = u16(h + 32);
        uint32_t record_len = sizeof(h) + (uint32_t)name_len + extra_len + comment_len;
        if (!name_len || name_len > NAME_MAX_BYTES || record_len > dir_end - pos ||
            !extras_read(z, pos + 46 + name_len, extra_len, epub ? &fields : NULL, false)) goto fail;
        err = MOGO_ERR_NOT_SUPPORTED;
        // 部分制作工具为普通存储或 DEFLATE 条目设置 bit 4；内容仍按 method 与 CRC 验证。
        // Some EPUB packagers set bit 4 on stored/DEFLATE entries; method and CRC still validate the payload.
        if ((entry->flags & ~UINT16_C(0x081e)) || fields.disk || (entry->method != 0 && entry->method != 8) ||
            fields.packed > ARCHIVE_ENTRY_MAX || fields.unpacked > ARCHIVE_ENTRY_MAX) goto fail;
        entry->packed = fields.packed; entry->unpacked = fields.unpacked; entry->offset = fields.offset;
        err = MOGO_ERR_INVALID_SIZE;
        if (entry->offset >= z->directory || z->directory - entry->offset < 30 ||
            entry->packed > z->directory - entry->offset - 30) goto fail;
        entry->name = mogo_alloc((size_t)name_len + 1);
        if (!entry->name) { err = MOGO_ERR_NO_MEM; goto fail; }
        if (!dir_read(z, pos + 46, entry->name, name_len) || memchr(entry->name, 0, name_len)) goto fail;
        entry->name[name_len] = 0;
        if (entry->method == 0 && entry->packed != entry->unpacked &&
            !empty_directory_size_quirk(z, entry, name_len)) goto fail;
        if (!index_entry(z, i)) goto fail;
        pos += record_len;
    }
    if (pos != dir_end) goto fail;
    z->trusted_directory = epub;
    mogo_free(z->dir_buf);
    z->dir_buf = NULL;
    *out = z;
    return MOGO_OK;
fail:
    mogo_free(tail);
    re_zip_close(z);
    return err;
}

mogo_result_t re_zip_open(const char* path, re_zip_archive_t** out) {
    return zip_open_impl(path, out, NULL, NULL, NULL, false, NULL);
}

mogo_result_t re_zip_open_idle(const char *path,re_zip_archive_t **out,bool (*cancel)(void *),void *ctx) {
    re_zip_epub_open_mode_t mode;
    return zip_open_impl(path,out,&mode,NULL,ctx,false,cancel);
}

mogo_result_t re_zip_open_metadata(const char *path,re_zip_archive_t **out) {
    re_zip_epub_open_mode_t mode;
    return zip_open_impl(path,out,&mode,NULL,NULL,false,NULL);
}

mogo_result_t re_zip_open_epub(const char* path, re_zip_archive_t** out, re_zip_epub_open_mode_t* mode,
                        re_zip_epub_cache_open_fn open_cache, void* ctx) {
    return zip_open_impl(path, out, mode, open_cache, ctx, true, NULL);
}

int re_zip_find(const re_zip_archive_t* z, const char* name) {
    if (z && name && z->slots) {
        uint16_t slot = (uint16_t)(name_hash(name) & z->slot_mask);
        while (z->slots[slot]) {
            int index = z->slots[slot] - 1;
            if (!strcmp(z->entries[index].name, name)) return index;
            slot = (uint16_t)((slot + 1) & z->slot_mask);
        }
    }
    return -1;
}

#define PATH_URL_ALIAS UINT16_C(0x8000)

static uint32_t path_hash(const char *name) {
    uint32_t hash = UINT32_C(2166136261);
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        hash = (hash ^ re_zip_path_fold(*p)) * UINT32_C(16777619);
    return hash;
}

static void path_index_insert(re_zip_archive_t *z, const char *canonical, uint16_t code) {
    uint16_t slot = (uint16_t)(path_hash(canonical) & z->path_slot_mask);
    while (z->path_slots[slot]) slot = (uint16_t)((slot + 1) & z->path_slot_mask);
    z->path_slots[slot] = code;
}

static bool path_index_build(re_zip_archive_t *z) {
    if (z->path_index_attempted) return z->path_slots != NULL;
    z->path_index_attempted = true;
    if (!z->count) return false;
    // 每个成员最多两种路径，表保留至少一半空槽。
    // Each member gets at most two aliases; keep at least half of the table empty.
    unsigned slots = 16;
    while (slots < (unsigned)z->count * 4) slots *= 2;
    z->path_slots = mogo_calloc(slots, sizeof(*z->path_slots));
    if (!z->path_slots) return false;
    z->path_slot_mask = (uint16_t)(slots - 1);
    char canonical[RE_ZIP_PATH_CAP];
    for (unsigned i = 0; i < z->count; ++i) {
        const char *name = z->entries[i].name;
        size_t len = strlen(name);
        if (name[len - 1] == '/' || name[len - 1] == '\\') continue;
        uint16_t code = (uint16_t)(i + 1);
        if (re_zip_path_normalize(name, false, canonical)) path_index_insert(z, canonical, code);
        if (strchr(name, '%') && re_zip_path_normalize(name, true, canonical))
            path_index_insert(z, canonical, (uint16_t)(code | PATH_URL_ALIAS));
    }
    return true;
}

static bool path_case_equal(const char *a, const char *b) {
    while (*a && re_zip_path_fold((unsigned char)*a) == re_zip_path_fold((unsigned char)*b)) { ++a; ++b; }
    return *a == *b;
}

int re_zip_find_compat(re_zip_archive_t *z, const char *name) {
    int exact = re_zip_find(z, name);
    if (exact >= 0 || !z || !z->trusted_directory || !name) return exact;
    char canonical[RE_ZIP_PATH_CAP], candidate[RE_ZIP_PATH_CAP];
    if (!re_zip_path_normalize(name, false, canonical) || !path_index_build(z)) return -1;
    uint16_t slot = (uint16_t)(path_hash(canonical) & z->path_slot_mask), code;
    int folded = -1, normalized = -1;
    bool folded_ambiguous = false, normalized_ambiguous = false;
    while ((code = z->path_slots[slot]) != 0) {
        int index = (code & ~PATH_URL_ALIAS) - 1;
        if (re_zip_path_normalize(z->entries[index].name, (code & PATH_URL_ALIAS) != 0, candidate) &&
            path_case_equal(canonical, candidate)) {
            if (folded >= 0 && folded != index) folded_ambiguous = true;
            folded = index;
            if (!strcmp(canonical, candidate)) {
                if (normalized >= 0 && normalized != index) normalized_ambiguous = true;
                normalized = index;
            }
        }
        slot = (uint16_t)((slot + 1) & z->path_slot_mask);
    }
    if (normalized >= 0) return normalized_ambiguous ? -1 : normalized;
    return folded_ambiguous ? -1 : folded;
}

const char* re_zip_entry_name(const re_zip_archive_t* z, int index) {
    return z && index >= 0 && index < z->count ? z->entries[index].name : NULL;
}

size_t re_zip_entry_count(const re_zip_archive_t* z) { return z ? z->count : 0; }

size_t re_zip_entry_size(const re_zip_archive_t* z, int index) {
    return z && index >= 0 && index < z->count ? z->entries[index].unpacked : 0;
}

uint32_t re_zip_entry_crc32(const re_zip_archive_t* z, int index) {
    return z && index >= 0 && index < z->count ? z->entries[index].crc : 0;
}

static mogo_result_t entry_payload(re_zip_archive_t *z, const zip_entry_t *entry, uint32_t *data_pos) {
    uint8_t h[30];
    if (!read_at(z, entry->offset, h, sizeof(h)) || u32(h) != UINT32_C(0x04034b50) ||
        u16(h + 6) != entry->flags || u16(h + 8) != entry->method) return MOGO_ERR_INVALID_SIZE;
    const bool from_directory = z->trusted_directory;
    const bool local64 = u32(h + 18) == UINT32_MAX || u32(h + 22) == UINT32_MAX;
    if (local64 && !from_directory) return MOGO_ERR_INVALID_SIZE;
    uint16_t name_len = u16(h + 26), extra_len = u16(h + 28);
    uint32_t header_size = 30U + name_len + extra_len;
    if (name_len != strlen(entry->name) || header_size > z->directory - entry->offset ||
        entry->packed > z->directory - entry->offset - header_size) return MOGO_ERR_INVALID_SIZE;
    if (!from_directory && !(entry->flags & 8) && (u32(h + 14) != entry->crc ||
        u32(h + 18) != entry->packed || u32(h + 22) != entry->unpacked)) return MOGO_ERR_INVALID_SIZE;
    // 名字最长 1024 字节；留在栈上的话下面的 inflate 就顶着它跑，放 PSRAM，用完立刻还。
    // The name runs to 1024 bytes; on the stack the inflate below would sit on top of it, so it
    // lives in PSRAM and is handed back before the inflate starts.
    uint8_t* name = mogo_alloc(NAME_MAX_BYTES);
    if (name == NULL) return MOGO_ERR_NO_MEM;
    bool name_ok = read_at(z, entry->offset + 30, name, name_len) &&
                   memcmp(name, entry->name, name_len) == 0 &&
                   extras_read(z, entry->offset + 30 + name_len, extra_len, NULL, local64);
    mogo_free(name);
    if (!name_ok) return MOGO_ERR_INVALID_SIZE;
    *data_pos = entry->offset + header_size;
    return MOGO_OK;
}

/* The caller keeps the hidden output allocation stable across display frames.
 * Limit both input and output per cancellation point, including highly
 * compressible members. No stream or pointer into the directory is saved. */
enum { CURSOR_CHUNK = 16384 };
struct re_zip_cursor {
    uint8_t *output;
    uint32_t offset, left, size, used, crc, expected;
    size_t consumed, buffered;
    bool deflated;
    tinfl_decompressor inflater;
    uint8_t input[CURSOR_CHUNK];
};

void re_zip_cursor_free(re_zip_cursor_t *cursor) { mogo_free(cursor); }

static mogo_result_t cursor_read(re_zip_cursor_t *c, FILE *file, bool (*stop)(void *), void *ctx) {
    if (fseek(file, (long)c->offset, SEEK_SET)) return MOGO_FAIL;
    for (;;) {
        if (stop && stop(ctx)) return MOGO_ERR_NOT_FINISHED;
        uint8_t *dst = c->output + c->used;
        size_t n = c->size - c->used;
        if (n > CURSOR_CHUNK) n = CURSOR_CHUNK;
        if (c->consumed == c->buffered && c->left) {
            size_t count = c->left < CURSOR_CHUNK ? c->left : CURSOR_CHUNK;
            if (fread(c->deflated ? c->input : dst, 1, count, file) != count) return MOGO_FAIL;
            c->offset += count;
            c->left -= count;
            c->consumed = 0;
            c->buffered = c->deflated ? count : 0;
        }
        bool done = !c->left;
        if (c->deflated) {
            size_t in = c->buffered - c->consumed;
            tinfl_status status = tinfl_decompress(&c->inflater, c->input + c->consumed, &in,
                c->output, dst, &n, TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF |
                (c->left ? TINFL_FLAG_HAS_MORE_INPUT : 0));
            c->consumed += in;
            done = status == TINFL_STATUS_DONE;
            if (status < 0 || (!done && !in && !n) ||
                (status == TINFL_STATUS_HAS_MORE_OUTPUT && c->used + n == c->size))
                return MOGO_ERR_INVALID_SIZE;
        }
        c->crc = (uint32_t)mz_crc32(c->crc, dst, n);
        c->used += n;
        if (done) break;
    }
    if (c->left || c->consumed != c->buffered || c->used != c->size) return MOGO_ERR_INVALID_SIZE;
    return c->crc == c->expected ? MOGO_OK : MOGO_ERR_INVALID_CRC;
}

mogo_result_t re_zip_cursor_begin(re_zip_archive_t *z, int index, uint8_t *out, size_t size,
                                  re_zip_cursor_t **cursor, bool (*stop)(void *), void *ctx) {
    if (!z || !out || !cursor || *cursor || index < 0 || index >= z->count) return MOGO_ERR_INVALID_ARG;
    const zip_entry_t *e = &z->entries[index];
    if (!size || size != e->unpacked || size > RE_ZIP_OUTPUT_MAX || e->packed > RE_ZIP_INPUT_MAX ||
        (e->method != 8 && (e->method || e->packed != size))) return MOGO_ERR_INVALID_SIZE;
    uint32_t offset;
    mogo_result_t err = entry_payload(z, e, &offset);
    if (err != MOGO_OK) return err;
    re_zip_cursor_t *c = mogo_calloc(1, sizeof *c);
    if (!c) return MOGO_ERR_NO_MEM;
    c->output = out;
    c->offset = offset;
    c->size = e->unpacked;
    c->left = e->packed;
    c->expected = e->crc;
    c->crc = MZ_CRC32_INIT;
    c->deflated = e->method == 8;
    if (c->deflated) tinfl_init(&c->inflater);
    *cursor = c;
    return cursor_read(c, z->file, stop, ctx);
}

mogo_result_t re_zip_cursor_resume(re_zip_cursor_t *cursor, const char *path,
                                   bool (*stop)(void *), void *ctx) {
    if (!cursor || !path) return MOGO_ERR_INVALID_ARG;
    FILE *file = fopen(path, "rb");
    if (!file) return MOGO_FAIL;
    mogo_result_t err = cursor_read(cursor, file, stop, ctx);
    fclose(file);
    return err;
}

static mogo_result_t extract_impl(re_zip_archive_t* z, int index, void* dst, size_t cap, bool prefix) {
    if (!z || index < 0 || index >= z->count) return MOGO_ERR_INVALID_ARG;
    const zip_entry_t* entry = &z->entries[index];
    // 容错目录只用于索引，禁止提取其虚报的数据。/ Tolerated directories are index-only; never extract their claimed data.
    if (entry->method == 0 && entry->packed != entry->unpacked) return MOGO_ERR_INVALID_SIZE;
    if ((!prefix && (entry->unpacked > RE_ZIP_OUTPUT_MAX || entry->packed > RE_ZIP_INPUT_MAX)) ||
        (!prefix && cap < entry->unpacked) || (prefix && (!cap || cap > 65536)) || (!dst && entry->unpacked)) return MOGO_ERR_INVALID_SIZE;
    uint32_t data_pos;
    mogo_result_t header = entry_payload(z, entry, &data_pos);
    if (header != MOGO_OK) return header;
    size_t target = prefix && cap < entry->unpacked ? cap : entry->unpacked;
    uint8_t empty_output;
    uint8_t* output = dst ? dst : &empty_output;
    if (entry->method == 0) {
        if (!read_at(z, data_pos, output, target)) return MOGO_FAIL;
    } else {
        uint8_t* input = mogo_alloc(INFLATE_CHUNK);
        tinfl_decompressor* state = mogo_alloc(sizeof(*state));
        if (!input || !state) { mogo_free(input); mogo_free(state); return MOGO_ERR_NO_MEM; }
        // 大条目只调整完整提取；前缀、直存和环形流仍走原路径。
        // Tune only full, large extractions. Prefix, stored and ring-buffer reads keep their existing paths.
        const bool large = !prefix && target >= LARGE_DEFLATE_MIN;
        uint32_t crc = MZ_CRC32_INIT;
        bool ok = fseek(z->file, (long)data_pos, SEEK_SET) == 0;
        if (ok) {
            tinfl_init(state);
            size_t remaining = entry->packed, buffered = 0, consumed = 0, produced = 0;
            while (ok) {
                if (re_zip_interrupted(z)) { ok=false; break; }
                if (consumed == buffered && remaining) {
                    // 首块吸收文件偏移，后续整块从 4 KiB 边界开始，避免每块跨两个零头扇区。
                    // Absorb the file offset in the first read; subsequent full chunks start on 4 KiB boundaries.
                    size_t limit = INFLATE_CHUNK;
                    if (large && remaining == entry->packed && remaining > limit) limit -= data_pos % 4096u;
                    buffered = remaining < limit ? remaining : limit;
                    if (fread(input, 1, buffered, z->file) != buffered) { ok = false; break; }
                    remaining -= buffered;
                    consumed = 0;
                }
                size_t in_size = buffered - consumed;
                size_t out_size = target - produced;
                // 限制单次输出，不移动字典基址；趁数据仍在缓存中按序校验，避免再整片遍历 PSRAM。
                // Bound each output span without moving the dictionary base. Check warm bytes in order instead of rescanning PSRAM.
                if (large && out_size > INFLATE_CHUNK) out_size = INFLATE_CHUNK;
                tinfl_status status = tinfl_decompress(state, input + consumed, &in_size,
                    output, output + produced, &out_size,
                    TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF |
                    (remaining ? TINFL_FLAG_HAS_MORE_INPUT : 0));
                if (large && status >= 0 && out_size) {
                    crc = (uint32_t)mz_crc32(crc, output + produced, out_size);
                }
                consumed += in_size;
                produced += out_size;
                if (prefix && produced == target && status >= 0) { ok = true; break; }
                if (status == TINFL_STATUS_DONE) {
                    ok = !remaining && consumed == buffered && produced == entry->unpacked;
                    break;
                }
                if (status < 0 || (status == TINFL_STATUS_NEEDS_MORE_INPUT &&
                                   !remaining && consumed == buffered) ||
                    (status == TINFL_STATUS_HAS_MORE_OUTPUT && produced == entry->unpacked) ||
                    (!in_size && !out_size && consumed != buffered)) {
                    ok = false; break;
                }
            }
        }
        mogo_free(input); mogo_free(state);
        if (!ok) return MOGO_ERR_INVALID_SIZE;
        if (large) return crc == entry->crc ? MOGO_OK : MOGO_ERR_INVALID_CRC;
    }
    if (prefix && target < entry->unpacked) return MOGO_OK;
    return mz_crc32(MZ_CRC32_INIT, output, entry->unpacked) == entry->crc ? MOGO_OK : MOGO_ERR_INVALID_CRC;
}

mogo_result_t re_zip_extract(re_zip_archive_t *z, int index, void *dst, size_t cap) { return extract_impl(z, index, dst, cap, false); }
mogo_result_t re_zip_extract_prefix(re_zip_archive_t *z, int index, void *dst, size_t cap) { return extract_impl(z, index, dst, cap, true); }

// 环形输出须保留完整 32 KiB 历史。/ Wrapping output must retain the full 32 KiB history.
#define ZIP_STREAM_WINDOW 32768u
#define ZIP_STREAM_MAX (64u * 1024u * 1024u)

mogo_result_t re_zip_extract_stream(re_zip_archive_t *z, int index, re_zip_sink_fn sink, void *ctx) {
    if (!z || index < 0 || index >= z->count || !sink) return MOGO_ERR_INVALID_ARG;
    const zip_entry_t *e = &z->entries[index];
    if (e->unpacked > ZIP_STREAM_MAX || e->packed > ZIP_STREAM_MAX + 1024u * 1024u ||
        (e->method == 0 && e->packed != e->unpacked)) return MOGO_ERR_INVALID_SIZE;
    uint32_t pos;
    mogo_result_t err = entry_payload(z, e, &pos);
    if (err != MOGO_OK) return err;
    uint8_t *window = mogo_alloc(ZIP_STREAM_WINDOW);
    uint8_t *input = e->method == 8 ? mogo_alloc(INFLATE_CHUNK) : NULL;
    tinfl_decompressor *state = e->method == 8 ? mogo_alloc(sizeof(*state)) : NULL;
    if (!window || (e->method == 8 && (!input || !state))) { err = MOGO_ERR_NO_MEM; goto done; }
    uint32_t crc = MZ_CRC32_INIT;
    size_t remaining = e->packed, produced = 0;
    if (e->method == 0) {
        while (remaining) {
            size_t n = remaining < ZIP_STREAM_WINDOW ? remaining : ZIP_STREAM_WINDOW;
            if (!read_at(z, pos, window, n)) { err = MOGO_FAIL; goto done; }
            crc = mz_crc32(crc, window, n);
            err = sink(ctx, window, n);
            if (err != MOGO_OK) goto done;
            pos += (uint32_t)n; remaining -= n;
        }
    } else {
        size_t buffered = 0, consumed = 0;
        tinfl_init(state);
        for (;;) {
            if (consumed == buffered && remaining) {
                buffered = remaining < INFLATE_CHUNK ? remaining : INFLATE_CHUNK;
                if (!read_at(z, pos, input, buffered)) { err = MOGO_FAIL; goto done; }
                pos += (uint32_t)buffered; remaining -= buffered; consumed = 0;
            }
            size_t offset = produced & (ZIP_STREAM_WINDOW - 1u);
            size_t in_n = buffered - consumed, out_n = ZIP_STREAM_WINDOW - offset;
            tinfl_status status = tinfl_decompress(state, input + consumed, &in_n, window, window + offset,
                                                   &out_n, remaining ? TINFL_FLAG_HAS_MORE_INPUT : 0);
            consumed += in_n;
            if (status < 0 || out_n > e->unpacked - produced) { err = MOGO_ERR_INVALID_SIZE; goto done; }
            if (out_n) {
                crc = mz_crc32(crc, window + offset, out_n);
                err = sink(ctx, window + offset, out_n);
                if (err != MOGO_OK) goto done;
                produced += out_n;
            }
            if (status == TINFL_STATUS_DONE) {
                if (remaining || consumed != buffered || produced != e->unpacked) err = MOGO_ERR_INVALID_SIZE;
                break;
            }
            if ((!in_n && !out_n && consumed != buffered) ||
                (status == TINFL_STATUS_NEEDS_MORE_INPUT && !remaining && consumed == buffered)) {
                err = MOGO_ERR_INVALID_SIZE;
                break;
            }
            if (!in_n && !out_n && !remaining) { err = MOGO_ERR_INVALID_SIZE; break; }
        }
    }
    if (err == MOGO_OK && crc != e->crc) err = MOGO_ERR_INVALID_CRC;
done:
    mogo_free(state); mogo_free(input); mogo_free(window);
    return err;
}

