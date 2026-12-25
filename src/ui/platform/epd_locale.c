#include "platform/epd_locale_internal.h"
#include "epd_locale.h"
#include "app_service_internal.h"
#include "storage_file.h"
#include "preference_store.h"
#include <rtm.h>
#include <string.h>

#define LANGUAGE_PATH "/flash/system/language.bin"
#define LANGUAGE_MAGIC 0x4c414e47u
#define LANGUAGE_VERSION 1u

/* ISO language (2/3 letters), underscore, ISO region (2 letters), terminator. */
typedef struct { char code[7]; } language_record_t;
static uint32_t revision;
static bool initialized;

static const char *language = "zh_cn";
static bool supported(const char *locale)
{
    return locale && (!strcmp(locale,"en_us") || !strcmp(locale,"zh_cn"));
}
const char *epd_locale_get(void) { return language; }
RTM_EXPORT(epd_locale_get);

uint32_t epd_locale_revision(void) { return revision; }
RTM_EXPORT(epd_locale_revision);

bool epd_locale_init(void)
{
    if (initialized) return true;
    language_record_t saved;
    const char *locale = "zh_cn";
    if (storage_record_load(LANGUAGE_PATH, LANGUAGE_MAGIC, LANGUAGE_VERSION,
                            &saved, sizeof(saved)) &&
        memchr(saved.code, 0, sizeof(saved.code)) && supported(saved.code))
        locale = saved.code;
    language = !strcmp(locale,"en_us") ? "en_us" : "zh_cn";
    initialized = true;
    revision = 1;
    return true;
}

static bool set_locale(const char *locale, bool asynchronous)
{
    if (!initialized || !supported(locale)) return false;
    bool changed = strcmp(epd_locale_get(), locale) != 0;
    if (asynchronous && !changed && !preference_store_status(PREFERENCE_LANGUAGE).failed) return true;
    language_record_t saved = {{0}};
    size_t length = strlen(locale);
    if (length >= sizeof(saved.code)) return false;
    memcpy(saved.code, locale, length);
    bool ok;
    if (asynchronous) ok = preference_store_submit(PREFERENCE_LANGUAGE, LANGUAGE_PATH,
        LANGUAGE_MAGIC, LANGUAGE_VERSION, &saved, sizeof(saved));
    else {
        if (!preference_store_begin_sync(PREFERENCE_LANGUAGE)) return false;
        ok = storage_record_save(LANGUAGE_PATH, LANGUAGE_MAGIC, LANGUAGE_VERSION, &saved, sizeof(saved));
        preference_store_end_sync(PREFERENCE_LANGUAGE, ok ? PREFERENCE_SYNC_SAVED : PREFERENCE_SYNC_FAILED);
    }
    if (!ok) return false;
    if (!changed) return true;
    /* Both choices were validated against immutable, compiled language tables. */
    language = !strcmp(saved.code,"en_us") ? "en_us" : "zh_cn";
    ++revision;
    app_service_ui_signal(EPD_SERVICE_UI_SETTINGS);
    return true;
}

bool epd_locale_set(const char *locale) { return set_locale(locale, false); }
bool epd_locale_request(const char *locale) { return set_locale(locale, true); }

