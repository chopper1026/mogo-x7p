/*
 * SPDX-FileCopyrightText: 2026 chopper1026
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * 中文：天气组件云端 9 景背景的数据模型、清单有界解析、PNG 尺寸/格式校验与 SHA-256 工具。
 * English: Data model, bounded manifest parsing, PNG header validation and SHA-256 helpers for the 9 online weather backgrounds.
 */
#pragma once

#include "weather_model.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define WEATHER_BG_SCENE_COUNT 9u
#define WEATHER_BG_WIDTH 684u
#define WEATHER_BG_HEIGHT 472u
#define WEATHER_BG_BODY_LIMIT 16384u
#define WEATHER_BG_PNG_MIN_BYTES 128u
#define WEATHER_BG_PNG_MAX_BYTES (256u * 1024u)
#define WEATHER_BG_KEY_MAX 16u
#define WEATHER_BG_NAME_MAX 33u
#define WEATHER_BG_URL_MAX 192u

typedef struct {
    uint8_t scene_index;               ///< 场景下标 0..8（对应 WEATHER_SCENE_SUN..OVERCAST） / Scene index 0..8
    char key[WEATHER_BG_KEY_MAX];      ///< 稳定场景键名（如 sun/overcast） / Canonical scene key
    char name[WEATHER_BG_NAME_MAX];    ///< 场景中文名 / Display name
    uint32_t size_bytes;               ///< 规范 PNG 字节数 / Canonical PNG byte size
    char sha256[65];                   ///< 小写 64 位 SHA-256 摘要 / Lowercase 64-hex SHA-256 digest
    char url[WEATHER_BG_URL_MAX];      ///< 同源相对下载路径 / Same-origin relative download path
} weather_bg_manifest_item_t;

typedef struct {
    bool enabled;                                              ///< 平台是否启用云端天气背景 / Whether cloud weather backgrounds are enabled
    uint32_t revision;                                         ///< 平台配置版本号 / Platform manifest revision
    uint16_t width;                                            ///< 目标宽度（必须 684） / Target width (must be 684)
    uint16_t height;                                           ///< 目标高度（必须 472） / Target height (must be 472)
    uint8_t total_count;                                       ///< 总场景数（9） / Total scene count (9)
    uint8_t item_count;                                        ///< 已上传条目数（0..9） / Uploaded item count (0..9)
    weather_bg_manifest_item_t items[WEATHER_BG_SCENE_COUNT];  ///< 已上传场景条目 / Uploaded scene entries
} weather_bg_manifest_t;

/// 按天气场景枚举返回稳定英文键名（sun..overcast）；中性或越界返回 NULL。
/// Return canonical ASCII scene key for WEATHER_SCENE_SUN..OVERCAST, or NULL.
const char *weather_bg_scene_key(weather_scene_t scene);

/// 按场景下标（0..8）返回稳定英文键名；越界返回 NULL。
/// Return canonical ASCII scene key by 0..8 index, or NULL.
const char *weather_bg_index_key(uint8_t index);

/// 按场景键名查找 0..8 下标；未命中返回 -1。
/// Find 0..8 scene index by ASCII key, or -1 if unknown.
int weather_bg_scene_find_key(const char *key);

/// 有界解析平台天气背景公开清单 JSON（GET /api/v2/components/weather/backgrounds）。
/// Boundedly parse public weather background manifest JSON; enforces 684x472, SHA-256 and same-origin URLs.
bool weather_bg_manifest_parse(const char *json, size_t length, weather_bg_manifest_t *out);

/// 校验 PNG 文件头与 IHDR（684×472、4/8-bit 灰度、无隔行）。
/// Validate PNG signature and IHDR (684x472, 4/8-bit grayscale, non-interlaced).
bool weather_bg_png_header_valid(const uint8_t *data, size_t length);

/// 32 字节 SHA-256 摘要转 64 位小写十六进制字符串。
/// Format a 32-byte SHA-256 digest as 64 lowercase hex characters.
void weather_bg_sha256_hex(const uint8_t digest[32], char hex_out[65]);

#ifdef __cplusplus
}
#endif
