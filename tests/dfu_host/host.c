/* SPDX-License-Identifier: Apache-2.0 */
#include "dfu_package.h"
#include "../../src/services/cloud/x7p_ota_policy.h"
#include "dfu_records.h"
#include "ed25519_verify.h"
#include "ff.h"
#include "ptab.h"
#include "../../font/system_font_format.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#include <direct.h>
#define host_mkdir(p) _mkdir(p)
#else
#include <unistd.h>
#define host_mkdir(p) mkdir((p), 0777)
#endif

#define CHECK(cond)                                                              \
    do                                                                           \
    {                                                                            \
        if (!(cond))                                                             \
        {                                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            exit(1);                                                             \
        }                                                                        \
    } while (0)

/* ---- Simulated TF-card FatFs mapped into a host temp directory ---- */
static char tf_root[512];
static FATFS host_fs = { .csize = 8, .ssize = 512 }; /* 4096 B clusters */
static DWORD host_free_clusters = 4096;
static int host_open_files = 0;

static bool map_path(const char *fat_path, char *out, size_t cap)
{
    if (!fat_path || !tf_root[0]) return false;
    const char *rel = fat_path;
    if (rel[0] == '0' && rel[1] == ':') rel += 2;
    while (*rel == '/') ++rel;
    int n = snprintf(out, cap, "%s/%s", tf_root, rel);
    return n > 0 && (size_t)n < cap;
}

FRESULT f_open(FIL *fp, const char *path, BYTE mode)
{
    char real[768];
    if (!fp || !map_path(path, real, sizeof(real))) return FR_INVALID_NAME;
    memset(fp, 0, sizeof(*fp));
    if (mode & FA_CREATE_NEW)
    {
        struct stat st;
        if (stat(real, &st) == 0) return FR_EXIST;
        fp->fp = fopen(real, "wb");
        if (!fp->fp) return FR_NO_PATH;
    }
    else if (mode & FA_WRITE)
    {
        fp->fp = fopen(real, "wb");
        if (!fp->fp) return FR_NO_PATH;
    }
    else
    {
        fp->fp = fopen(real, "rb");
        if (!fp->fp) return FR_NO_FILE;
        if (fseek(fp->fp, 0, SEEK_END) != 0) { fclose(fp->fp); fp->fp = NULL; return FR_DISK_ERR; }
        long end = ftell(fp->fp);
        if (end < 0 || fseek(fp->fp, 0, SEEK_SET) != 0) { fclose(fp->fp); fp->fp = NULL; return FR_DISK_ERR; }
        fp->size = (FSIZE_t)end;
    }
    fp->open = 1;
    ++host_open_files;
    return FR_OK;
}

FRESULT f_close(FIL *fp)
{
    if (!fp || !fp->open || !fp->fp) return FR_INT_ERR;
    int rc = fclose(fp->fp);
    fp->fp = NULL;
    fp->open = 0;
    --host_open_files;
    return rc == 0 ? FR_OK : FR_DISK_ERR;
}

FRESULT f_read(FIL *fp, void *buff, UINT btr, UINT *br)
{
    if (!fp || !fp->open || !fp->fp || !br) return FR_INT_ERR;
    size_t n = fread(buff, 1, btr, fp->fp);
    *br = (UINT)n;
    fp->pos += (FSIZE_t)n;
    return ferror(fp->fp) ? FR_DISK_ERR : FR_OK;
}

FRESULT f_write(FIL *fp, const void *buff, UINT btw, UINT *bw)
{
    if (!fp || !fp->open || !fp->fp || !bw) return FR_INT_ERR;
    size_t n = fwrite(buff, 1, btw, fp->fp);
    *bw = (UINT)n;
    fp->pos += (FSIZE_t)n;
    if (fp->pos > fp->size) fp->size = fp->pos;
    return ferror(fp->fp) ? FR_DISK_ERR : FR_OK;
}

FRESULT f_lseek(FIL *fp, FSIZE_t ofs)
{
    if (!fp || !fp->open || !fp->fp) return FR_INT_ERR;
    if (fseek(fp->fp, (long)ofs, SEEK_SET) != 0) return FR_DISK_ERR;
    fp->pos = ofs;
    return FR_OK;
}

FRESULT f_sync(FIL *fp)
{
    if (!fp || !fp->open || !fp->fp) return FR_INT_ERR;
    return fflush(fp->fp) == 0 ? FR_OK : FR_DISK_ERR;
}

FRESULT f_unlink(const char *path)
{
    char real[768];
    if (!map_path(path, real, sizeof(real))) return FR_INVALID_NAME;
    if (remove(real) == 0) return FR_OK;
    return errno == ENOENT ? FR_NO_FILE : FR_DENIED;
}

FRESULT f_mkdir(const char *path)
{
    char real[768];
    if (!map_path(path, real, sizeof(real))) return FR_INVALID_NAME;
    if (host_mkdir(real) == 0) return FR_OK;
    return errno == EEXIST ? FR_EXIST : FR_DENIED;
}

FRESULT f_getfree(const char *path, DWORD *nclst, FATFS **fatfs)
{
    (void)path;
    if (!nclst || !fatfs) return FR_INT_ERR;
    *nclst = host_free_clusters;
    *fatfs = &host_fs;
    return FR_OK;
}

/* ---- Simulated 2-sector NOR Flash for dfu_records.c ---- */
#define SIM_FLASH_BASE (DFU_LOADER_START_ADDR + DFU_LOADER_SIZE - 2u * DFU_SECTOR_SIZE)
#define SIM_FLASH_SIZE (2u * DFU_SECTOR_SIZE)
static uint8_t sim_flash[SIM_FLASH_SIZE];
static dfu_version_t installed;
static bool fail_flash_write;
static bool fail_flash_erase;
static size_t partial_flash_write_bytes;

static void flash_reset(void)
{
    memset(sim_flash, 0xFF, sizeof(sim_flash));
    installed=(dfu_version_t){DFU_VERSION_MARK,10028u,~10028u};
    fail_flash_write = false;
    fail_flash_erase = false;
    partial_flash_write_bytes = 0;
}

bool dfu_flash_read(uint32_t address, void *data, size_t size)
{
    static const uint32_t base[] = {BUILTIN_RESOURCE_START_ADDR, DFU_ACPU_FLASH_START_ADDR,
                                    CUSTOM_EPD_WAVE_TABLE_START_ADDR};
    static const uint32_t limit[] = {BUILTIN_RESOURCE_SIZE, DFU_ACPU_FLASH_SIZE, CUSTOM_EPD_WAVE_TABLE_SIZE};
    static const char *const files[] = {"resources.bin", "acpu.bin", "waveform.bin"};
    for (unsigned i=0; i<3; ++i) {
        if (address < base[i] || size > limit[i] || address-base[i] > limit[i]-size) continue;
        char path[768];
        snprintf(path,sizeof(path),"%s/installed/%s",tf_root,files[i]);
        FILE *f=fopen(path,"rb");
        if (!f) return false;
        bool ok=!fseek(f,(long)(address-base[i]),SEEK_SET) && fread(data,1,size,f)==size;
        fclose(f);
        return ok;
    }
    if (address==HCPU_FLASH_CODE_START_ADDR+DFU_VERSION_OFFSET && size==sizeof(installed)) {
        memcpy(data,&installed,size);
        return true;
    }
    if (address < SIM_FLASH_BASE || size > SIM_FLASH_SIZE ||
        address - SIM_FLASH_BASE > SIM_FLASH_SIZE - size)
        return false;
    memcpy(data, sim_flash + (address - SIM_FLASH_BASE), size);
    return true;
}

bool dfu_flash_write(uint32_t address, const void *data, size_t size)
{
    if (fail_flash_write) return false;
    if (address < SIM_FLASH_BASE || size > SIM_FLASH_SIZE ||
        address - SIM_FLASH_BASE > SIM_FLASH_SIZE - size)
        return false;
    const uint8_t *src = (const uint8_t *)data;
    uint8_t *dst = sim_flash + (address - SIM_FLASH_BASE);
    size_t count = size;
    bool torn = false;
    if (partial_flash_write_bytes > 0)
    {
        if (partial_flash_write_bytes < count)
            count = partial_flash_write_bytes;
        partial_flash_write_bytes = 0;
        torn = true;
    }
    /* NOR flash can only program 1->0 bits without erasing. */
    for (size_t i = 0; i < count; ++i)
        dst[i] &= src[i];
    return !torn;
}

bool dfu_flash_erase(uint32_t address, size_t size)
{
    if (fail_flash_erase) return false;
    if (address < SIM_FLASH_BASE || size > SIM_FLASH_SIZE ||
        (address % DFU_SECTOR_SIZE) != 0 || (size % DFU_SECTOR_SIZE) != 0 ||
        address - SIM_FLASH_BASE > SIM_FLASH_SIZE - size)
        return false;
    memset(sim_flash + (address - SIM_FLASH_BASE), 0xFF, size);
    return true;
}

static void test_records(void)
{
    /* 1. Standard IEEE 802.3 CRC32 check vector */
    CHECK(dfu_crc32(0, "123456789", 9) == 0xCBF43926u);
    CHECK(dfu_crc32(dfu_crc32(0, "1234", 4), "56789", 5) == 0xCBF43926u);

    x7p_receipt_t receipt = {.delay=30000};
    CHECK(x7p_receipt_left(&receipt, 29999) == 1);
    CHECK(!x7p_receipt_left(&receipt, 30000));
    x7p_receipt_result(&receipt, 0, UINT32_MAX-10, 15000);
    CHECK(x7p_receipt_left(&receipt, 9) == 14980);
    CHECK(!x7p_receipt_left(&receipt, 14989));
    x7p_receipt_result(&receipt, 503, 14989, 15000);
    CHECK(!receipt.delay);
    receipt = (x7p_receipt_t){0};
    x7p_receipt_result(&receipt, 401, 1000, 15000);
    CHECK(!receipt.delay && !receipt.retried);
    x7p_receipt_result(&receipt, 503, 2000, 15000);
    CHECK(receipt.delay == 15000 && receipt.retried);
    x7p_receipt_result(&receipt, 200, 17000, 15000);
    CHECK(!receipt.delay);

    CHECK(!x7p_auto_due(false, 1800000000, 0));
    CHECK(!x7p_auto_due(true, 0, 0));
    CHECK(!x7p_auto_due(true, 1800043199, 1800000000));
    CHECK(x7p_auto_due(true, 1800043200, 1800000000));
    CHECK(x7p_auto_due(true, 1800000000, 1800043200));
    CHECK(x7p_range_matches("bytes 123-199/200",123,200));
    CHECK(!x7p_range_matches("bytes 122-199/200",123,200));
    CHECK(!x7p_range_matches("bytes 123-198/200",123,200));
    CHECK(!x7p_range_matches("bytes 123-199/201",123,200));
    CHECK(!x7p_range_matches("bytes 0-199/200",0,200));
    CHECK(x7p_download_retry(0,0,false,false,false));
    CHECK(x7p_download_retry(1,206,false,false,false));
    CHECK(x7p_download_retry(2,503,false,false,false));
    CHECK(!x7p_download_retry(3,503,false,false,false));
    CHECK(!x7p_download_retry(1,401,false,false,false));
    CHECK(!x7p_download_retry(1,206,false,false,true));
    CHECK(!x7p_download_retry(1,0,true,false,false));
    CHECK(!x7p_download_retry(1,200,false,true,false));
    CHECK(!x7p_install_power(false, false, true, 29));
    CHECK(!x7p_install_power(false, false, false, 80));
    CHECK(x7p_install_power(false, false, true, 30));
    CHECK(x7p_install_power(true, false, false, -1));
    CHECK(x7p_install_power(false, true, true, 4));
    CHECK(x7p_offer_matches("mogo-x7p", DFU_PACKAGE_BOARD, DFU_PACKAGE_LAYOUT));
    CHECK(!x7p_offer_matches(NULL, DFU_PACKAGE_BOARD, DFU_PACKAGE_LAYOUT));
    CHECK(!x7p_offer_matches("mogo-e4p", DFU_PACKAGE_BOARD, DFU_PACKAGE_LAYOUT));
    CHECK(!x7p_offer_matches("mogo-x7p", "other", DFU_PACKAGE_LAYOUT));
    CHECK(!x7p_offer_matches("mogo-x7p", DFU_PACKAGE_BOARD, "mogo-x7p-dfu-v1"));
    CHECK(x7p_cache_file("ota_10004.zip") && x7p_cache_file("ota_10004.zip.part"));
    CHECK(!x7p_cache_file("other.zip") && !x7p_cache_file("ota_.zip"));
    CHECK(!x7p_cache_file("ota_1.zip.bak") && !x7p_cache_file("ota_../secret"));
    x7p_ota_pending_t pending = {1, 10003, 10004};
    CHECK(x7p_pending_valid(&pending, sizeof(pending)));
    CHECK(!x7p_pending_valid(&pending, sizeof(pending)-1));
    pending.target = pending.from;
    CHECK(!x7p_pending_valid(&pending, sizeof(pending)));
    uint32_t sizes[6] = {4097, 8192, 1, 4096, 0, 0};
    /* 2 ZIP clusters, 6 image clusters, 3 for directories. */
    CHECK(x7p_space_available(11 * 4096, 4096, 8192, 0, sizes));
    CHECK(!x7p_space_available(11 * 4096 - 1, 4096, 8192, 0, sizes));
    CHECK(x7p_space_available(10 * 4096, 4096, 8192, 4096, sizes));
    CHECK(x7p_space_available(9 * 4096, 4096, 8192, 8192, sizes));
    CHECK(!x7p_space_available(UINT64_MAX, 0, 8192, 0, sizes));
    CHECK(!x7p_space_available(UINT64_MAX, 4096, UINT64_MAX, 0, sizes));
    sizes[1] = 0;
    CHECK(!x7p_space_available(UINT64_MAX, 4096, 8192, 0, sizes));

    CHECK(x7p_cache_file("ota_10133.compact.zip.part") && x7p_cache_file("ota_3.compact.zip"));
    CHECK(x7p_download_space(10*4096,4096,8192,0,sizes,true));
    sizes[4]=1;
    CHECK(!x7p_download_space(UINT64_MAX,4096,8192,0,sizes,true));

    /* A font-only update may fill exactly its slot, never the next sector. */
    system_font_header_t header = {
        .magic = SYSTEM_FONT_MAGIC, .version = 1, .font_bytes = 4096, .name = "Test",
        .packed_bytes = SYSTEM_FONT_SLOT_BYTES - SYSTEM_FONT_HEADER_BYTES,
    };
    CHECK(SYSTEM_FONT_SLOT_BYTES == 3456 * 1024u);
    header.header_crc = system_font_crc(0, &header, offsetof(system_font_header_t, header_crc));
    CHECK(system_font_header_valid(&header));
    ++header.packed_bytes;
    header.header_crc = system_font_crc(0, &header, offsetof(system_font_header_t, header_crc));
    CHECK(!system_font_header_valid(&header));

    /* 2. Request & font path validation */
    CHECK(dfu_request_path_valid("/update.zip"));
    CHECK(dfu_request_path_valid("/dir/fw_v2.ZIP"));
    CHECK(!dfu_request_path_valid(NULL));
    CHECK(!dfu_request_path_valid("update.zip"));
    CHECK(!dfu_request_path_valid("/.zip"));
    CHECK(!dfu_request_path_valid("/dir/../update.zip"));
    CHECK(!dfu_request_path_valid("/dir/./update.zip"));
    CHECK(!dfu_request_path_valid("/dir//update.zip"));
    CHECK(!dfu_request_path_valid("/dir\\update.zip"));
    CHECK(!dfu_request_path_valid("/0:update.zip"));
    CHECK(!dfu_request_path_valid("/update.bin"));
    CHECK(!dfu_request_path_valid("/bad\x01.zip"));
    CHECK(dfu_font_path_valid("/fonts/MogoSC-Medium.ttf"));
    CHECK(dfu_font_path_valid("/fonts/Book.TTF"));
    CHECK(!dfu_font_path_valid("/fonts/Book.zip"));
    CHECK(!dfu_font_path_valid("/fonts/../Book.ttf"));

    /* 3. Empty flash -> DFU_REQUEST_EMPTY, state_load false */
    flash_reset();
    dfu_request_t loaded = {0};
    uint32_t state = 99;
    CHECK(dfu_request_load(&loaded) == DFU_REQUEST_EMPTY);
    CHECK(!dfu_state_load(&state));
    CHECK(!dfu_leave());

    /* 4. Reject invalid request */
    dfu_request_t bad_req = {0};
    strcpy(bad_req.path, "/bad.bin");
    bad_req.zip_size = 128;
    CHECK(!dfu_request_store(&bad_req));
    CHECK(!dfu_start_new(&bad_req));

    /* 5. Start new firmware DFU + reload + block re-entry while active */
    dfu_request_t req = {0};
    req.zip_size = 65536;
    req.kind = DFU_REQUEST_FIRMWARE;
    strcpy(req.path, "/fw/release.zip");
    CHECK(dfu_start_new(&req));
    CHECK(dfu_request_load(&loaded) == DFU_REQUEST_VALID);
    CHECK(loaded.zip_size == req.zip_size && strcmp(loaded.path, req.path) == 0);
    CHECK(dfu_state_load(&state) && state == 0);
    /* Active boot flag == 1 must block starting another overlapping DFU. */
    CHECK(!dfu_start_new(&req));

    /* 6. Append state journal across targets + reject illegal transitions */
    CHECK(!dfu_state_append(0x03u)); /* pending targets without DFU_STARTED invalid */
    CHECK(dfu_state_append(DFU_STARTED | 0x05u));
    CHECK(dfu_state_load(&state) && state == (DFU_STARTED | 0x05u));
    /* Idempotent append of identical state succeeds */
    CHECK(dfu_state_append(DFU_STARTED | 0x05u));
    /* Cannot regress from DFU_STARTED back to 0 */
    CHECK(!dfu_state_append(0));
    /* Cannot leave while targets remain pending */
    CHECK(!dfu_leave());

    /* 6b. Power-loss mid-write leaves half-written (4-of-8 byte) journal slot;
     *     scan_state must ignore the torn record, preserve previous valid state,
     *     and allow the next append to advance into the following erased slot. */
    partial_flash_write_bytes = 4u;
    CHECK(!dfu_state_append(DFU_STARTED | 0x04u));
    /* Confirm slot #2 at STATE_JOURNAL + 16 actually has first 4 bytes programmed and last 4 bytes 0xFF. */
    {
        uint32_t torn_slot[2] = {0};
        CHECK(dfu_flash_read(SIM_FLASH_BASE + 512u + 16u, torn_slot, sizeof(torn_slot)));
        CHECK(torn_slot[0] != UINT32_MAX && torn_slot[1] == UINT32_MAX);
    }
    CHECK(dfu_state_load(&state) && state == (DFU_STARTED | 0x05u));
    CHECK(!dfu_leave());

    /* Finish target 0 -> advances past torn slot, only target 2 left */
    CHECK(dfu_state_append(DFU_STARTED | 0x04u));
    CHECK(dfu_state_load(&state) && state == (DFU_STARTED | 0x04u));
    CHECK(!dfu_leave());

    /* Finish target 2 -> DFU_STARTED with 0 pending -> dfu_leave succeeds */
    CHECK(dfu_state_append(DFU_STARTED));
    CHECK(dfu_state_load(&state) && state == DFU_STARTED);
    CHECK(dfu_leave());
    CHECK(dfu_request_load(&loaded) == DFU_REQUEST_EMPTY);

    /* 7. Request corruption detection */
    flash_reset();
    CHECK(dfu_request_store(&req));
    CHECK(dfu_request_load(&loaded) == DFU_REQUEST_VALID);
    CHECK(sim_flash[DFU_SECTOR_SIZE + 4] == 3u);
    sim_flash[DFU_SECTOR_SIZE + 4] = 2u;
    CHECK(dfu_request_load(&loaded) == DFU_REQUEST_BAD);
    sim_flash[DFU_SECTOR_SIZE + 4] = 3u;
    /* Flip a bit in stored payload */
    sim_flash[DFU_SECTOR_SIZE + 20] ^= 0x01u;
    CHECK(dfu_request_load(&loaded) == DFU_REQUEST_BAD);

    /* 8. Font result store/load + CRC corruption detection */
    flash_reset();
    uint32_t fres = 0, fsig = 0;
    CHECK(!dfu_font_result_load(&fres, &fsig));
    CHECK(dfu_font_result_store(42u, 0x12345678u));
    CHECK(dfu_font_result_load(&fres, &fsig) && fres == 42u && fsig == 0x12345678u);
    sim_flash[4] ^= 0x80u;
    CHECK(!dfu_font_result_load(&fres, &fsig));

    /* 9. Flash write/erase failure propagation */
    flash_reset();
    fail_flash_erase = true;
    CHECK(!dfu_request_store(&req));
    fail_flash_erase = false;
    fail_flash_write = true;
    CHECK(!dfu_request_store(&req));
    fail_flash_write = false;

    /* Pin only a newer signed version, even if the old main image is erased. */
    flash_reset();
    CHECK(!dfu_version_allowed(10029u));
    CHECK(dfu_start_new(&req));
    CHECK(!dfu_version_allowed(10027u) && !dfu_version_allowed(10028u));
    CHECK(!dfu_version_allowed(0) && !dfu_version_allowed(UINT32_MAX));
    installed.inverse=0;
    CHECK(!dfu_version_reserve(10029u));
    installed.inverse=~installed.code;
    CHECK(dfu_version_allowed(10029u) && dfu_version_allowed(10030u));
    fail_flash_write=true;
    CHECK(!dfu_version_reserve(10029u));
    fail_flash_write=false;
    CHECK(dfu_version_reserve(10029u));
    CHECK(dfu_state_append(DFU_STARTED|1u));
    memset(&installed,0xff,sizeof installed);
    CHECK(dfu_request_store(NULL) && dfu_request_store(&req));
    CHECK(dfu_version_reserve(10029u) && !dfu_version_allowed(10028u) && !dfu_version_allowed(10030u));
    CHECK(dfu_state_append(DFU_STARTED) && dfu_leave());
    installed=(dfu_version_t){DFU_VERSION_MARK,10029u,~10029u};
    CHECK(dfu_start_new(&req));
    CHECK(!dfu_version_allowed(10029u) && dfu_version_allowed(10030u));
    for (size_t cut=1;cut<16;cut++) {
        flash_reset();
        CHECK(dfu_start_new(&req));
        partial_flash_write_bytes=cut;
        CHECK(!dfu_version_reserve(10029u));
        CHECK(!dfu_version_allowed(10029u) && !dfu_version_allowed(10027u));
        CHECK(dfu_state_load(&state) && state==0 && dfu_leave());
    }
    flash_reset();
    CHECK(dfu_start_new(&req) && dfu_version_reserve(10029u));
    /* One initial state and 222 start/finish pairs leave one slot. A new target needs two. */
    for (unsigned i=0;i<444;i++)
        CHECK(dfu_state_append(DFU_STARTED|(i%2?0:1)));
    CHECK(dfu_state_append(DFU_STARTED));
    CHECK(!dfu_state_append(DFU_STARTED|1u) && dfu_version_allowed(10029u));
    puts("PASS dfu version journal: strict upgrades, restart, interrupted pin, mixed requests and full state sector");
    puts("PASS dfu_records (CRC32, paths, state journal, power-loss reload, corruption, faults)");
}

static uint32_t progress_calls;
static uint32_t progress_last_done;
static uint32_t progress_total;

static void on_progress(dfu_target_t target, uint32_t done, uint32_t total)
{
    (void)target;
    if (progress_calls > 0)
    {
        CHECK(total == progress_total);
        CHECK(done >= progress_last_done);
    }
    progress_total = total;
    progress_last_done = done;
    ++progress_calls;
}

static bool parse_hex32(const char *hex, uint8_t out[32])
{
    if (!hex || strlen(hex) != 64u) return false;
    for (size_t i = 0; i < 32u; ++i)
    {
        unsigned v = 0;
        if (sscanf(hex + 2u * i, "%2x", &v) != 1) return false;
        out[i] = (uint8_t)v;
    }
    return true;
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    if (strcmp(argv[1], "records") == 0)
    {
        test_records();
        return 0;
    }
    if (argc < 4) return 2;
    snprintf(tf_root, sizeof(tf_root), "%s", argv[2]);
    const char *zip_path = argv[3];
    if (argc >= 5 && argv[4][0])
    {
        uint8_t pub[32];
        CHECK(parse_hex32(argv[4], pub));
        flash_reset();
        CHECK(dfu_state_append(0));
        if (argc==6) {
            char *end=NULL;
            unsigned long code=strtoul(argv[5],&end,10);
            CHECK(*argv[5] && !*end && code<UINT32_MAX);
            installed.code=(uint32_t)code;
            installed.inverse=~installed.code;
        }
        dfu_package_set_pubkey(pub);
    }

    if (strcmp(argv[1], "open") == 0)
    {
        dfu_package_t pkg;
        dfu_package_result_t rc = dfu_package_open(zip_path, &pkg);
        CHECK(host_open_files == 0);
        printf("rc=%d count=%u total=%u signed=%u migrate=%u\n",
               (int)rc, pkg.count, pkg.total_size, (unsigned)pkg.signed_manifest,
               (unsigned)pkg.migrate_flash_config);
        for (unsigned i = 0; i < pkg.count; ++i)
            printf("img=%u target=%d addr=0x%08X size=%u crc=0x%08X\n",
                   i, (int)pkg.images[i].target, pkg.images[i].address,
                   pkg.images[i].size, pkg.images[i].crc32);
        return 0;
    }
    if (strcmp(argv[1], "prepare") == 0 || strcmp(argv[1], "nospace") == 0)
    {
        if (strcmp(argv[1], "nospace") == 0) host_free_clusters = 1;
        progress_calls = 0;
        progress_last_done = 0;
        progress_total = 0;
        dfu_package_t pkg;
        dfu_package_result_t rc = dfu_package_prepare(zip_path, &pkg, on_progress);
        CHECK(host_open_files == 0);
        if (rc == DFU_PACKAGE_OK)
        {
            CHECK(progress_calls >= pkg.count * 2u);
            CHECK(progress_last_done == pkg.total_size);
        }
        printf("rc=%d count=%u total=%u progress=%u\n",
               (int)rc, pkg.count, pkg.total_size, progress_calls);
        return 0;
    }
    if (strcmp(argv[1], "cleanup") == 0)
    {
        dfu_package_result_t rc = dfu_package_cleanup();
        CHECK(rc == DFU_PACKAGE_OK && host_open_files == 0);
        printf("rc=%d\n", (int)rc);
        return 0;
    }
    return 2;
}
