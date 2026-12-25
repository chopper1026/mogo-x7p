/*
 * SPDX-FileCopyrightText: 2026 chopper1026
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * 中文：多主题背景的数据模型、配置编解码、生效画面解析、目录/清单有界解析与 PNG 校验。
 * English: Data model, preference encoding, active-item resolution, bounded catalog/manifest parsing and PNG validation for multi-pack header themes.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define THEME_BG_DEFAULT_PACK "solar_terms"
#define THEME_BG_TERM_COUNT 24u
#define THEME_BG_MAX_PACKS 12u
#define THEME_BG_MAX_ITEMS 32u
#define THEME_BG_CODE_MAX 33u
#define THEME_BG_NAME_MAX 49u
#define THEME_BG_DESC_MAX 97u
#define THEME_BG_SUBTITLE_MAX 65u
#define THEME_BG_WIDTH 684u
#define THEME_BG_HEIGHT 200u
#define THEME_BG_NAV_PACK "mogo_nav_bar"
#define THEME_BG_NAV_HEIGHT 104u
#define THEME_BG_NAV_REF_MAX (THEME_BG_CODE_MAX * 2u)
#define THEME_BG_BODY_LIMIT 32768u
#define THEME_BG_PNG_MIN_BYTES 128u
#define THEME_BG_PNG_MAX_BYTES (256u * 1024u)

/// 主题背景运行模式；默认自动轮换（节气轮转或每日轮换），亦可自定义固定单张或关闭。
/// Theme background mode; defaults to automatic rotation (solar-term or daily), or pinned single artwork / off.
typedef enum {
    THEME_BG_MODE_AUTO = 0,  ///< 自动轮换（默认） / Automatic rotation (default)
    THEME_BG_MODE_FIXED = 1, ///< 自定义固定画面 / Fixed custom artwork
    THEME_BG_MODE_OFF = 2,   ///< 关闭 / Off
} theme_bg_mode_t;

/// 主题系列轮换机制：节气日历轮转或按日顺序轮换。
/// Theme pack rotation mechanism: solar-term calendar or deterministic daily rotation.
typedef enum {
    THEME_BG_ROTATION_SOLAR_TERM = 0, ///< 按二十四节气日历轮转 / Rotate by 24 solar terms calendar
    THEME_BG_ROTATION_DAILY = 1,      ///< 按日期每日轮换 / Rotate daily across installed items
} theme_bg_rotation_t;

typedef struct {
    uint8_t index;       ///< 节气顺序 0=立春..23=大寒 / Seasonal index 0=Lichun..23=Dahan
    const char *key;     ///< 稳定英文标识与文件名 / Canonical ASCII key and filename stem
    const char *name;    ///< 节气中文名 / Chinese solar term name
} theme_bg_term_info_t;

/// 单个画面项的只读展示结构（用于通用主题包视图与生效解析）。
/// Lightweight item view shared by multi-pack UI and active-item resolution.
typedef struct {
    char key[THEME_BG_CODE_MAX];
    char name[THEME_BG_NAME_MAX];
    char subtitle[THEME_BG_SUBTITLE_MAX];
    bool installed;
} theme_bg_item_view_t;

/// 平台公开目录中的单个主题系列摘要。/ Single theme pack summary from the public catalog API.
typedef struct {
    char code[THEME_BG_CODE_MAX];
    char name[THEME_BG_NAME_MAX];
    char description[THEME_BG_DESC_MAX];
    theme_bg_rotation_t rotation;
    bool enabled;
    uint32_t revision;
    uint8_t total_count;
    uint8_t uploaded_count;
} theme_bg_catalog_pack_t;

typedef struct {
    uint8_t pack_count;
    theme_bg_catalog_pack_t packs[THEME_BG_MAX_PACKS];
} theme_bg_catalog_t;

/// 通用主题包清单中的单张已上传画面项。/ Single uploaded artwork entry in a generic pack manifest.
typedef struct {
    uint8_t order;
    char key[THEME_BG_CODE_MAX];
    char name[THEME_BG_NAME_MAX];
    char subtitle[THEME_BG_SUBTITLE_MAX];
    uint32_t size_bytes;
    char sha256[65];
    char url[192];
} theme_bg_pack_manifest_item_t;

typedef struct {
    char code[THEME_BG_CODE_MAX];
    char name[THEME_BG_NAME_MAX];
    char description[THEME_BG_DESC_MAX];
    theme_bg_rotation_t rotation;
    bool enabled;
    uint32_t revision;
    uint16_t width;
    uint16_t height;
    uint8_t total_count;
    uint8_t item_count;
    theme_bg_pack_manifest_item_t items[THEME_BG_MAX_ITEMS];
} theme_bg_pack_manifest_t;

/// 旧版二十四节气清单兼容结构。/ Legacy 24-solar-term manifest structure.
typedef struct {
    uint8_t term_index;
    uint32_t size_bytes;
    char sha256[65];
    char url[192];
} theme_bg_manifest_item_t;

typedef struct {
    bool enabled;
    uint32_t revision;
    uint16_t width;
    uint16_t height;
    uint8_t item_count;
    theme_bg_manifest_item_t items[THEME_BG_TERM_COUNT];
} theme_bg_manifest_t;

/// 校验主题系列标识或画面键名（1..32 位小写字母、数字、下划线，防路径穿越）。
/// Validate pack code or item key ([a-z0-9_]{1,32}) to prevent path traversal.
bool theme_bg_identifier_valid(const char *s);

/// 解析菜单栏背景引用（"pack/key" 或旧格式单键名 "key" → 默认 mogo_nav_bar）。
/// Parse a navigation backdrop reference ("pack/key", or legacy bare "key" mapped to mogo_nav_bar).
bool theme_bg_nav_ref_parse(const char *ref, char *pack_out, size_t pack_cap, char *key_out, size_t key_cap);

/// 格式化菜单栏背景引用为 "pack/key"。/ Format a navigation backdrop reference as "pack/key".
bool theme_bg_nav_ref_format(const char *pack, const char *key, char *out, size_t cap);

/// 获取节气元数据；越界返回 NULL。/ Fetch solar-term metadata; returns NULL if out of range.
const theme_bg_term_info_t *theme_bg_term_at(uint8_t index);
/// 按英文 key 查找节气序号（0..23），未找到返回 -1。/ Lookup solar-term index (0..23) by ASCII key, or -1.
int theme_bg_term_find_key(const char *key);

/// 编码/校验/解码单字节 NVS 与备份配置。/ Encode, validate and decode the single-byte NVS/backup setting.
uint8_t theme_bg_config_encode(theme_bg_mode_t mode, uint8_t fixed_term);
bool theme_bg_config_valid(uint8_t raw);
void theme_bg_config_decode(uint8_t raw, theme_bg_mode_t *mode_out, uint8_t *fixed_term_out);

/// 解析二十四节气当前应显示的节气序号（0..23），无可用图或关闭时返回 -1。
/// Resolve the active solar-term index (0..23), or -1 when off or unavailable.
int theme_bg_resolve_term(theme_bg_mode_t mode, uint8_t fixed_term, int current_solar_term, uint32_t installed_mask);

/// 通用多主题包生效画面解析：支持 solar_term 与 daily 两种轮换模式及固定单张，返回 items 中的下标或 -1。
/// Resolve active item index inside any pack (solar_term or daily rotation, or fixed key); returns index or -1.
int theme_bg_resolve_pack_item(
    theme_bg_mode_t mode,
    theme_bg_rotation_t rotation,
    const char *fixed_key,
    int current_solar_term,
    int32_t local_day,
    const theme_bg_item_view_t *items,
    uint8_t item_count
);

/// 有界解析平台公开目录 JSON（GET /api/v2/components/theme-backgrounds）；仅接受 684×200 合规系列。
/// Boundedly parse the public theme-background catalog JSON; accepts only valid 684x200 packs.
bool theme_bg_catalog_parse(const char *json, size_t length, theme_bg_catalog_t *out);

/// 有界解析平台菜单栏公开目录 JSON（GET /api/v2/components/theme-backgrounds?slot=nav）；仅接受 684×104 合规系列。
/// Boundedly parse the public navigation backdrop catalog JSON; accepts only valid 684x104 packs.
bool theme_bg_nav_catalog_parse(const char *json, size_t length, theme_bg_catalog_t *out);

/// 有界解析任意主题包清单 JSON（GET /api/v2/components/theme-backgrounds/{code}）。
/// Boundedly parse any pack manifest JSON; enforces expected_code, 684x200, SHA-256 and same-origin paths.
bool theme_bg_pack_manifest_parse(
    const char *json,
    size_t length,
    const char *expected_code,
    theme_bg_pack_manifest_t *out
);

/// 有界解析任意菜单栏背景包清单 JSON（强制 684×104）。
/// Boundedly parse any navigation pack manifest JSON; enforces expected_code, 684x104, SHA-256 and same-origin paths.
bool theme_bg_nav_pack_manifest_parse(
    const char *json,
    size_t length,
    const char *expected_code,
    theme_bg_pack_manifest_t *out
);

/// 有界解析平台公开清单 JSON；只接受 solar_terms、684×200、合法 SHA-256 及同源下载路径。
/// Boundedly parse the solar_terms manifest JSON; accepts only solar_terms, 684x200, valid SHA-256 and same-origin paths.
bool theme_bg_manifest_parse(const char *json, size_t length, theme_bg_manifest_t *out);

/// 校验 PNG 文件头与 IHDR（684×200、4/8-bit 灰度、无隔行）。
/// Validate PNG signature and IHDR (684x200, 4/8-bit grayscale, non-interlaced).
bool theme_bg_png_header_valid(const uint8_t *data, size_t length);
/// 按指定高度校验 684×expected_height 4/8-bit 灰度 PNG 头。/ Validate a 684xexpected_height 4/8-bit grayscale PNG header.
bool theme_bg_png_valid_for_height(uint16_t expected_height, const uint8_t *data, size_t length);
/// 兼容接口：mogo_nav_bar 按 104 行、其余按 200 行校验。/ Compatibility helper: 104 rows for mogo_nav_bar, 200 otherwise.
bool theme_bg_pack_png_valid(const char *pack, const uint8_t *data, size_t length);

/// 32 字节 SHA-256 摘要转 64 位小写十六进制字符串。/ Format a 32-byte SHA-256 digest as 64 lowercase hex chars.
void theme_bg_sha256_hex(const uint8_t digest[32], char hex_out[65]);

#ifdef __cplusplus
}
#endif
