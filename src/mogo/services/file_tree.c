// SPDX-License-Identifier: GPL-3.0-only
/* Bounded TF-card copy/move/delete helpers; preserve source on copy failure and never overwrite existing targets. */
#include "file_tree.h"
#include "tts_private.h"
#include "mogo_memory.h"
#include "storage.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef MOGO_HOST
#include <rtthread.h>
#endif

#define TREE_DEPTH_MAX 8u
#define TREE_NODES_MAX 1000u
#define TREE_PATH_MAX STORAGE_PATH_MAX

bool file_tree_same_or_below(const char *path, const char *directory) {
    if (!path || !directory || !*directory) return false;
    size_t n = strlen(directory);
    while (n > 1 && directory[n - 1] == '/') --n;
    return !strncmp(path, directory, n) && (!path[n] || path[n] == '/');
}

const char *file_tree_path_suffix(const char *path, const char *prefix) {
    if (!path || !prefix || !*prefix) return NULL;
    size_t n = strlen(prefix);
    while (n > 1 && prefix[n - 1] == '/') --n;
    if (strncmp(path, prefix, n)) return NULL;
    if (path[n] == 0 || path[n] == '/') return path + n;
    return NULL;
}

bool file_tree_is_book_path(const char *path) {
    if (!path) return false;
    const char *dot = strrchr(path, '.');
    return dot && (!strcasecmp(dot, ".epub") || !strcasecmp(dot, ".txt") ||
                   !strcasecmp(dot, ".mobi") || !strcasecmp(dot, ".azw3"));
}

bool file_tree_trim_name(const char *input, char *out, size_t cap) {
    if (!input || !out || cap < 2) return false;
    while (*input == ' ' || *input == '\t') ++input;
    size_t n = strlen(input);
    while (n && (input[n - 1] == ' ' || input[n - 1] == '\t')) --n;
    if (!n || n >= cap) {
        out[0] = 0;
        return false;
    }
    memcpy(out, input, n);
    out[n] = 0;
    return true;
}

bool file_tree_category_name_valid(const char *name) {
    if (!name) return false;
    size_t n = strnlen(name, 97);
    if (!n || n > 96 || name[0] == '.' || name[0] == ' ' ||
        name[n - 1] == '.' || name[n - 1] == ' ' ||
        !strcmp(name, "全部书籍") || !strcmp(name, "未分类") || !strcmp(name, "已隐藏") ||
        !strcasecmp(name, "All books") || !strcasecmp(name, "Uncategorized") || !strcasecmp(name, "Hidden"))
        return false;
    unsigned chars = 0;
    for (size_t i = 0; i < n;) {
        if (++chars > 24) return false;
        unsigned char c = (unsigned char)name[i++];
        unsigned more = 0;
        uint32_t cp = 0;
        if (c < 32 || c == 127 || strchr("/\\:*?\"<>|", c)) return false;
        if (c < 128) continue;
        if (c >= 0xc2 && c <= 0xdf) { cp = c & 31u; more = 1; }
        else if (c >= 0xe0 && c <= 0xef) { cp = c & 15u; more = 2; }
        else if (c >= 0xf0 && c <= 0xf4) { cp = c & 7u; more = 3; }
        else return false;
        unsigned width = more;
        while (more--) {
            if (i == n || ((unsigned char)name[i] & 0xc0u) != 0x80u) return false;
            cp = (cp << 6) | ((unsigned char)name[i++] & 63u);
        }
        if ((width == 2 && cp < 0x800u) || (width == 3 && cp < 0x10000u) ||
            (cp >= 0xd800u && cp <= 0xdfffu) || cp > 0x10ffffu)
            return false;
    }
    return true;
}

static bool child_path(const char *parent, const char *name, char out[TREE_PATH_MAX]) {
    if (!name[0] || !strcmp(name, ".") || !strcmp(name, "..") || strchr(name, '/')) return false;
    int n = snprintf(out, TREE_PATH_MAX, "%s/%s", parent, name);
    return n > 0 && (size_t)n < TREE_PATH_MAX;
}

static bool not_found_errno(void) {
    return errno == ENOENT || errno == -ENOENT;
}

static file_tree_err_t inspect_at(const char *path, unsigned depth, file_tree_info_t *info) {
    if (depth > TREE_DEPTH_MAX || ++info->nodes > TREE_NODES_MAX) return FT_ERR_SIZE;
    struct stat st;
    if (stat(path, &st)) return not_found_errno() ? FT_ERR_NOT_FOUND : FT_ERR_IO;
    if (S_ISREG(st.st_mode)) {
        if (st.st_size < 0 || UINT64_MAX - info->bytes < (uint64_t)st.st_size) return FT_ERR_SIZE;
        info->bytes += (uint64_t)st.st_size;
        return FT_OK;
    }
    if (!S_ISDIR(st.st_mode)) return FT_ERR_UNSUPPORTED;
    DIR *dir = opendir(path);
    if (!dir) return FT_ERR_IO;
    char *child = mogo_alloc(TREE_PATH_MAX);
    if (!child) {
        closedir(dir);
        return FT_ERR_NO_MEM;
    }
    file_tree_err_t err = FT_OK;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno) err = FT_ERR_IO;
            break;
        }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        if (!child_path(path, entry->d_name, child)) {
            err = FT_ERR_SIZE;
            break;
        }
        err = inspect_at(child, depth + 1, info);
        if (err != FT_OK) break;
    }
    mogo_free(child);
    if (closedir(dir)) err = FT_ERR_IO;
    return err;
}

file_tree_err_t file_tree_inspect(const char *path, file_tree_info_t *info) {
    if (tts_private_path(path) || !path || !*path || !info) return FT_ERR_ARG;
    *info = (file_tree_info_t){0};
    return inspect_at(path, 0, info);
}

static file_tree_err_t delete_at(const char *path, unsigned depth,
                                 file_tree_deleted_cb_t callback, void *ctx) {
    if (depth > TREE_DEPTH_MAX) return FT_ERR_SIZE;
    struct stat st;
    if (stat(path, &st)) return not_found_errno() ? FT_ERR_NOT_FOUND : FT_ERR_IO;
    if (S_ISREG(st.st_mode)) {
        if (unlink(path)) return FT_ERR_IO;
        if (callback) callback(path, false, ctx);
        return FT_OK;
    }
    if (!S_ISDIR(st.st_mode)) return FT_ERR_UNSUPPORTED;
    DIR *dir = opendir(path);
    if (!dir) return FT_ERR_IO;
    char *child = mogo_alloc(TREE_PATH_MAX);
    if (!child) {
        closedir(dir);
        return FT_ERR_NO_MEM;
    }
    file_tree_err_t err = FT_OK;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno) err = FT_ERR_IO;
            break;
        }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        if (!child_path(path, entry->d_name, child)) {
            err = FT_ERR_SIZE;
            break;
        }
        err = delete_at(child, depth + 1, callback, ctx);
        if (err != FT_OK) break;
    }
    mogo_free(child);
    if (closedir(dir)) err = FT_ERR_IO;
    if (err == FT_OK && rmdir(path)) err = FT_ERR_IO;
    if (err == FT_OK && callback) callback(path, true, ctx);
    return err;
}

file_tree_err_t file_tree_delete(const char *path, file_tree_deleted_cb_t callback, void *ctx) {
    file_tree_info_t info;
    file_tree_err_t err = file_tree_inspect(path, &info);
    return err == FT_OK ? delete_at(path, 0, callback, ctx) : err;
}

static file_tree_err_t copy_file(const char *source, const char *target) {
    unsigned char *buffer = mogo_alloc(4096);
    if (!buffer) return FT_ERR_NO_MEM;
    FILE *in = fopen(source, "rb");
    if (!in) {
        mogo_free(buffer);
        return FT_ERR_IO;
    }
    FILE *out = fopen(target, "wb");
    if (!out) {
        fclose(in);
        mogo_free(buffer);
        return FT_ERR_IO;
    }
    file_tree_err_t err = FT_OK;
    for (;;) {
        size_t n = fread(buffer, 1, 4096, in);
        if (n && fwrite(buffer, 1, n, out) != n) {
            err = FT_ERR_IO;
            break;
        }
        if (n < 4096) {
            if (ferror(in)) err = FT_ERR_IO;
            break;
        }
#ifndef MOGO_HOST
        rt_thread_mdelay(1);
#endif
    }
    if (fclose(in)) err = FT_ERR_IO;
    if (fclose(out)) err = FT_ERR_IO;
    mogo_free(buffer);
    if (err != FT_OK) (void)unlink(target);
    return err;
}

static file_tree_err_t copy_at(const char *source, const char *target, unsigned depth) {
    if (depth > TREE_DEPTH_MAX) return FT_ERR_SIZE;
    struct stat st;
    if (stat(source, &st)) return FT_ERR_IO;
    if (S_ISREG(st.st_mode)) return copy_file(source, target);
    if (!S_ISDIR(st.st_mode)) return FT_ERR_UNSUPPORTED;
    if (mkdir(target, 0775)) return FT_ERR_IO;
    DIR *dir = opendir(source);
    if (!dir) {
        (void)rmdir(target);
        return FT_ERR_IO;
    }
    char *paths = mogo_alloc(TREE_PATH_MAX * 2);
    if (!paths) {
        closedir(dir);
        (void)rmdir(target);
        return FT_ERR_NO_MEM;
    }
    char *from = paths, *to = paths + TREE_PATH_MAX;
    file_tree_err_t err = FT_OK;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno) err = FT_ERR_IO;
            break;
        }
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        if (!child_path(source, entry->d_name, from) || !child_path(target, entry->d_name, to)) {
            err = FT_ERR_SIZE;
            break;
        }
        err = copy_at(from, to, depth + 1);
        if (err != FT_OK) break;
    }
    mogo_free(paths);
    if (closedir(dir)) err = FT_ERR_IO;
    if (err != FT_OK) (void)delete_at(target, depth, NULL, NULL);
    return err;
}

static file_tree_err_t target_available(const char *source, const char *target) {
    if (tts_private_path(source) || tts_private_path(target) || !source || !target || !*source || !*target ||
        strlen(source) >= TREE_PATH_MAX || strlen(target) >= TREE_PATH_MAX ||
        !strcmp(source, target) || file_tree_same_or_below(target, source))
        return FT_ERR_ARG;
    struct stat st;
    errno = 0;
    if (!stat(target, &st)) return FT_ERR_EXISTS;
    if (!not_found_errno()) return FT_ERR_IO;
    char parent[TREE_PATH_MAX];
    strcpy(parent, target);
    char *slash = strrchr(parent, '/');
    if (!slash || slash == parent) return FT_ERR_ARG;
    *slash = 0;
    if (stat(parent, &st) || !S_ISDIR(st.st_mode)) return FT_ERR_NOT_FOUND;
    return FT_OK;
}

file_tree_err_t file_tree_copy(const char *source, const char *target, uint64_t free_bytes) {
    file_tree_err_t err = target_available(source, target);
    if (err != FT_OK) return err;
    file_tree_info_t info;
    err = file_tree_inspect(source, &info);
    if (err != FT_OK) return err;
    if (info.bytes > free_bytes) return FT_ERR_SIZE;
    return copy_at(source, target, 0);
}

file_tree_err_t file_tree_move(const char *source, const char *target) {
    file_tree_err_t err = target_available(source, target);
    if (err != FT_OK) return err;
    struct stat st;
    if (stat(source, &st)) return FT_ERR_NOT_FOUND;
    if (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) return FT_ERR_UNSUPPORTED;
    return rename(source, target) ? FT_ERR_IO : FT_OK;
}
