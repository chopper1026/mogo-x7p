// SPDX-License-Identifier: GPL-3.0-only
// 只认证公开背景发布内容，不授予网络目的地或 OTA 信任。/ Authenticate public background releases, never network destinations or OTA.
#include "theme_bg_release.h"
#include <string.h>
#include "cJSON.h"
#include "weather_http.h"

static int nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}
static bool unhex(const char* s, uint8_t* out, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        int a = nibble(s[2 * i]), b = nibble(s[2 * i + 1]);
        if (a < 0 || b < 0) return false;
        out[i] = (uint8_t)(16 * a + b);
    }
    return true;
}
static bool digest_copy(const cJSON* v, char out[65]) {
    uint8_t tmp[32];
    if (!cJSON_IsString(v) || strlen(v->valuestring) != 64 || !unhex(v->valuestring, tmp, 32))
        return false;
    memcpy(out, v->valuestring, 65);
    return true;
}
static bool number(const cJSON* obj, const char* field, int64_t* out) {
    const cJSON* v = cJSON_GetObjectItemCaseSensitive(obj, field);
    if (!cJSON_IsNumber(v) || !(v->valuedouble >= 1 && v->valuedouble <= 9007199254740991.0))
        return false;
    *out = (int64_t)v->valuedouble;
    return (double)*out == v->valuedouble;
}
const char* theme_bg_release_digest(const theme_bg_release_t* r, const char* pack) {
    if (!pack) return r->catalog;
    for (unsigned i = 0; i < r->count; ++i)
        if (!strcmp(pack, r->packs[i].code)) return r->packs[i].digest;
    return NULL;
}
static bool verify_signature(const char* wire, size_t length, size_t limit, const char* key_hex) {
    uint8_t point[65], sig[64], digest[32];
    return wire && length > 129 && length <= limit && wire[128]=='\n' && !memchr(wire,0,length) &&
           key_hex && strlen(key_hex)==130 && unhex(key_hex,point,65) && point[0]==4 &&
           unhex(wire,sig,64) && weather_digest((const uint8_t *)wire+129,length-129,digest) &&
           theme_signature(point,sig,digest);
}

static bool verify_pack_release(
    const char* wire, size_t length, const char* key_hex, int64_t now,
    const char* expected_schema, bool allow_empty, theme_bg_release_t* r) {
    if (!r || !verify_signature(wire, length, THEME_RELEASE_LIMIT, key_hex)) return false;
    const char *end=NULL;
    cJSON* j = cJSON_ParseWithLengthOpts(wire + 129, length - 129,&end,false);
    if (!j || end!=wire+length) { cJSON_Delete(j); return false; }
    const cJSON *schema = cJSON_GetObjectItemCaseSensitive(j, "schema"),
                *packs = cJSON_GetObjectItemCaseSensitive(j, "packs");
    int64_t version = 0;
    memset(r, 0, sizeof(*r));
    bool ok = cJSON_IsString(schema) && !strcmp(schema->valuestring, expected_schema) &&
              number(j, "version", &version) && number(j, "issued", &r->issued) &&
              number(j, "expires", &r->expires) && r->expires - r->issued == 86400 &&
              r->issued <= now && now < r->expires &&
              digest_copy(cJSON_GetObjectItemCaseSensitive(j, "catalog"), r->catalog) &&
              cJSON_IsObject(packs);
    if (ok) {
        const cJSON* p = NULL;
        cJSON_ArrayForEach(p, packs) {
            unsigned i = r->count;
            if (i >= THEME_BG_MAX_PACKS || !theme_bg_identifier_valid(p->string) ||
                theme_bg_release_digest(r, p->string) || !digest_copy(p, r->packs[i].digest)) {
                ok = false;
                break;
            }
            strcpy(r->packs[i].code, p->string);
            ++r->count;
        }
    }
    cJSON_Delete(j);
    r->version = (uint64_t)version;
    return ok && (allow_empty || r->count > 0);
}

bool theme_bg_release_verify(
    const char* wire, size_t length, const char* key_hex, int64_t now, theme_bg_release_t* r) {
    return verify_pack_release(wire, length, key_hex, now, "mogo-theme-v1", false, r);
}

bool nav_bg_release_verify(
    const char* wire, size_t length, const char* key_hex, int64_t now, theme_bg_release_t* r) {
    return verify_pack_release(wire, length, key_hex, now, "mogo-nav-bg-v1", true, r);
}

bool weather_bg_release_verify(const char *wire,size_t len,const char *key,int64_t now,theme_bg_release_t *r) {
    return verify_pack_release(wire,len,key,now,"mogo-weather-bg-v1",true,r) && !r->count;
}
