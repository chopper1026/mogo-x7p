/* Exercise the real first-boot state machine without a mounted card or radio. */
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#define EPD_STORAGE_FILE_H
#define NETWORK_RESET_H
#define STORAGE_FLASH_ROOT "/flash"
#define STORAGE_FLASH 1
#define EPD_APP_FW_VERSION_CODE 10131u
enum { RT_EOK, NETWORK_RESET_SUCCEEDED, NETWORK_RESET_FAILED };
typedef struct { int state; } network_reset_status_t;

static unsigned version = EPD_APP_FW_VERSION_CODE, waits, resumed, removed;
static int mounted, valid, started, result, remove_error;
static bool storage_available(int dev) { assert(dev == STORAGE_FLASH); return mounted; }
static bool storage_record_load(const char *path, uint32_t magic, uint32_t fmt, void *p, size_t len)
{
    assert(!strcmp(path, "/flash/system/x7p-clean-v1.bin"));
    assert(magic == 0x49433758u && fmt == 1 && len == 8);
    memcpy(p, (uint32_t[]){version, ~version}, len);
    return valid;
}
static int network_reset_start(void) { return started; }
static void network_reset_get_status(network_reset_status_t *s) { s->state = result; }
static int network_reset_resume(void) { ++resumed; return 0; }
static void storage_lock(void) {}
static void storage_unlock(void) {}
static int unlink(const char *p)
{
    assert(!strcmp(p, "/flash/system/x7p-clean-v1.bin"));
    ++removed;
    if (!remove_error) valid = 0;
    return remove_error;
}
static void rt_thread_mdelay(unsigned ms) { assert(ms == 100); ++waits; }
#include "../src/services/x7p_clean_boot.h"

int main(void)
{
    assert(!x7p_clean_pending());
    mounted = 1;
    assert(!x7p_clean_pending());
    valid = 1;
    ++version;
    assert(!x7p_clean_pending());
    --version;
    assert(x7p_clean_pending());
    started = -1;
    assert(!x7p_clean_finish());
    started = 0;
    assert(!x7p_clean_finish() && waits == 320);
    result = NETWORK_RESET_FAILED;
    assert(!x7p_clean_finish() && !resumed && !removed && x7p_clean_pending());
    result = NETWORK_RESET_SUCCEEDED;
    remove_error = -1;
    assert(!x7p_clean_finish() && !resumed && x7p_clean_pending());
    remove_error = 0;
    assert(x7p_clean_finish() && resumed == 1 && !x7p_clean_pending());
}
