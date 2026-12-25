/*
 * SPDX-FileCopyrightText: 2026 chopper1026
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * 中文：多主题背景纯逻辑模块（无硬件/网络依赖，支持宿主机单测）。
 * English: Pure logic module for multi-pack header backgrounds (host-testable, no hardware or network deps).
 */
#include "theme_bg_model.h"
#include "cJSON.h"
#include <stdio.h>
#include <string.h>

static const theme_bg_term_info_t s_terms[THEME_BG_TERM_COUNT] = {
    { 0, "lichun",      "立春" },
    { 1, "yushui",      "雨水" },
    { 2, "jingzhe",     "惊蛰" },
    { 3, "chunfen",     "春分" },
    { 4, "qingming",    "清明" },
    { 5, "guyu",        "谷雨" },
    { 6, "lixia",       "立夏" },
    { 7, "xiaoman",     "小满" },
    { 8, "mangzhong",   "芒种" },
    { 9, "xiazhi",      "夏至" },
    {10, "xiaoshu",     "小暑" },
    {11, "dashu",       "大暑" },
    {12, "liqiu",       "立秋" },
    {13, "chushu",      "处暑" },
    {14, "bailu",       "白露" },
    {15, "qiufen",      "秋分" },
    {16, "hanlu",       "寒露" },
    {17, "shuangjiang", "霜降" },
    {18, "lidong",      "立冬" },
    {19, "xiaoxue",     "小雪" },
    {20, "daxue",       "大雪" },
    {21, "dongzhi",     "冬至" },
    {22, "xiaohan",     "小寒" },
    {23, "dahan",       "大寒" },
};

static void copy_utf8_bounded(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0) return;
    dst[0] = '\0';
    if (!src) return;
    size_t len = strlen(src);
    if (len >= cap) {
        len = cap - 1u;
        while (len > 0 && ((unsigned char)src[len] & 0xC0u) == 0x80u) --len;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

bool theme_bg_identifier_valid(const char *s) {
    if (!s || !s[0]) return false;
    size_t len = strlen(s);
    if (len >= THEME_BG_CODE_MAX) return false;
    for (size_t i = 0; i < len; ++i) {
        char c = s[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

bool theme_bg_nav_ref_parse(const char *ref, char *pack_out, size_t pack_cap, char *key_out, size_t key_cap) {
    if (!ref || !ref[0]) return false;
    const char *slash = strchr(ref, '/');
    char pack[THEME_BG_CODE_MAX] = {0};
    char key[THEME_BG_CODE_MAX] = {0};
    if (!slash) {
        if (!theme_bg_identifier_valid(ref)) return false;
        snprintf(pack, sizeof(pack), "%s", THEME_BG_NAV_PACK);
        snprintf(key, sizeof(key), "%s", ref);
    } else {
        size_t plen = (size_t)(slash - ref);
        if (plen == 0 || plen >= sizeof(pack)) return false;
        memcpy(pack, ref, plen);
        pack[plen] = '\0';
        const char *k = slash + 1;
        if (!theme_bg_identifier_valid(pack) || !theme_bg_identifier_valid(k)) return false;
        snprintf(key, sizeof(key), "%s", k);
    }
    if (pack_out && pack_cap) snprintf(pack_out, pack_cap, "%s", pack);
    if (key_out && key_cap) snprintf(key_out, key_cap, "%s", key);
    return true;
}

bool theme_bg_nav_ref_format(const char *pack, const char *key, char *out, size_t cap) {
    if (!theme_bg_identifier_valid(pack) || !theme_bg_identifier_valid(key) || !out || !cap) return false;
    int n = snprintf(out, cap, "%s/%s", pack, key);
    return n > 0 && (size_t)n < cap;
}

const theme_bg_term_info_t *theme_bg_term_at(uint8_t index) {
    return index < THEME_BG_TERM_COUNT ? &s_terms[index] : NULL;
}

int theme_bg_term_find_key(const char *key) {
    if (!key || !key[0]) return -1;
    for (uint8_t i = 0; i < THEME_BG_TERM_COUNT; ++i) {
        if (!strcmp(s_terms[i].key, key)) return (int)i;
    }
    return -1;
}

uint8_t theme_bg_config_encode(theme_bg_mode_t mode, uint8_t fixed_term) {
    uint8_t m = (unsigned)mode <= THEME_BG_MODE_OFF ? (uint8_t)mode : (uint8_t)THEME_BG_MODE_AUTO;
    uint8_t t = fixed_term < THEME_BG_TERM_COUNT ? fixed_term : 0u;
    return (uint8_t)((m << 5) | (t & 0x1Fu));
}

bool theme_bg_config_valid(uint8_t raw) {
    uint8_t mode = raw >> 5;
    uint8_t term = raw & 0x1Fu;
    return mode <= THEME_BG_MODE_OFF && term < THEME_BG_TERM_COUNT;
}

void theme_bg_config_decode(uint8_t raw, theme_bg_mode_t *mode_out, uint8_t *fixed_term_out) {
    theme_bg_mode_t mode = THEME_BG_MODE_AUTO;
    uint8_t term = 0;
    if (theme_bg_config_valid(raw)) {
        mode = (theme_bg_mode_t)(raw >> 5);
        term = (uint8_t)(raw & 0x1Fu);
    }
    if (mode_out) *mode_out = mode;
    if (fixed_term_out) *fixed_term_out = term;
}

int theme_bg_resolve_term(theme_bg_mode_t mode, uint8_t fixed_term, int current_solar_term, uint32_t installed_mask) {
    installed_mask &= ((1u << THEME_BG_TERM_COUNT) - 1u);
    if (!installed_mask || mode == THEME_BG_MODE_OFF) return -1;
    if (mode == THEME_BG_MODE_FIXED) {
        if (fixed_term >= THEME_BG_TERM_COUNT) return -1;
        return (installed_mask & (1u << fixed_term)) ? (int)fixed_term : -1;
    }
    if (current_solar_term < 0 || current_solar_term >= (int)THEME_BG_TERM_COUNT) return -1;
    for (unsigned back = 0; back < THEME_BG_TERM_COUNT; ++back) {
        unsigned idx = ((unsigned)current_solar_term + THEME_BG_TERM_COUNT - back) % THEME_BG_TERM_COUNT;
        if (installed_mask & (1u << idx)) return (int)idx;
    }
    return -1;
}

int theme_bg_resolve_pack_item(
    theme_bg_mode_t mode,
    theme_bg_rotation_t rotation,
    const char *fixed_key,
    int current_solar_term,
    int32_t local_day,
    const theme_bg_item_view_t *items,
    uint8_t item_count
) {
    if (!items || item_count == 0 || mode == THEME_BG_MODE_OFF) return -1;
    if (item_count > THEME_BG_MAX_ITEMS) item_count = THEME_BG_MAX_ITEMS;

    if (mode == THEME_BG_MODE_FIXED) {
        if (!fixed_key || !fixed_key[0]) return -1;
        for (uint8_t i = 0; i < item_count; ++i) {
            if (items[i].installed && strcmp(items[i].key, fixed_key) == 0) return (int)i;
        }
        return -1;
    }

    if (rotation == THEME_BG_ROTATION_SOLAR_TERM && item_count == THEME_BG_TERM_COUNT) {
        uint32_t mask = 0;
        for (uint8_t i = 0; i < THEME_BG_TERM_COUNT; ++i) {
            if (items[i].installed) mask |= (1u << i);
        }
        return theme_bg_resolve_term(THEME_BG_MODE_AUTO, 0, current_solar_term, mask);
    }

    // 每日顺序轮换：按本地日期对已安装项取模；未对时回退到首张已安装项，立即可见。
    // Daily rotation: modulo local day across installed items; fall back to first installed item before clock sync.
    uint8_t installed_indices[THEME_BG_MAX_ITEMS];
    uint8_t installed_n = 0;
    for (uint8_t i = 0; i < item_count; ++i) {
        if (items[i].installed) installed_indices[installed_n++] = i;
    }
    if (installed_n == 0) return -1;
    if (local_day < 0) return (int)installed_indices[0];
    return (int)installed_indices[(uint32_t)local_day % installed_n];
}

static bool sha256_str_valid(const char *s) {
    if (!s || strlen(s) != 64u) return false;
    for (size_t i = 0; i < 64u; ++i) {
        char c = s[i];
        bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!ok) return false;
    }
    return true;
}

static bool url_path_valid(const char *url, size_t cap) {
    static const char prefix[] = "/api/v2/components/theme-backgrounds/";
    if (!url) return false;
    size_t len = strlen(url);
    if (len <= sizeof(prefix) - 1u || len >= cap) return false;
    if (strncmp(url, prefix, sizeof(prefix) - 1u) != 0) return false;
    if (strstr(url, "..") != NULL) return false;
    for (size_t i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)url[i];
        if (c <= 32u || c >= 127u || c == '\\' || c == '#') return false;
    }
    return true;
}

static theme_bg_rotation_t parse_rotation_mode(const cJSON *obj, const char *pack_code) {
    const cJSON *rm = cJSON_GetObjectItemCaseSensitive(obj, "rotationMode");
    if (cJSON_IsString(rm) && rm->valuestring) {
        if (strcmp(rm->valuestring, "solar_term") == 0) return THEME_BG_ROTATION_SOLAR_TERM;
        if (strcmp(rm->valuestring, "daily") == 0) return THEME_BG_ROTATION_DAILY;
    }
    return (pack_code && strcmp(pack_code, THEME_BG_DEFAULT_PACK) == 0)
               ? THEME_BG_ROTATION_SOLAR_TERM
               : THEME_BG_ROTATION_DAILY;
}

static cJSON *parse_bounded_json(const char *json, size_t length) {
    if (!json || !length || length > THEME_BG_BODY_LIMIT || memchr(json, 0, length)) return NULL;
    int depth = 0;
    bool quoted = false, escaped = false;
    for (size_t i = 0; i < length; ++i) {
        char c = json[i];
        if (quoted) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == '"') quoted = false;
        } else if (c == '"') {
            quoted = true;
        } else if (c == '{' || c == '[') {
            if (++depth > 10) return NULL;
        } else if (c == '}' || c == ']') {
            if (--depth < 0) return NULL;
        }
    }
    if (quoted || depth != 0) return NULL;
    const char *end = NULL;
    cJSON *root = cJSON_ParseWithLengthOpts(json, length, &end, false);
    if (!root) return NULL;
    while (end < json + length && (*end == ' ' || *end == '\r' || *end == '\n' || *end == '\t')) ++end;
    if (end != json + length || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return NULL;
    }
    return root;
}

static bool catalog_parse_for_height(const char *json, size_t length, uint16_t expected_height,
                                     bool exclude_legacy_nav, theme_bg_catalog_t *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    cJSON *root = parse_bounded_json(json, length);
    if (!root) return false;

    bool ok = false;
    cJSON *packs = cJSON_GetObjectItemCaseSensitive(root, "packs");
    if (!cJSON_IsArray(packs)) goto cleanup;

    cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, packs) {
        if (!cJSON_IsObject(entry)) goto cleanup;
        if (out->pack_count >= THEME_BG_MAX_PACKS) break;
        cJSON *code = cJSON_GetObjectItemCaseSensitive(entry, "code");
        cJSON *name = cJSON_GetObjectItemCaseSensitive(entry, "name");
        cJSON *desc = cJSON_GetObjectItemCaseSensitive(entry, "description");
        cJSON *enabled = cJSON_GetObjectItemCaseSensitive(entry, "enabled");
        cJSON *revision = cJSON_GetObjectItemCaseSensitive(entry, "revision");
        cJSON *width = cJSON_GetObjectItemCaseSensitive(entry, "width");
        cJSON *height = cJSON_GetObjectItemCaseSensitive(entry, "height");
        cJSON *total = cJSON_GetObjectItemCaseSensitive(entry, "totalCount");
        cJSON *uploaded = cJSON_GetObjectItemCaseSensitive(entry, "uploadedCount");

        if (!cJSON_IsString(code) || !theme_bg_identifier_valid(code->valuestring)) continue;
        if (exclude_legacy_nav && !strcmp(code->valuestring, THEME_BG_NAV_PACK)) continue;
        if (!cJSON_IsString(name) || !name->valuestring[0] || !cJSON_IsBool(enabled)) continue;
        if (!cJSON_IsNumber(width) || width->valuedouble != THEME_BG_WIDTH) continue;
        if (!cJSON_IsNumber(height) || height->valuedouble != expected_height) continue;

        bool dup = false;
        for (uint8_t i = 0; i < out->pack_count; ++i) {
            if (strcmp(out->packs[i].code, code->valuestring) == 0) { dup = true; break; }
        }
        if (dup) continue;

        theme_bg_catalog_pack_t *dst = &out->packs[out->pack_count++];
        copy_utf8_bounded(dst->code, sizeof(dst->code), code->valuestring);
        copy_utf8_bounded(dst->name, sizeof(dst->name), name->valuestring);
        if (cJSON_IsString(desc)) copy_utf8_bounded(dst->description, sizeof(dst->description), desc->valuestring);
        dst->rotation = parse_rotation_mode(entry, dst->code);
        dst->enabled = cJSON_IsTrue(enabled);
        dst->revision = (cJSON_IsNumber(revision) && revision->valuedouble >= 0.0 && revision->valuedouble <= 4294967295.0)
                            ? (uint32_t)revision->valuedouble
                            : 0u;
        int tc = cJSON_IsNumber(total) ? total->valueint : 0;
        int uc = cJSON_IsNumber(uploaded) ? uploaded->valueint : 0;
        if (tc < 0) tc = 0;
        if (tc > (int)THEME_BG_MAX_ITEMS) tc = (int)THEME_BG_MAX_ITEMS;
        if (uc < 0) uc = 0;
        if (uc > tc) uc = tc;
        dst->total_count = (uint8_t)tc;
        dst->uploaded_count = (uint8_t)uc;
    }
    ok = true;

cleanup:
    cJSON_Delete(root);
    if (!ok) memset(out, 0, sizeof(*out));
    return ok;
}

bool theme_bg_catalog_parse(const char *json, size_t length, theme_bg_catalog_t *out) {
    return catalog_parse_for_height(json, length, THEME_BG_HEIGHT, true, out);
}

bool theme_bg_nav_catalog_parse(const char *json, size_t length, theme_bg_catalog_t *out) {
    return catalog_parse_for_height(json, length, THEME_BG_NAV_HEIGHT, false, out);
}

static bool pack_manifest_parse_for_height(
    const char *json,
    size_t length,
    const char *expected_code,
    uint16_t expected_height,
    theme_bg_pack_manifest_t *out
) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    cJSON *root = parse_bounded_json(json, length);
    if (!root) return false;

    bool ok = false;
    cJSON *code = cJSON_GetObjectItemCaseSensitive(root, "code");
    cJSON *name = cJSON_GetObjectItemCaseSensitive(root, "name");
    cJSON *desc = cJSON_GetObjectItemCaseSensitive(root, "description");
    cJSON *enabled = cJSON_GetObjectItemCaseSensitive(root, "enabled");
    cJSON *revision = cJSON_GetObjectItemCaseSensitive(root, "revision");
    cJSON *width = cJSON_GetObjectItemCaseSensitive(root, "width");
    cJSON *height = cJSON_GetObjectItemCaseSensitive(root, "height");
    cJSON *total = cJSON_GetObjectItemCaseSensitive(root, "totalCount");
    cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "items");

    if (!cJSON_IsString(code) || !theme_bg_identifier_valid(code->valuestring)) goto cleanup;
    if (expected_code && expected_code[0] && strcmp(code->valuestring, expected_code) != 0) goto cleanup;
    if (!cJSON_IsBool(enabled)) goto cleanup;
    if (!cJSON_IsNumber(revision) || revision->valuedouble < 0.0 || revision->valuedouble > 4294967295.0 ||
        revision->valuedouble != (uint32_t)revision->valuedouble) goto cleanup;
    unsigned rows = expected_height ? expected_height
        : (!strcmp(code->valuestring, THEME_BG_NAV_PACK) ? THEME_BG_NAV_HEIGHT : THEME_BG_HEIGHT);
    if (!cJSON_IsNumber(width) || width->valuedouble != THEME_BG_WIDTH) goto cleanup;
    if (!cJSON_IsNumber(height) || height->valuedouble != rows) goto cleanup;
    if (!cJSON_IsArray(items)) goto cleanup;

    copy_utf8_bounded(out->code, sizeof(out->code), code->valuestring);
    if (cJSON_IsString(name) && name->valuestring[0]) {
        copy_utf8_bounded(out->name, sizeof(out->name), name->valuestring);
    } else {
        copy_utf8_bounded(out->name, sizeof(out->name), out->code);
    }
    if (cJSON_IsString(desc)) copy_utf8_bounded(out->description, sizeof(out->description), desc->valuestring);
    out->rotation = parse_rotation_mode(root, out->code);
    out->enabled = cJSON_IsTrue(enabled);
    out->revision = (uint32_t)revision->valuedouble;
    out->width = THEME_BG_WIDTH;
    out->height = (uint16_t)rows;
    int tc = cJSON_IsNumber(total) ? total->valueint : 0;
    if (tc < 0) tc = 0;
    if (tc > (int)THEME_BG_MAX_ITEMS) tc = (int)THEME_BG_MAX_ITEMS;
    out->total_count = (uint8_t)tc;

    cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, items) {
        if (!cJSON_IsObject(entry)) goto cleanup;
        if (out->item_count >= THEME_BG_MAX_ITEMS) goto cleanup;
        cJSON *key = cJSON_GetObjectItemCaseSensitive(entry, "key");
        cJSON *order = cJSON_GetObjectItemCaseSensitive(entry, "order");
        cJSON *iname = cJSON_GetObjectItemCaseSensitive(entry, "name");
        cJSON *sub = cJSON_GetObjectItemCaseSensitive(entry, "subtitle");
        cJSON *sha = cJSON_GetObjectItemCaseSensitive(entry, "sha256");
        cJSON *size = cJSON_GetObjectItemCaseSensitive(entry, "sizeBytes");
        cJSON *url = cJSON_GetObjectItemCaseSensitive(entry, "url");
        if (!cJSON_IsString(key) || !theme_bg_identifier_valid(key->valuestring)) goto cleanup;
        if (!cJSON_IsString(sha) || !cJSON_IsNumber(size) || !cJSON_IsString(url)) goto cleanup;

        bool dup = false;
        for (uint8_t i = 0; i < out->item_count; ++i) {
            if (strcmp(out->items[i].key, key->valuestring) == 0) { dup = true; break; }
        }
        if (dup) continue;
        if (!sha256_str_valid(sha->valuestring)) goto cleanup;
        double sz = size->valuedouble;
        if (sz < (double)THEME_BG_PNG_MIN_BYTES || sz > (double)THEME_BG_PNG_MAX_BYTES || sz != (uint32_t)sz) goto cleanup;
        if (!url_path_valid(url->valuestring, sizeof(out->items[0].url))) goto cleanup;

        theme_bg_pack_manifest_item_t *dst = &out->items[out->item_count++];
        dst->order = (cJSON_IsNumber(order) && order->valuedouble > 0 && order->valuedouble <= 255.0)
                         ? (uint8_t)order->valuedouble
                         : out->item_count;
        copy_utf8_bounded(dst->key, sizeof(dst->key), key->valuestring);
        if (cJSON_IsString(iname) && iname->valuestring[0]) {
            copy_utf8_bounded(dst->name, sizeof(dst->name), iname->valuestring);
        } else {
            copy_utf8_bounded(dst->name, sizeof(dst->name), dst->key);
        }
        if (cJSON_IsString(sub)) copy_utf8_bounded(dst->subtitle, sizeof(dst->subtitle), sub->valuestring);
        dst->size_bytes = (uint32_t)sz;
        memcpy(dst->sha256, sha->valuestring, 65u);
        memcpy(dst->url, url->valuestring, strlen(url->valuestring) + 1u);
    }
    if (out->total_count < out->item_count) out->total_count = out->item_count;
    ok = true;

cleanup:
    cJSON_Delete(root);
    if (!ok) memset(out, 0, sizeof(*out));
    return ok;
}

bool theme_bg_pack_manifest_parse(
    const char *json,
    size_t length,
    const char *expected_code,
    theme_bg_pack_manifest_t *out
) {
    return pack_manifest_parse_for_height(json, length, expected_code, 0u, out);
}

bool theme_bg_nav_pack_manifest_parse(
    const char *json,
    size_t length,
    const char *expected_code,
    theme_bg_pack_manifest_t *out
) {
    return pack_manifest_parse_for_height(json, length, expected_code, THEME_BG_NAV_HEIGHT, out);
}

bool theme_bg_manifest_parse(const char *json, size_t length, theme_bg_manifest_t *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    theme_bg_pack_manifest_t full;
    if (!theme_bg_pack_manifest_parse(json, length, THEME_BG_DEFAULT_PACK, &full)) return false;

    out->enabled = full.enabled;
    out->revision = full.revision;
    out->width = full.width;
    out->height = full.height;
    uint32_t seen_mask = 0;
    for (uint8_t i = 0; i < full.item_count; ++i) {
        int idx = theme_bg_term_find_key(full.items[i].key);
        if (idx < 0 || (seen_mask & (1u << idx))) continue;
        if (out->item_count >= THEME_BG_TERM_COUNT) break;
        theme_bg_manifest_item_t *dst = &out->items[out->item_count++];
        dst->term_index = (uint8_t)idx;
        dst->size_bytes = full.items[i].size_bytes;
        memcpy(dst->sha256, full.items[i].sha256, 65u);
        memcpy(dst->url, full.items[i].url, sizeof(dst->url));
        seen_mask |= (1u << idx);
    }
    return true;
}

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

bool theme_bg_png_valid_for_height(uint16_t expected_height, const uint8_t *data, size_t length) {
    static const uint8_t sig[8] = {0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    if (!data || length < 33u) return false;
    if (memcmp(data, sig, sizeof(sig)) != 0) return false;
    if (be32(data + 8) != 13u || memcmp(data + 12, "IHDR", 4) != 0) return false;
    uint32_t w = be32(data + 16);
    uint32_t h = be32(data + 20);
    uint8_t depth = data[24];
    uint8_t color = data[25];
    uint8_t comp = data[26];
    uint8_t filt = data[27];
    uint8_t interlace = data[28];
    return w == THEME_BG_WIDTH && h == expected_height &&
           (depth == 4u || depth == 8u) && color == 0u &&
           comp == 0u && filt == 0u && interlace == 0u;
}

bool theme_bg_png_header_valid(const uint8_t *data, size_t length) {
    return theme_bg_png_valid_for_height(THEME_BG_HEIGHT, data, length);
}

bool theme_bg_pack_png_valid(const char *pack, const uint8_t *data, size_t length) {
    uint16_t rows = (pack && !strcmp(pack, THEME_BG_NAV_PACK)) ? THEME_BG_NAV_HEIGHT : THEME_BG_HEIGHT;
    return theme_bg_png_valid_for_height(rows, data, length);
}

void theme_bg_sha256_hex(const uint8_t digest[32], char hex_out[65]) {
    static const char hex[] = "0123456789abcdef";
    for (unsigned i = 0; i < 32u; ++i) {
        hex_out[i * 2u] = hex[digest[i] >> 4];
        hex_out[i * 2u + 1u] = hex[digest[i] & 0x0Fu];
    }
    hex_out[64] = '\0';
}
