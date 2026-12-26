// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "book/book_shelf_model.h"
#include "file_tree.h"
#include "reading_state.h"

enum { SHELF_FAVORITE=1, SHELF_HIDDEN=2 };
typedef enum {
    SH_PLAN_MOVE = 0,
    SH_PLAN_REMOVE = 1,
    SH_PLAN_CONFLICT = 2,
} shelf_plan_action_t;
typedef struct {
    shelf_plan_action_t action;
    char from[STORAGE_PATH_MAX];
    char to[STORAGE_PATH_MAX];
    file_tree_err_t error;
} shelf_plan_item_t;
typedef struct {
    shelf_plan_item_t *items;
    unsigned count, capacity, moves, completed;
    file_tree_err_t error;
} shelf_plan_t;

typedef struct {
    uint32_t id;
    uint8_t *pixels; /* Packed rows, even x in the high nibble (also on disk). */
    uint32_t source_revision;
    bool ready,embedded,cached,verified;
} shelf_cover_t;
typedef struct {
    shelf_cover_t covers[9];
    bool art_pending;
    book_shelf_entry_t *items;
    char **folders;
    int count,folder_count;
    unsigned capacity;
    const char *root,*file;
    uint32_t session,revision,volume_revision;
    void *snapshot;
    bool incomplete,damaged;
} shelf_store_t;

typedef void (*shelf_path_cb_t)(const char *old_path,const char *new_path,void *ctx);

/* Borrow the literal paths until release. No open directory survives a scan.
 * Caller serializes card access with the factory storage lock. */
void shelf_store_scan(shelf_store_t *s,const char *root,const char *file,
                      const reading_recent_t recent[READING_RECENT]);
/* Read-only cover candidates. Always release the snapshot, including on
 * cancellation. It is never a replacement for the foreground catalog. */
void shelf_store_probe(shelf_store_t *s,const char *root,const char *file,
                       const reading_recent_t recent[READING_RECENT],bool (*stop)(void *),void *ctx);
void shelf_store_release(shelf_store_t *s);
bool shelf_store_change(shelf_store_t *s,unsigned flag,bool value);
/* Relocate or purge entries in shelf.bin matching old_prefix (exact file or folder prefix). */
bool shelf_store_relocate_index(const char *file,const char *root,uint32_t session,
                                const char *old_prefix,const char *new_prefix);
/* Category folder management (caller holds storage_lock()). */
bool shelf_store_reorder_folder(shelf_store_t *s,const char *name,int delta);
file_tree_err_t shelf_store_create_category(shelf_store_t *s,const char *name);
file_tree_err_t shelf_store_rename_category(shelf_store_t *s,const char *old_name,const char *new_name,
                                            shelf_path_cb_t on_move,void *ctx);
file_tree_err_t shelf_store_move_selected(shelf_store_t *s,const char *dest_dir,const char *only_under,
                                          unsigned *moved,shelf_path_cb_t on_move,void *ctx);
file_tree_err_t shelf_store_delete_selected(shelf_store_t *s,unsigned *deleted,
                                            shelf_path_cb_t on_delete,void *ctx);
static inline void shelf_plan_clear(shelf_plan_t *plan) {
    if (!plan) return;
    extern void mogo_free(void *);
    mogo_free(plan->items);
    plan->items=NULL; plan->count=plan->capacity=plan->moves=plan->completed=0; plan->error=FT_OK;
}
void shelf_plan_delete_category(const shelf_store_t *s,const char *folder_name,shelf_plan_t *plan);
file_tree_err_t shelf_plan_execute(shelf_store_t *s,shelf_plan_t *plan,
                                   shelf_path_cb_t on_move,void *ctx);
/* The caller owns the packed slot and supplies a matching card snapshot. */
void shelf_load_art(shelf_store_t *store,book_shelf_entry_t *item,shelf_cover_t *slot);
/* Fast cover+author restore from the per-book TF cache; caller holds storage_lock().
 * Pass a null item for image-only consumers. */
bool shelf_load_cached_art(const char *card,const reading_owner_t *owner,uint32_t revision,
                           book_shelf_entry_t *item,shelf_cover_t *slot);
