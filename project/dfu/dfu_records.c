/* SPDX-License-Identifier: Apache-2.0 */
#include "dfu_records.h"
#include "ptab.h"
#include <string.h>
#if defined(BF0_HCPU)
#include "bf0_hal.h"
#endif

#define STATE_SECTOR (DFU_LOADER_START_ADDR + DFU_LOADER_SIZE - 2 * DFU_SECTOR_SIZE)
#define REQUEST_SECTOR (STATE_SECTOR + DFU_SECTOR_SIZE)
#define BOOT_FLAG (STATE_SECTOR + 288)
#define STATE_JOURNAL (STATE_SECTOR + 512)
/* Last two journal slots bind an authenticated update across an interrupted
 * main-image erase. They survive request replacement, including manual retry. */
#define VERSION_SLOT (REQUEST_SECTOR - 16u)
#define STATE_MAGIC 0x53544600u
#define REQUEST_MAGIC 0x45504455u
/* Do not resume factory or pre-binding firmware/font requests on X7P. */
#define REQUEST_VERSION 3u

typedef struct
{
    uint32_t magic, version, length, crc;
} request_record_t;

typedef struct { uint32_t value, inverse; } state_record_t;

uint32_t dfu_crc32(uint32_t crc, const void *data, size_t size)
{
#if defined(HAL_CRC_MODULE_ENABLED) && defined(BF0_HCPU)
    if (!data || size == 0)
        return crc;
#ifdef RCC_MOD_CRC1
    HAL_RCC_EnableModule(RCC_MOD_CRC1);
#elif defined(RCC_MOD_CRC)
    HAL_RCC_EnableModule(RCC_MOD_CRC);
#endif
    CRC_HandleTypeDef hcrc;
    hcrc.Instance = hwp_crc;
    hcrc.Lock = HAL_UNLOCKED;
    hcrc.State = HAL_CRC_STATE_READY;
    hcrc.Mode = CRC_32;
    HAL_CRC_Setmode_Customized(&hcrc, __RBIT(~crc), 0x04C11DB7U, CRC_32);
    return HAL_CRC_Accumulate(&hcrc, (uint8_t *)data, (uint32_t)size);
#else
    static const uint32_t nibble[16] = {
        0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac,
        0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
        0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c,
        0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c,
    };
    const uint8_t *bytes = data;
    crc = ~crc;
    while (size--)
    {
        crc ^= *bytes++;
        crc = (crc >> 4) ^ nibble[crc & 15];
        crc = (crc >> 4) ^ nibble[crc & 15];
    }
    return ~crc;
#endif
}

static bool path_valid(const char *path, const char *extension)
{
    if (!path || path[0] != '/') return false;
    size_t length = 0, component = 0;
    for (; length < DFU_PATH_SIZE && path[length]; ++length)
    {
        unsigned char c = path[length];
        if (c < 32 || c == '\\' || c == ':') return false;
        if (c == '/')
        {
            if (length && (!component || (component == 1 && path[length - 1] == '.') ||
                          (component == 2 && path[length - 1] == '.' && path[length - 2] == '.')))
                return false;
            component = 0;
        }
        else ++component;
    }
    return length < DFU_PATH_SIZE && component > 4 && path[length - 4] == '.' &&
           (path[length - 3] | 32) == extension[0] && (path[length - 2] | 32) == extension[1] &&
           (path[length - 1] | 32) == extension[2];
}

bool dfu_request_path_valid(const char *path) { return path_valid(path, "zip"); }
bool dfu_font_path_valid(const char *path) { return path_valid(path, "ttf"); }
static bool request_valid(const dfu_request_t *r)
{
    return r && r->zip_size && (r->kind == DFU_REQUEST_FIRMWARE ? dfu_request_path_valid(r->path) :
        r->kind == DFU_REQUEST_FONT && r->font_name[0] &&
        memchr(r->font_name, 0, sizeof(r->font_name)) && dfu_font_path_valid(r->path));
}

bool dfu_font_result_store(uint32_t result, uint32_t signature)
{
    uint32_t record[4] = {0x52464e54u, result, signature, 0};
    record[3] = dfu_crc32(0, record, 12);
    uint32_t check[4];
    return dfu_flash_write(STATE_SECTOR, record, sizeof(record)) &&
        dfu_flash_read(STATE_SECTOR, check, sizeof(check)) && !memcmp(record,check,sizeof(record));
}
bool dfu_font_result_load(uint32_t *result, uint32_t *signature)
{
    uint32_t record[4];
    if (!dfu_flash_read(STATE_SECTOR, record, sizeof(record)) || record[0] != 0x52464e54u ||
        record[3] != dfu_crc32(0,record,12)) return false;
    *result=record[1]; *signature=record[2]; return true;
}

static bool set_flag(uint32_t flag)
{
    uint32_t check;
    return dfu_flash_write(BOOT_FLAG, &flag, sizeof(flag)) &&
           dfu_flash_read(BOOT_FLAG, &check, sizeof(check)) && check == flag;
}

dfu_request_status_t dfu_request_load(dfu_request_t *request)
{
    request_record_t record;
    if (!dfu_flash_read(REQUEST_SECTOR, &record, sizeof(record))) return DFU_REQUEST_BAD;
    if (record.magic == UINT32_MAX) return DFU_REQUEST_EMPTY;
    if (record.magic != REQUEST_MAGIC || record.version != REQUEST_VERSION ||
        record.length != sizeof(*request) || !request ||
        !dfu_flash_read(REQUEST_SECTOR + sizeof(record), request, sizeof(*request)) ||
        !request->zip_size || record.crc != dfu_crc32(0, request, sizeof(*request)) ||
        !request_valid(request)) return DFU_REQUEST_BAD;
    return DFU_REQUEST_VALID;
}

bool dfu_request_store(const dfu_request_t *request)
{
    request_record_t record = {0};
    if (request)
    {
        if (!request_valid(request)) return false;
        record.magic = REQUEST_MAGIC;
        record.version = REQUEST_VERSION;
        record.length = sizeof(*request);
        record.crc = dfu_crc32(0, request, sizeof(*request));
    }
    if (!dfu_flash_erase(REQUEST_SECTOR, DFU_SECTOR_SIZE)) return false;
    if (request && (!dfu_flash_write(REQUEST_SECTOR, &record, sizeof(record)) ||
        !dfu_flash_write(REQUEST_SECTOR + sizeof(record), request, sizeof(*request)))) return false;
    request_record_t check;
    if (!dfu_flash_read(REQUEST_SECTOR, &check, sizeof(check))) return false;
    if (!request) return check.magic == UINT32_MAX;
    if (memcmp(&check, &record, sizeof(check))) return false;
    /* Do not nest several complete path/name records on a shell or boot stack. */
    uint8_t bytes[128];
    for (size_t offset=0; offset<sizeof(*request);) {
        size_t n=sizeof(*request)-offset; if(n>sizeof(bytes))n=sizeof(bytes);
        if (!dfu_flash_read(REQUEST_SECTOR + sizeof(record) + offset, bytes, n) ||
            memcmp(bytes, (const uint8_t *)request + offset, n)) return false;
        offset+=n;
    }
    return true;
}

static bool scan_state(uint32_t *state, uint32_t *next)
{
    *next = 0;
    *state = DFU_STARTED | DFU_TARGET_MASK;
    bool valid = false;
    for (uint32_t address = STATE_JOURNAL; address < VERSION_SLOT; address += sizeof(state_record_t))
    {
        state_record_t record;
        if (!dfu_flash_read(address, &record, sizeof(record))) return false;
        if (record.value == UINT32_MAX && record.inverse == UINT32_MAX)
        {
            *next = address;
            break;
        }
        if ((record.value & ~(DFU_STARTED | DFU_TARGET_MASK)) == STATE_MAGIC &&
            record.value == ~record.inverse)
        {
            uint32_t candidate = record.value & (DFU_STARTED | DFU_TARGET_MASK);
            if ((candidate && !(candidate & DFU_STARTED)) ||
                (valid && (*state & DFU_STARTED) && !(candidate & DFU_STARTED))) return false;
            *state = candidate;
            valid = true;
        }
    }
    return valid;
}

bool dfu_state_load(uint32_t *state)
{
    uint32_t next;
    return scan_state(state, &next);
}

bool dfu_state_append(uint32_t state)
{
    if ((state & ~(DFU_STARTED | DFU_TARGET_MASK)) || (state && !(state & DFU_STARTED))) return false;
    uint32_t current, address;
    bool valid = scan_state(&current, &address);
    if (valid && current == state) return true;
    if (!address || (valid && (current & DFU_STARTED) && !(state & DFU_STARTED))) return false;
    unsigned pending = 0;
    for (uint32_t bits = state & DFU_TARGET_MASK; bits; bits &= bits - 1) ++pending;
    if ((VERSION_SLOT - address) / sizeof(state_record_t) <= pending) return false;
    const uint32_t value = STATE_MAGIC | state;
    const state_record_t record = {value, ~value};
    state_record_t check;
    return dfu_flash_write(address, &record, sizeof(record)) &&
           dfu_flash_read(address, &check, sizeof(check)) &&
           check.value == record.value && check.inverse == record.inverse;
}

typedef struct { dfu_version_t target; uint32_t guard; } version_record_t;
_Static_assert(sizeof(version_record_t)==REQUEST_SECTOR-VERSION_SLOT,"DFU version record size");

static bool version_valid(const dfu_version_t *v)
{
    return v->mark == DFU_VERSION_MARK && v->code && v->code != UINT32_MAX &&
           v->inverse == ~v->code;
}

static bool version_check(uint32_t code, bool reserve)
{
    version_record_t record;
    if (!code || code == UINT32_MAX || !dfu_flash_read(VERSION_SLOT, &record, sizeof(record)))
        return false;
    if (version_valid(&record.target) && record.guard == ~DFU_VERSION_MARK)
        return record.target.code == code;
    /* Never interpret an incomplete reservation as an empty slot. */
    if (record.target.mark != UINT32_MAX || record.target.code != UINT32_MAX ||
        record.target.inverse != UINT32_MAX || record.guard != UINT32_MAX) return false;

    uint32_t state;
    dfu_version_t current;
    if (!dfu_state_load(&state) || state ||
        !dfu_flash_read(HCPU_FLASH_CODE_START_ADDR + DFU_VERSION_OFFSET, &current, sizeof(current)) ||
        !version_valid(&current) || code <= current.code) return false;
    if (!reserve) return true;
    const version_record_t target = {{DFU_VERSION_MARK, code, ~code}, ~DFU_VERSION_MARK};
    return dfu_flash_write(VERSION_SLOT, &target, sizeof(target)) &&
           dfu_flash_read(VERSION_SLOT, &record, sizeof(record)) &&
           !memcmp(&target, &record, sizeof(target));
}

bool dfu_version_allowed(uint32_t code) { return version_check(code, false); }
bool dfu_version_reserve(uint32_t code) { return version_check(code, true); }

bool dfu_start_new(const dfu_request_t *request)
{
    uint32_t flag;
    return dfu_flash_read(BOOT_FLAG, &flag, sizeof(flag)) && flag != 1 &&
           dfu_request_store(request) && dfu_flash_erase(STATE_SECTOR, DFU_SECTOR_SIZE) &&
           dfu_state_append(0) && set_flag(1);
}

bool dfu_leave(void)
{
    uint32_t state;
    return dfu_state_load(&state) && !(state & DFU_TARGET_MASK) &&
           dfu_request_store(NULL) && set_flag(0);
}
