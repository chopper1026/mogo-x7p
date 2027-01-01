#include "tts_provider.h"
#include "tts_key.h"
#include "storage.h"
#include <dfs_posix.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <stdatomic.h>

#define KEY_PATH STORAGE_SD_ROOT "/mimo.key"
#define TEMP_PATH KEY_PATH ".tmp"
#define OLD_PATH KEY_PATH ".bak"
void tts_clear_key(char key[TTS_KEY_BYTES]) {
    volatile char *p = key;
    for (size_t i=0; i<TTS_KEY_BYTES; ++i) p[i]=0;
}

static bool key_chars_valid(const char *key, size_t n) {
    return n >= 11 && n < TTS_KEY_BYTES && !memcmp(key, "sk-", 3) &&
           strspn(key, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == n;
}

bool tts_key_sanitize(const char *raw, size_t raw_len, char out[TTS_KEY_BYTES]) {
    if (!out) return false;
    tts_clear_key(out);
    if (!raw || !raw_len) return false;
    size_t start = 0, end = raw_len;
    while (start < end && (raw[start] == ' ' || raw[start] == '\t' || raw[start] == '\r' || raw[start] == '\n'))
        ++start;
    while (end > start && (raw[end - 1] == ' ' || raw[end - 1] == '\t' || raw[end - 1] == '\r' || raw[end - 1] == '\n'))
        --end;
    // 兼容用户误复制 "Bearer sk-..." 的情况。/ Strip an accidental "Bearer " prefix.
    if (end - start >= 7 && !strncasecmp(raw + start, "bearer", 6) &&
        (raw[start + 6] == ' ' || raw[start + 6] == '\t')) {
        start += 7;
        while (start < end && (raw[start] == ' ' || raw[start] == '\t')) ++start;
    }
    size_t n = end - start;
    if (n < 11 || n >= TTS_KEY_BYTES) return false;
    memcpy(out, raw + start, n);
    out[n] = 0;
    if (key_chars_valid(out, n)) return true;
    tts_clear_key(out);
    return false;
}

bool tts_key_mask(const char *key, char out[TTS_KEY_MASK_BYTES]) {
    if (!out) return false;
    out[0] = 0;
    if (!key) return false;
    size_t n = strlen(key);
    if (!key_chars_valid(key, n)) return false;
    snprintf(out, TTS_KEY_MASK_BYTES, "sk-****%s", key + (n - 4));
    return true;
}


static bool valid(uint32_t session) {
    return storage_card_io_available() && storage_session_valid(STORAGE_SD,session);
}
static bool read_key(const char *path,char *key) {
    char raw[512];
    int fd=open(path,O_RDONLY,0);
    int n=fd<0 ? -1 : read(fd,raw,sizeof(raw));
    if (fd>=0) close(fd);
    bool ok=n>0 && n<(int)sizeof(raw) && tts_key_sanitize(raw,n,key);
    for (size_t i=0;i<sizeof(raw);i++) ((volatile char *)raw)[i]=0;
    return ok;
}
static bool remove_if_present(const char *path) {
    return !unlink(path) || errno==ENOENT || errno==-ENOENT;
}
bool tts_load_key_for(uint32_t session,char key[TTS_KEY_BYTES]) {
    tts_clear_key(key);
    storage_lock();
    bool ok=valid(session) && read_key(KEY_PATH,key) && valid(session);
    storage_unlock();
    if (!ok) tts_clear_key(key);
    return ok;
}
bool tts_load_key(char key[TTS_KEY_BYTES]) {
    return tts_load_key_for(storage_card_session(),key);
}
bool tts_key_configured(char *masked) {
    char key[TTS_KEY_BYTES];
    if (masked) *masked=0;
    bool ok=tts_load_key(key);
    if (ok && masked) ok=tts_key_mask(key,masked);
    tts_clear_key(key);
    return ok;
}
bool tts_key_publish(uint32_t session,const char *key) {
    char check[TTS_KEY_BYTES]={0};
    size_t n=strlen(key);
    if (!key_chars_valid(key,n)) return false;
    storage_lock();
    bool ok=false,saved=false;
    if (!valid(session)) goto done;
    int fd=open(TEMP_PATH,O_WRONLY|O_TRUNC|O_CREAT,0600);
    if (fd<0) goto done;
    bool wrote=write(fd,key,n)==(int)n;
    if (close(fd) || !wrote || !valid(session) || !read_key(TEMP_PATH,check) ||
        strcmp(key,check) || !valid(session)) goto done;
    struct stat st;
    if (!stat(KEY_PATH,&st)) {
        if (!S_ISREG(st.st_mode) || !remove_if_present(OLD_PATH) || rename(KEY_PATH,OLD_PATH)) goto done;
        saved=true;
    } else if (errno!=ENOENT && errno!=-ENOENT) goto done;
    if (valid(session) && !rename(TEMP_PATH,KEY_PATH)) {
        ok=valid(session) && read_key(KEY_PATH,check) && !strcmp(key,check);
        if (!ok && valid(session)) unlink(KEY_PATH);
    }
    if (valid(session)) {
        if (ok) remove_if_present(OLD_PATH);
        else if (saved) rename(OLD_PATH,KEY_PATH);
    }
done:
    if (!ok && valid(session)) remove_if_present(TEMP_PATH);
    storage_unlock();
    tts_clear_key(check);
    return ok;
}
bool tts_key_delete_for(uint32_t session) {
    storage_lock();
    bool ok=valid(session) && remove_if_present(TEMP_PATH) && remove_if_present(OLD_PATH) &&
            remove_if_present(KEY_PATH);
    storage_unlock();
    return ok;
}
bool tts_key_delete(void) { return tts_key_delete_for(storage_card_session()); }

// Web worker publishes a versioned event. Only the UI can launch the speaker.
static atomic_uint event;
static atomic_uint card;
unsigned tts_web_event(void) { return atomic_load(&event); }
uint32_t tts_web_card(void) { return atomic_load(&card); }
void tts_web_publish(uint32_t session,unsigned status) {
    atomic_store(&card,session);
    atomic_store(&event,((tts_web_event()&~15u)+16u)|status);
}
bool tts_web_update(unsigned previous,unsigned status) {
    return atomic_compare_exchange_strong(&event,&previous,(previous&~15u)|status);
}
const char *tts_web_status(void) {
    static const char *const names[]={"idle","pending","running","ok","key_error",
        "limit","timeout","audio_error","failed","idle","idle"};
    return names[tts_web_event()&15u];
}
