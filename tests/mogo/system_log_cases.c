// SPDX-License-Identifier: Apache-2.0
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "system_log_core.h"
static int s_fault;
static size_t test_fwrite(const void *p, size_t s, size_t n, FILE *f);
static int test_fflush(FILE *f);
static int test_fsync(int fd);
static int test_fclose(FILE *f);
static int test_rename(const char *a, const char *b);
static bool rt_errors;
static int dfs_stat(const char *path,struct stat *st) {
    int result=stat(path,st);
    if (result && rt_errors) errno=-errno;
    return result;
}
static int dfs_remove(const char *path) {
    int result=remove(path);
    if (result && rt_errors) errno=-errno;
    return result;
}
static int dfs_mkdir(const char *path,mode_t mode) {
    int result=mkdir(path,mode);
    if (result && rt_errors) errno=-errno;
    return result;
}
#define stat(path,st) dfs_stat(path,st)
#define remove dfs_remove
#define mkdir dfs_mkdir
#define fwrite test_fwrite
#define fflush test_fflush
#define fsync test_fsync
#define fclose test_fclose
#define rename test_rename
#include "system_log_core.c"
#undef stat
#undef remove
#undef mkdir
#undef fwrite
#undef fflush
#undef fsync
#undef fclose
#undef rename
static size_t test_fwrite(const void *p, size_t s, size_t n, FILE *f) {
    return s_fault == 1 ? 0 : fwrite(p, s, n, f);
}
static int test_fflush(FILE *f) {
    int r = fflush(f);
    return s_fault == 2 ? EOF : r;
}
static int test_fsync(int fd) {
    return s_fault == 3 ? -1 : fsync(fd);
}
static int test_fclose(FILE *f) {
    int r = fclose(f);
    return s_fault == 4 ? EOF : r;
}
static int test_rename(const char *a, const char *b) {
    return s_fault == 5 ? -1 : rename(a, b);
}

static void read_all(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "r");
    assert(f != NULL);
    size_t n = fread(buf, 1, cap - 1, f);
    buf[n] = '\0';
    assert(fclose(f) == 0);
}

static void test_ring(void) {
    uint8_t mem[32];
    syslog_ring_t r;
    syslog_ring_init(&r, mem, sizeof(mem));
    assert(!syslog_ring_push(&r, "line1\n", 6));
    assert(!syslog_ring_push(&r, "line2\n", 6));
    assert(!syslog_ring_push(&r, "line3\n", 6));
    assert(r.len == 18 && r.pushed_lines == 3 && r.dropped_lines == 0);

    // 推入超过剩余容量的行，触发按行边界淘汰旧行。
    // Pushing past free space evicts oldest complete lines cleanly.
    assert(syslog_ring_push(&r, "0123456789abcdef\n", 17));
    assert(r.dropped_lines == 1 && r.dropped_bytes == 6);
    assert(r.len == 29);

    // 部分弹出优先停在换行边界。/ Partial pop stops at newline boundary.
    char out[64];
    size_t n = syslog_ring_pop(&r, out, 10);
    assert(n == 6 && memcmp(out, "line2\n", 6) == 0);
    n = syslog_ring_pop(&r, out, sizeof(out));
    assert(n == 23 && memcmp(out, "line3\n0123456789abcdef\n", 23) == 0);
    assert(r.len == 0);

    // 超长单行截断并补换行。/ Oversized single line truncates cleanly with '\n'.
    char huge[64];
    memset(huge, 'A', sizeof(huge));
    syslog_ring_push(&r, huge, sizeof(huge));
    assert(r.len == sizeof(mem));
    n = syslog_ring_pop(&r, out, sizeof(out));
    assert(n == sizeof(mem) && out[n - 1] == '\n' && out[0] == 'A');
    syslog_ring_reset(&r);
    assert(r.len == 0);
}

static void test_crit_ring(void) {
    char slots[4][SYSLOG_CRIT_LINE_MAX];
    syslog_crit_ring_t c;
    syslog_crit_init(&c, slots, 4);
    assert(!syslog_crit_push(&c, "c0", 2));
    assert(!syslog_crit_push(&c, "c1\n", 3));
    assert(!syslog_crit_push(&c, "c2\n", 3));
    assert(!syslog_crit_push(&c, "c3\n", 3));
    assert(c.count == 4 && c.dropped == 0);

    // 满载后覆写最旧关键槽并计入 dropped。/ Full ring overwrites oldest slot and increments dropped.
    assert(syslog_crit_push(&c, "c4\n", 3));
    assert(c.count == 4 && c.dropped == 1 && c.pushed == 5);

    char out[SYSLOG_CRIT_LINE_MAX];
    assert(syslog_crit_pop(&c, out, sizeof(out)) == 3 && memcmp(out, "c1\n", 3) == 0);
    assert(syslog_crit_pop(&c, out, sizeof(out)) == 3 && memcmp(out, "c2\n", 3) == 0);
    assert(syslog_crit_pop(&c, out, sizeof(out)) == 3 && memcmp(out, "c3\n", 3) == 0);
    assert(syslog_crit_pop(&c, out, sizeof(out)) == 3 && memcmp(out, "c4\n", 3) == 0);
    assert(c.count == 0);

    // 超长关键行截断且以 '\n' 结尾。/ Oversized critical line truncates with trailing '\n'.
    char big[SYSLOG_CRIT_LINE_MAX + 64];
    memset(big, 'Z', sizeof(big));
    assert(!syslog_crit_push(&c, big, sizeof(big)));
    size_t n = syslog_crit_pop(&c, out, sizeof(out));
    assert(n == SYSLOG_CRIT_LINE_MAX - 1 && out[n - 1] == '\n');
}

static void test_formatting_and_redaction(void) {
    char out[512];

    // UTC 2025-11-27 12:00:00 -> 北京时间 UTC+8 2025-11-27 20:00:00
    const int64_t wall = 1764244800LL;
    const char *ansi = "\x1b[0;31mE (420) tag: hello\r\nworld\x1b[0m\n";
    size_t n = syslog_format_line(out, sizeof(out), 420000, wall, ansi, strlen(ansi));
    assert(n > 0 && out[n - 1] == '\n');
    assert(strncmp(out, "2025-11-27 20:00:00 +420ms ", 27) == 0);
    assert(strstr(out, "E (420) tag: hello world") != NULL);
    assert(strchr(out, 0x1b) == NULL);

    // 无效时钟回退为 "---- +<ms>ms "。/ Invalid wall clock falls back to "---- +<ms>ms ".
    n = syslog_format_line(out, sizeof(out), 9876543, -1, "boot ok", 7);
    assert(n > 0 && strcmp(out, "---- +9876ms boot ok\n") == 0);

    // 敏感凭据脱敏：覆盖长值、短值与大小写，且不误伤普通单词（bypass/compass）。
    // Secret redaction covers long/short values and case-insensitivity without hurting bypass/compass.
    const char *sec = "ssid=Home password=hunter2 pass=a token=tok_12345 Authorization: Bearer999 secret=top bypass=1 compass=N";
    n = syslog_format_line(out, sizeof(out), 1000, -1, sec, strlen(sec));
    assert(n > 0);
    assert(strstr(out, "ssid=Home") != NULL);
    assert(strstr(out, "password=***") != NULL && strstr(out, "hunter2") == NULL);
    assert(strstr(out, "pass=***") != NULL);
    assert(strstr(out, "token=***") != NULL && strstr(out, "tok_12345") == NULL);
    assert(strstr(out, "Authorization: ***") != NULL && strstr(out, "Bearer999") == NULL);
    assert(strstr(out, "secret=***") != NULL && strstr(out, "top") == NULL);
    assert(strstr(out, "bypass=1") != NULL && strstr(out, "compass=N") != NULL);

    // 关键日志原地格式化：最长运行时间、脱敏、ANSI 和截断边界均与独立缓冲一致。
    // In-place critical formatting must match separate buffers through redaction, ANSI and clipping.
    char scratch[SYSLOG_PREFIX_ROOM + SYSLOG_CRIT_LINE_MAX];
    char *raw = scratch + SYSLOG_PREFIX_ROOM;
    for (int pad = 0; pad <= 500; ++pad) {
        snprintf(raw, SYSLOG_CRIT_LINE_MAX, "[DIAG/EPD_SCAN] \033[31mop=next\033[0m pass=x %0*d log_io=1", pad, 9);
        size_t length = strlen(raw);
        size_t expected = syslog_format_line(out, sizeof(out), INT64_MAX, wall, raw, length);
        size_t actual = syslog_format_line(scratch, sizeof(out), INT64_MAX, wall, raw, length);
        assert(actual == expected && !memcmp(scratch, out, actual+1));
        // 空间不足时原长覆盖单字节，不扩展为三个星号。/ At capacity one byte is masked in place without expansion.
        const char *masked = strstr(scratch,"pass=");
        assert(masked && (!strncmp(masked,"pass=*** ",9) || !strncmp(masked,"pass=* ",7)));
        assert(!strstr(scratch,"pass=x"));
    }
    // 纯空白或纯转义行被忽略。/ Escape-only or whitespace-only lines return 0.
    const char *blank = "\x1b[0m   \r\n";
    assert(syslog_format_line(out, sizeof(out), 1000, -1, blank, strlen(blank)) == 0);
}

static void test_file_rotation_and_faults(void) {
    const char *dir = "logs";
    const char *cur = "logs/sys.log";
    const char *bak = "logs/sys.log.1";
    syslog_file_t f = {.header_needed = true};
    char buf[4096];

    assert(syslog_file_append(&f, dir, cur, bak, 240, 1, "fw=1.0.2 elf=deadbeef", "row1\n", 5));
    assert(!f.header_needed && f.session == 1 && f.current_bytes > 0 && f.backup_bytes == 0);
    read_all(cur, buf, sizeof(buf));
    assert(strstr(buf, "# syslog fmt=1 tz=UTC+8 session=1 fw=1.0.2 elf=deadbeef") != NULL);
    assert(strstr(buf, "row1\n") != NULL);

    // 同一 session 连续追加不重复写会话头。/ Same session does not repeat header.
    assert(syslog_file_append(&f, dir, cur, bak, 240, 1, "fw=1.0.2 elf=deadbeef", "row2\n", 5));
    read_all(cur, buf, sizeof(buf));
    char *first_hdr = strstr(buf, "# syslog fmt=1");
    assert(first_hdr != NULL && strstr(first_hdr + 1, "# syslog fmt=1") == NULL);
    assert(strstr(buf, "row2\n") != NULL);

    // 超过单文件上限触发轮转到 sys.log.1。/ Exceeding limit rotates sys.log to sys.log.1.
    char pad[177];
    memset(pad, 'x', sizeof(pad) - 1);
    pad[sizeof(pad) - 1] = '\n';
    assert(syslog_file_append(&f, dir, cur, bak, 240, 1, "fw=1.0.2 elf=deadbeef", pad, sizeof(pad)));
    uint32_t cur_sz = 0, bak_sz = 0;
    syslog_file_stat(cur, bak, &cur_sz, &bak_sz);
    assert(cur_sz <= 240 && cur_sz > 0 && bak_sz > 0 && f.current_bytes == cur_sz && f.backup_bytes == bak_sz);
    read_all(bak, buf, sizeof(buf));
    assert(strstr(buf, "row1\n") != NULL && strstr(buf, "row2\n") != NULL);
    read_all(cur, buf, sizeof(buf));
    assert(strstr(buf, "row1\n") == NULL && strstr(buf, "# syslog fmt=1 tz=UTC+8 session=1") != NULL);

    // 注入 fwrite/fflush/fsync/fclose 失败，验证 header_needed 置位并可恢复。
    // Inject fwrite/fflush/fsync/fclose failures and verify recovery.
    for (int fault = 1; fault <= 4; ++fault) {
        s_fault = fault;
        assert(!syslog_file_append(&f, dir, cur, bak, 4096, 1, "fw=1.0.2", "fail\n", 5));
        assert(f.header_needed && f.retry_safe == (fault == 1));
        s_fault = 0;
        assert(syslog_file_append(&f, dir, cur, bak, 4096, 1, "fw=1.0.2", "ok\n", 3));
        assert(!f.header_needed);
    }

    // A new header also counts towards the cap. Reject oversize writes before rotating.
    syslog_file_stat(cur, bak, &cur_sz, &bak_sz);
    assert(!syslog_file_append(&f, dir, cur, bak, 10, 1, "fw=1.0.2", "oversize", 8));
    assert(f.current_bytes == cur_sz && f.backup_bytes == bak_sz);
    // 注入 rename 失败。/ Inject rotation rename failure.
    s_fault = 5;
    assert(!syslog_file_append(&f, dir, cur, bak, 90, 1, "fw=1.0.2", "rotfail\n", 8));
    assert(f.header_needed);
    s_fault = 0;

    // 切换 session 写入新会话头。/ Session bump emits a new session header.
    assert(syslog_file_append(&f, dir, cur, bak, 4096, 2, "fw=1.0.2 seq=2", "s2\n", 3));
    read_all(cur, buf, sizeof(buf));
    assert(strstr(buf, "# syslog fmt=1 tz=UTC+8 session=2 fw=1.0.2 seq=2") != NULL);

    // The next payload fits by itself but the extra session header requires rotation.
    syslog_file_stat(cur,bak,&cur_sz,&bak_sz);
    assert(syslog_file_append(&f,dir,cur,bak,cur_sz+5,3,"fw=1.0.2","row3\n",5));
    assert(f.backup_bytes==cur_sz && f.current_bytes<=cur_sz+5);
    // 清空删除两份文件并清零缓存字节数。/ Clear removes both files and resets cached sizes.
    assert(syslog_file_clear(&f, cur, bak));
    syslog_file_stat(cur, bak, &cur_sz, &bak_sz);
    assert(cur_sz == 0 && bak_sz == 0 && f.current_bytes == 0 && f.backup_bytes == 0 && f.header_needed);
}

int main(void) {
    test_ring();
    test_crit_ring();
    test_formatting_and_redaction();
    test_file_rotation_and_faults();
    rt_errors=true;
    syslog_file_t first={.header_needed=true};
    assert(syslog_file_append(&first,NULL,"logs/sys.log","logs/sys.log.1",512,9,"fw=test","event\n",6));
    assert(syslog_file_clear(&first,"logs/sys.log","logs/sys.log.1"));
    test_file_rotation_and_faults();
    puts("PASS X7P diagnostic rings, redaction, rotation and I/O faults");
    return 0;
}
