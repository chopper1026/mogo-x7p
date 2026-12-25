// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "theme_bg_model.h"

#define THEME_RELEASE_ROOT "/api/v2/theme-releases/"
#define THEME_RELEASE_INDEX THEME_RELEASE_ROOT "index"
#define THEME_RELEASE_OBJECT THEME_RELEASE_ROOT "objects/"
#define THEME_RELEASE_LIMIT 4096u

typedef struct {
    uint64_t version;         ///< 签名版本。/ Signed version.
    int64_t issued, expires;  ///< 签发与截止 UTC 秒。/ Issue and expiry in UTC seconds.
    char catalog[65];         ///< 目录摘要。/ Catalog digest.
    unsigned count;           ///< 系列数量。/ Pack count.
    struct {
        char code[THEME_BG_CODE_MAX];  ///< 系列标识。/ Pack identifier.
        char digest[65];               ///< 清单摘要。/ Manifest digest.
    } packs[THEME_BG_MAX_PACKS];       ///< 签名清单引用。/ Signed manifest references.
} theme_bg_release_t;

/// 验证索引签名、结构及有效期，不写存储。/ Verify index signature, schema and lifetime without writing storage.
bool theme_bg_release_verify(
    const char* wire, size_t length, const char* key_hex, int64_t now, theme_bg_release_t* out);
/// 接受版本前持久化单调水位。/ Persist the monotonic floor before accepting a version.
const char *theme_bg_release_digest(const theme_bg_release_t *,const char *);
#define NAV_RELEASE_ROOT "/api/v2/nav-background-releases/"
bool nav_bg_release_verify(const char *,size_t,const char *,int64_t,theme_bg_release_t *);
const char *theme_public_key(void);
bool theme_signature(const uint8_t point[65],const uint8_t sig[64],const uint8_t digest[32]);

#define WEATHER_RELEASE_ROOT "/api/v2/weather-background-releases/"
bool weather_bg_release_verify(const char *,size_t,const char *,int64_t,theme_bg_release_t *);
bool component_accept_version(const char *prefs,uint64_t version);
