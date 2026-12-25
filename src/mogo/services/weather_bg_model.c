/*
 * SPDX-FileCopyrightText: 2026 chopper1026
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * 中文：天气组件 9 景背景清单有界解析与 PNG 头校验实现，无硬件依赖，可直接宿主机单测。
 * English: Hardware-free bounded manifest parser and PNG header validator for the 9 weather backgrounds.
 */
#include "weather_bg_model.h"
#include "cJSON.h"
#include <stdio.h>
#include <math.h>
cJSON *weather_document(const char *,size_t,size_t);
#include <string.h>

static const char *const k_scene_keys[WEATHER_BG_SCENE_COUNT] = {
    "sun", "rain", "cloud", "snow", "fog", "storm", "dust", "sleet", "overcast",
};

static const char k_url_prefix[] = "/api/v2/components/weather/backgrounds/";

const char *weather_bg_scene_key(weather_scene_t scene) {
    if (scene < WEATHER_SCENE_SUN || scene >= WEATHER_SCENE_COUNT) return NULL;
    unsigned idx = (unsigned)(scene - WEATHER_SCENE_SUN);
    return idx < WEATHER_BG_SCENE_COUNT ? k_scene_keys[idx] : NULL;
}

const char *weather_bg_index_key(uint8_t index) {
    return index < WEATHER_BG_SCENE_COUNT ? k_scene_keys[index] : NULL;
}

int weather_bg_scene_find_key(const char *key) {
    if (!key || !key[0]) return -1;
    for (unsigned i = 0; i < WEATHER_BG_SCENE_COUNT; ++i) {
        if (strcmp(key, k_scene_keys[i]) == 0) return (int)i;
    }
    return -1;
}

static bool valid_sha256_hex(const char *s) {
    if (!s || strlen(s) != 64u) return false;
    for (size_t i = 0; i < 64u; ++i) {
        char c = s[i];
        bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!ok) return false;
    }
    return true;
}

static bool valid_same_origin_url(const char *url) {
    if (!url) return false;
    size_t len = strlen(url);
    if (len <= sizeof(k_url_prefix) - 1u || len >= WEATHER_BG_URL_MAX) return false;
    if (strncmp(url, k_url_prefix, sizeof(k_url_prefix) - 1u) != 0) return false;
    if (strstr(url, "..") || strpbrk(url,"#%\\") || strstr(url,"//")) return false;
    for (size_t i = 0; i < len; ++i) {
        unsigned char ch = (unsigned char)url[i];
        if (ch <= 0x20u || ch >= 0x7Fu) return false;
    }
    return true;
}

bool weather_bg_manifest_parse(const char *json, size_t length, weather_bg_manifest_t *out) {
    if (!json || !out || length == 0 || length > WEATHER_BG_BODY_LIMIT) return false;
    memset(out, 0, sizeof(*out));

    cJSON *root = weather_document(json, length, WEATHER_BG_BODY_LIMIT);
    if (!root || !cJSON_IsObject(root)) {
        cJSON_Delete(root);
        return false;
    }

    const cJSON *enabled = cJSON_GetObjectItemCaseSensitive(root, "enabled");
    const cJSON *revision = cJSON_GetObjectItemCaseSensitive(root, "revision");
    const cJSON *width = cJSON_GetObjectItemCaseSensitive(root, "width");
    const cJSON *height = cJSON_GetObjectItemCaseSensitive(root, "height");
    const cJSON *items = cJSON_GetObjectItemCaseSensitive(root, "items");

    if (!cJSON_IsBool(enabled) || !cJSON_IsNumber(revision) ||
        !cJSON_IsNumber(width) || !cJSON_IsNumber(height) || !cJSON_IsArray(items)) {
        cJSON_Delete(root);
        return false;
    }

    if (revision->valuedouble < 0.0 || revision->valuedouble > 4294967295.0 ||
        floor(revision->valuedouble)!=revision->valuedouble || width->valuedouble != WEATHER_BG_WIDTH ||
        height->valuedouble != WEATHER_BG_HEIGHT) {
        cJSON_Delete(root);
        return false;
    }

    out->enabled = cJSON_IsTrue(enabled);
    out->revision = (uint32_t)revision->valuedouble;
    out->width = WEATHER_BG_WIDTH;
    out->height = WEATHER_BG_HEIGHT;
    out->total_count = WEATHER_BG_SCENE_COUNT;

    uint16_t seen_mask = 0;
    uint8_t count = 0;
    const cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, items) {
        if (!cJSON_IsObject(entry) || count >= WEATHER_BG_SCENE_COUNT) {
            cJSON_Delete(root);
            return false;
        }
        const cJSON *key = cJSON_GetObjectItemCaseSensitive(entry, "key");
        const cJSON *name = cJSON_GetObjectItemCaseSensitive(entry, "name");
        const cJSON *sha = cJSON_GetObjectItemCaseSensitive(entry, "sha256");
        const cJSON *size = cJSON_GetObjectItemCaseSensitive(entry, "sizeBytes");
        const cJSON *url = cJSON_GetObjectItemCaseSensitive(entry, "url");
        if (!cJSON_IsString(key) || !cJSON_IsString(sha) || !cJSON_IsNumber(size) || !cJSON_IsString(url)) {
            cJSON_Delete(root);
            return false;
        }
        int scene_idx = weather_bg_scene_find_key(key->valuestring);
        if (scene_idx < 0 || (seen_mask & (1u << (unsigned)scene_idx))) {
            cJSON_Delete(root);
            return false;
        }
        if (!valid_sha256_hex(sha->valuestring) || !valid_same_origin_url(url->valuestring)) {
            cJSON_Delete(root);
            return false;
        }
        if (floor(size->valuedouble)!=size->valuedouble || size->valuedouble < (double)WEATHER_BG_PNG_MIN_BYTES ||
            size->valuedouble > (double)WEATHER_BG_PNG_MAX_BYTES) {
            cJSON_Delete(root);
            return false;
        }

        weather_bg_manifest_item_t *dst = &out->items[count++];
        dst->scene_index = (uint8_t)scene_idx;
        snprintf(dst->key, sizeof(dst->key), "%s", key->valuestring);
        snprintf(dst->name, sizeof(dst->name), "%s",
                 (cJSON_IsString(name) && name->valuestring && name->valuestring[0])
                     ? name->valuestring : key->valuestring);
        dst->size_bytes = (uint32_t)size->valuedouble;
        memcpy(dst->sha256, sha->valuestring, 65u);
        snprintf(dst->url, sizeof(dst->url), "%s", url->valuestring);
        seen_mask |= (uint16_t)(1u << (unsigned)scene_idx);
    }

    out->item_count = count;
    cJSON_Delete(root);
    return true;
}

static uint32_t read_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

bool weather_bg_png_header_valid(const uint8_t *data, size_t length) {
    static const uint8_t sig[8] = {0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    if (!data || length < 33u) return false;
    if (memcmp(data, sig, sizeof(sig)) != 0) return false;
    if (read_be32(data + 8) != 13u || memcmp(data + 12, "IHDR", 4) != 0) return false;
    uint32_t w = read_be32(data + 16);
    uint32_t h = read_be32(data + 20);
    uint8_t bit_depth = data[24];
    uint8_t color_type = data[25];
    uint8_t compression = data[26];
    uint8_t filter = data[27];
    uint8_t interlace = data[28];
    if (w != WEATHER_BG_WIDTH || h != WEATHER_BG_HEIGHT) return false;
    if (color_type != 0u || (bit_depth != 4u && bit_depth != 8u)) return false;
    return compression == 0u && filter == 0u && interlace == 0u;
}

void weather_bg_sha256_hex(const uint8_t digest[32], char hex_out[65]) {
    static const char hex[] = "0123456789abcdef";
    for (unsigned i = 0; i < 32u; ++i) {
        hex_out[i * 2u] = hex[digest[i] >> 4];
        hex_out[i * 2u + 1u] = hex[digest[i] & 0x0Fu];
    }
    hex_out[64] = '\0';
}
