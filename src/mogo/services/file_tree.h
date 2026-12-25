// SPDX-License-Identifier: GPL-3.0-only
/* Bounded TF-card file and folder operations shared by the file manager and shelf categories. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    FT_OK = 0,
    FT_ERR_ARG,
    FT_ERR_NOT_FOUND,
    FT_ERR_EXISTS,
    FT_ERR_SIZE,
    FT_ERR_NO_MEM,
    FT_ERR_UNSUPPORTED,
    FT_ERR_IO,
} file_tree_err_t;

typedef struct {
    unsigned nodes;
    uint64_t bytes;
} file_tree_info_t;

typedef void (*file_tree_deleted_cb_t)(const char *path, bool directory, void *ctx);

bool file_tree_same_or_below(const char *path, const char *directory);
const char *file_tree_path_suffix(const char *path, const char *prefix);
bool file_tree_is_book_path(const char *path);
bool file_tree_category_name_valid(const char *name);
bool file_tree_trim_name(const char *input, char *out, size_t cap);
file_tree_err_t file_tree_inspect(const char *path, file_tree_info_t *info);
file_tree_err_t file_tree_copy(const char *source, const char *target, uint64_t free_bytes);
file_tree_err_t file_tree_move(const char *source, const char *target);
file_tree_err_t file_tree_delete(const char *path, file_tree_deleted_cb_t callback, void *ctx);
