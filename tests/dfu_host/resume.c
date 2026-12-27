/* SPDX-License-Identifier: Apache-2.0 */
/* Exercise the production update loop and journal with NOR and LCD faults. */
#include <assert.h>
#include <setjmp.h>
#include <stdlib.h>
#include "ff.h"
#define FF_LFN_BUF 255
#define AM_DIR 16
#define __WFI() abort()
typedef int DIR;
typedef struct { char fname[256]; unsigned fattrib; uint64_t fsize; } FILINFO;
static FRESULT f_opendir(DIR *d,const char *s) { (void)d; (void)s; abort(); }
static FRESULT f_readdir(DIR *d,FILINFO *f) { (void)d; (void)f; abort(); }
static void f_closedir(DIR *d) { (void)d; abort(); }
static FRESULT f_stat(const char *s,FILINFO *f) { assert(s); f->fsize=100; return FR_OK; }
static uint32_t tick;
static uint32_t HAL_GetTick(void) { return tick; }
static void HAL_Delay(uint32_t ms) { tick+=ms; }
#include "../../project/dfu/main.c"

#define BASE 0x12000000u
#define LENGTH 17411u
static const uint32_t bases[]={HCPU_FLASH_CODE_START_ADDR,BUILTIN_RESOURCE_START_ADDR,
                               DFU_ACPU_FLASH_START_ADDR,CUSTOM_EPD_WAVE_TABLE_START_ADDR,
                               DFU_LOADER_START_ADDR,BASE};
static uint8_t nor[0x1000000],staged[6][LENGTH];
static dfu_package_t candidate;
static jmp_buf restart;
static unsigned erases,refreshes,failures,selected,low_at;
static bool bad_flash;

static uint8_t *region(uint32_t a,size_t n) {
    assert(a>=BASE && n && n<=sizeof nor && a-BASE<=sizeof nor-n);
    return nor+(a-BASE);
}
bool dfu_flash_read(uint32_t a,void *dst,size_t n) {
    if (bad_flash && a==bases[3]+4096) return false;
    memcpy(dst,region(a,n),n);
    return true;
}
bool dfu_flash_erase(uint32_t a,size_t n) {
    assert(!(a%4096) && !(n%4096));
    if (a<DFU_LOADER_START_ADDR+DFU_LOADER_SIZE-2*DFU_SECTOR_SIZE) {
        unsigned i=0;
        for (;i<6 && bases[i]!=a;i++) {}
        if (i==5) assert(erases & (1u<<4));
        assert(i<6 && !(erases & (1u<<i)));
        assert(recovery_state & (1u<<i));
        erases|=1u<<i;
    }
    memset(region(a,n),255,n);
    return true;
}
bool dfu_flash_write(uint32_t a,const void *src,size_t n) {
    uint8_t *dst=region(a,n);
    for (size_t i=0;i<n;i++) {
        uint8_t v=((const uint8_t *)src)[i];
        assert((v&dst[i])==v);
        dst[i]=v;
    }
    return true;
}

FRESULT f_open(FIL *f,const char *s,BYTE mode) {
    assert(mode==FA_READ && s[0]>='0' && s[0]<='5');
    selected=s[0]-'0';
    *f=(FIL){.size=LENGTH,.open=1};
    return FR_OK;
}
FRESULT f_read(FIL *f,void *p,UINT n,UINT *got) {
    assert(f->open && f->pos+n<=f->size);
    memcpy(p,staged[selected]+f->pos,n);
    f->pos+=n;
    *got=n;
    return FR_OK;
}
FRESULT f_close(FIL *f) { assert(f->open); f->open=0; return FR_OK; }
dfu_package_result_t dfu_package_prepare(const char *s,dfu_package_t *p,dfu_package_progress_t cb) {
    assert(s && cb);
    *p=candidate;
    cb(DFU_TARGET_WAVEFORM,p->total_size,p->total_size);
    return DFU_PACKAGE_OK;
}
dfu_package_result_t dfu_package_cleanup(void) { return DFU_PACKAGE_OK; }
dfu_package_result_t dfu_package_open(const char *s,dfu_package_t *p) { (void)s; (void)p; abort(); }
unsigned dfu_system_font_prepare(const dfu_request_t *r,bool b,dfu_package_t *p,dfu_package_progress_t cb) {
    (void)r; (void)b; (void)p; (void)cb; abort();
}
void dfu_system_font_cleanup(void) { abort(); }
void dfu_log(const char *s) { assert(s); }
void dfu_reboot(void) { longjmp(restart,1); }
bool dfu_board_init(void) { return true; }
bool dfu_keys_init(void) { return true; }
dfu_key_t dfu_key_poll(void) { abort(); }
FRESULT dfu_media_mount(void) { return FR_OK; }
bool dfu_media_mounted(void) { return true; }
void dfu_media_unmount(void) {}
int dfu_display_init(void) { return 0; }
void dfu_display_clear(void) {}
void dfu_display_text(int x,int y,const char *t) { (void)x; (void)y; (void)t; }
void dfu_display_rect(int x,int y,int w,int h,bool b) { (void)x; (void)y; (void)w; (void)h; (void)b; }
int dfu_display_refresh(void (*service)(void)) {
    (void)service;
    assert(tick-low_at>=10);
    low_at=tick;
    return ++refreshes<=failures?-1:0;
}

static void setup(void) {
    memset(nor,255,sizeof nor);
    request=(dfu_request_t){.zip_size=100,.path="/signed.zip"};
    candidate=(dfu_package_t){.count=4,.total_size=4*LENGTH,.zip_size=100,.signed_manifest=1,.version_code=10104};
    const char *paths[]={"0","1","2","3","4","5"};
    dfu_version_t version={DFU_VERSION_MARK,10104,~10104u};
    for (unsigned i=0;i<6;i++) {
        memset(staged[i],i+13,LENGTH);
        if (i==5) {
            uint32_t n=LENGTH;
            memcpy(staged[i]+0x1000,&n,sizeof(n));
        }
        if (!i) memcpy(staged[i]+DFU_VERSION_OFFSET,&version,sizeof version);
        memcpy(region(bases[i],LENGTH),staged[i],LENGTH);
        candidate.images[i]=(dfu_package_image_t){(dfu_target_t)i,bases[i],LENGTH,
            dfu_crc32(0,staged[i],LENGTH),paths[i]};
    }
    version.code=10102;
    version.inverse=~version.code;
    memcpy(region(bases[0]+DFU_VERSION_OFFSET,sizeof version),&version,sizeof version);
    screen_ok=true;
    bad_flash=false;
    tick=low_at=refreshes=failures=erases=recovery_state=0;
    assert(dfu_start_new(&request));
}
static void success(unsigned mask) {
    if (!setjmp(restart)) {
        const char *err=run_update();
        fprintf(stderr,"unexpected update failure %s\n",err);
        abort();
    }
    assert(erases==mask && dfu_request_load(&request)==DFU_REQUEST_EMPTY);
    for (unsigned i=0;i<6;i++) assert(!memcmp(region(bases[i],LENGTH),staged[i],LENGTH));
}
int main(void) {
    setup();
    candidate.count=6;
    candidate.total_size=6*LENGTH;
    staged[5][0x1000]^=1;
    assert(!strcmp(run_update(),"Staged image size changed") && !erases);
    staged[5][0x1000]^=1;
    *region(bases[4],1)^=1;
    *region(bases[5],1)^=1;
    success(1|16|32);
    setup();
    candidate.count=1;
    candidate.total_size=LENGTH;
    recovery_state=DFU_STARTED|(1u<<DFU_TARGET_RESOURCES);
    assert(!strcmp(run_update(),"Targets still need repair") && !erases);
    recovery_state=0;
    success(1);
    setup();
    failures=20;
    success(1);
    assert(refreshes==3 && !screen_ok);
    setup();
    failures=2;
    *region(bases[3]+LENGTH-1,1)^=1;
    success(9);
    assert(screen_ok);
    setup();
    *region(bases[3],1)^=1;
    failures=20;
    assert(!strcmp(run_update(),"Waveform display failed") && !erases);
    setup();
    bad_flash=true;
    assert(!strcmp(run_update(),"Flash comparison failed") && !erases);
    setup();
    staged[2][LENGTH-1]^=1;
    assert(!strcmp(run_update(),"Staged image CRC failed") && !erases);
    for (unsigned bit=0;bit<=8;bit=bit?bit*2:1) {
        setup();
        assert(dfu_version_reserve(10104));
        memcpy(region(bases[0],LENGTH),staged[0],LENGTH);
        recovery_state=DFU_STARTED|bit;
        assert(dfu_state_append(recovery_state));
        success(bit);
    }
    return 0;
}
