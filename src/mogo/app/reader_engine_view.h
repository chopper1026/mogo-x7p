// SPDX-FileCopyrightText: 2026 chopper1026
// SPDX-License-Identifier: GPL-3.0-only
// 中文：将 reader_engine（DOM/CSS/横竖排/插图/脚注/内链/题头）接入 X7pro 原生画布与书源。
// English: Bridge reader_engine (DOM/CSS/horizontal+vertical/art/footnotes/links/headings) to X7pro canvas and book sources.
#pragma once
#include "reader.h"
#include "../edge_trace.h"
#include "services/reader_presets.h"
#include "reader_engine/re_chapter.h"
#include "reader_engine/re_zip.h"
#include "reader_engine/re_img_cache.h"
#include "reader_engine/re_nav_stack.h"
#include "reader_engine/re_footnote.h"
#include "reader_engine/re_position_map.h"

typedef struct {
    uint32_t utf8_off;
    uint32_t raw_off;
    uint8_t utf8_step;
    uint8_t raw_step;
} reader_txt_run_t;

enum { RE_VIEW_NOTE_PAGES = 8 };

typedef bool (*reader_engine_decode_fn)(const uint8_t *data, size_t size,
                                        uint8_t **gray, unsigned *width, unsigned *height);

typedef enum {
    RE_ENGINE_LINK_NONE = 0,
    RE_ENGINE_LINK_NOTE_OPENED,
    RE_ENGINE_LINK_JUMPED,
    RE_ENGINE_LINK_EXTERNAL,
} reader_engine_link_t;

typedef enum {
    RE_NOTE_ACT_DISMISS = 0,
    RE_NOTE_ACT_PREV,
    RE_NOTE_ACT_NEXT,
    RE_NOTE_ACT_JUMP,
    RE_NOTE_ACT_NONE,
} reader_note_action_t;

typedef enum { ART_CLEAR, ART_WAIT, ART_FULL, ART_FAILED } reader_art_block_t;

/* Both directions retain their own sealed chapter and suspended work.
 * Only the selected edge is advanced. The book and image LRU are shared. */
typedef struct {
    re_chapter_t chapter;
    struct reader_boundary *boundary;
    struct pending_art *art;
    uint32_t index, attempt_page;
    size_t art_retry_free;
    reader_art_block_t art_block;
    bool tried, art_done, returning;
} reader_edge_t;

typedef struct {
    re_chapter_t chapter;
    reader_edge_t edge, other;
    struct pending_art *adjacent_art;
    uint32_t art_target;
    bool art_checked, seek_pair;
    struct re_zip_archive *warm_zip; /* validated index, never a live file */
#ifdef MOGO_TURN_TRACE
    edge_probe_t probe;
#endif
    struct reader_preview *preview, *recent[2], *lookahead;
    re_chapter_view_t materialized, ahead, behind, lookahead_view;
    uint32_t ahead_index, behind_index, lookahead_index;
    bool lookahead_skip;
    re_img_cache_t images;
    re_nav_stack_t nav_stack;
    reader_engine_decode_fn decode;
    char book_path[512];
    char chapter_entry[RE_ZIP_PATH_CAP];
    uint32_t chapter_index;
    uint32_t chapter_count;
    uint32_t page_index;
    uint32_t page_count;
    uint32_t chapter_start;
    uint32_t chapter_end;
    uint32_t style_sig;
    uint32_t font_gen;
    uint32_t generation;
    uint32_t *page_offsets;
    size_t page_offsets_cap;
    reader_txt_run_t *txt_runs;
    uint32_t txt_run_count;
    uint32_t txt_run_cap;
    re_arena_t pos_map_arena;
    re_position_map_t pos_map;
    bool has_pos_map;
    mogo_body_t body;
    bool valid;
    bool vertical;
    bool is_epub;
    bool is_txt;
    bool is_palm;
    bool book_fonts_loaded;
    bool book_fonts_enabled;
    char book_fonts_path[512];
    /* Half-screen footnote popup state. */
    re_arena_t note_target;
    re_arena_t note_layout;
    const re_page_t *note_pages[RE_VIEW_NOTE_PAGES];
    unsigned note_count;
    unsigned note_page;
    re_xpointer_t note_landing;
    bool note_open;
    bool note_allow_jump;
    bool note_plain;
    mogo_rect_t note_sheet;
    mogo_rect_t note_body;
} reader_engine_t;

void reader_engine_init(reader_engine_t *eng, reader_engine_decode_fn decode);
void reader_engine_reset(reader_engine_t *eng);
void reader_engine_clear_images(reader_engine_t *eng);
/* Same-chapter PNG work. Only the read step needs the verified card lock. */
bool reader_engine_art_pending(reader_engine_t *eng, bool backward);
void reader_engine_read_art(reader_engine_t *eng, const mogo_page_source_t *src,
                            bool (*stop)(void *), void *ctx);
bool reader_engine_art_reading(const reader_engine_t *eng);
/* Step a sealed boundary frame without I/O. A turn can consume a partial frame. */
bool reader_engine_warm_boundary(reader_engine_t *eng, const mogo_type_t *type,
                                 const reader_format_t *fmt, int weight);
/* Sequential EPUB turns only. Caller holds storage lock and verified the source. */
bool reader_engine_cross(reader_engine_t *eng, const char *path, mogo_page_source_t *src,
                         mogo_position_t *pos, const mogo_type_t *type, const reader_format_t *fmt,
                         unsigned font_gen, bool last);
/* Select the requested direction without evicting an immediate return. */
void reader_engine_select_edge(reader_engine_t *eng, uint32_t target);
bool reader_engine_edge_needs_io(const reader_engine_t *eng);
unsigned reader_engine_edge_stage(const reader_engine_t *eng);
/* The owner has verified the source and holds the storage lock.
 * A later call can retry interrupted artwork after the layout is sealed. */
void reader_engine_warm_neighbor(reader_engine_t *eng, const mogo_page_source_t *src,
                                 uint32_t target, const mogo_type_t *type, const reader_format_t *fmt,
                                 bool (*cancel)(void *), void *ctx);
void reader_engine_note_close(reader_engine_t *eng);

/* Compute the style signature for change/reflow detection. */
uint32_t reader_engine_style_sig(const mogo_type_t *type, const reader_format_t *fmt,
                                 unsigned font_gen);

/* Load or reflow the chapter containing pos. Caller holds storage_lock(). */
bool reader_engine_load(reader_engine_t *eng, const char *path, const mogo_page_source_t *src,
                        mogo_position_t *pos, const mogo_type_t *type, const reader_format_t *fmt,
                        unsigned font_gen, bool last_page);

/* Reflow current chapter preserving exact structural position. Caller holds storage_lock(). */
bool reader_engine_reflow(reader_engine_t *eng, const char *path, const mogo_page_source_t *src,
                          mogo_position_t *pos, const mogo_type_t *type, const reader_format_t *fmt,
                          unsigned font_gen);

/* Extend a verified prefix with frozen image dimensions. No open ZIP or deferred I/O callbacks. */
bool reader_engine_paginate(reader_engine_t *eng,const mogo_type_t *type,const reader_format_t *fmt,
                            uint32_t pages,bool (*stop)(void *),void *ctx);

/* Turn page (+1 or -1) inside the chapter. Returns false if crossing chapter boundary. */
bool reader_engine_step_page(reader_engine_t *eng, const char *path, const mogo_page_source_t *src,
                             int dir, const mogo_type_t *type, const reader_format_t *fmt,
                             mogo_position_t *out_pos);

/* Seek within an already verified EPUB source. Caller holds storage_lock(). */
bool reader_engine_seek_cached(reader_engine_t *eng,const char *path,const mogo_page_source_t *src,
                               mogo_position_t pos,const mogo_type_t *type,const reader_format_t *fmt,unsigned font_gen);

/* Jump to a 0-based page index inside the current chapter. Caller holds storage_lock(). */
bool reader_engine_goto_page(reader_engine_t *eng, const char *path, const mogo_page_source_t *src,
                             uint32_t page, const mogo_type_t *type, const reader_format_t *fmt,
                             mogo_position_t *out_pos);

/* Return start/end source offsets for the current page. */
uint32_t reader_engine_page_start_offset(const reader_engine_t *eng);
uint32_t reader_engine_page_end_offset(const reader_engine_t *eng);
bool reader_engine_has_next(const reader_engine_t *eng);
bool reader_engine_has_prev(const reader_engine_t *eng);
mogo_position_t reader_engine_next_pos(const reader_engine_t *eng, const mogo_page_source_t *src);

/* One speculative text page on the UI thread. Each step replays at most one
 * command. Blit only onto a freshly cleared portrait canvas with a live header. */
void reader_engine_drop_preview(reader_engine_t *eng);
/* Try to keep room for the next boundary without sacrificing UI masks. */
bool reader_engine_reserve_space(reader_engine_t *eng);
void reader_engine_prepare_open(reader_engine_t *eng, const mogo_type_t *type,
                                const reader_format_t *fmt, int weight);
/* Pass zero outside the synchronous scan. Sample after reserving preview pixels. */
bool reader_engine_warm_adjacent(reader_engine_t *eng, const mogo_type_t *type,
                                 const reader_format_t *fmt, int weight, bool backward, size_t before_scan);
/* Idle only, after the immediate page has finished. Never initiate image I/O. */
bool reader_engine_warm_lookahead(reader_engine_t *eng,const mogo_type_t *type,
                                  const reader_format_t *fmt,int weight,bool backward);
/* After a jump, finish the forward page first. Use spare idle time for the other side. */
bool reader_engine_warm_seek_back(reader_engine_t *eng, const mogo_type_t *type,
                                  const reader_format_t *fmt, int weight);
bool reader_engine_use_preview(reader_engine_t *eng, mogo_canvas_t *c, int header_end,
                               const reader_format_t *fmt, int weight, mogo_page_map_t *map);

/* Pure paint of the active page onto mogo_canvas_t; populates map for selection/highlights. */
bool reader_engine_paint(reader_engine_t *eng, mogo_canvas_t *c, const mogo_type_t *type,
                         const reader_format_t *fmt, bool dark, mogo_page_map_t *map);

/* Hit test the current layout without opening a document or following a link. */
uint32_t reader_engine_link_hit(const reader_engine_t *eng, const mogo_type_t *type, int x, int y);

/* Footnotes & internal links. Caller holds storage_lock(). */
reader_engine_link_t reader_engine_tap_link(reader_engine_t *eng, const char *path,
                                            const mogo_page_source_t *src, int x, int y,
                                            const mogo_type_t *type, const reader_format_t *fmt,
                                            mogo_position_t *jump_pos);
void reader_engine_note_paint(const reader_engine_t *eng, mogo_canvas_t *c, bool english);
reader_note_action_t reader_engine_note_hit(const reader_engine_t *eng, int x, int y);
bool reader_engine_note_step(reader_engine_t *eng, int dir);
bool reader_engine_note_jump(reader_engine_t *eng, const char *path, const mogo_page_source_t *src,
                             const mogo_type_t *type, const reader_format_t *fmt,
                             mogo_position_t *out_pos);

/* Floating return-to-origin pill after following an internal link. */
bool reader_engine_has_return(const reader_engine_t *eng);
mogo_rect_t reader_engine_return_rect(const reader_engine_t *eng);
void reader_engine_return_paint(const reader_engine_t *eng, mogo_canvas_t *c, bool english);
bool reader_engine_return_hit(const reader_engine_t *eng, int x, int y);
bool reader_engine_return_back(reader_engine_t *eng, const char *path, const mogo_page_source_t *src,
                               const mogo_type_t *type, const reader_format_t *fmt,
                               mogo_position_t *out_pos);

/* Move both images and edge.art out before resetting the scratch engine.
 * Advance the detached job on the UI thread. Completion clears the slot. */
void reader_engine_discard_art(struct pending_art **slot);
void reader_engine_step_art(struct pending_art **slot, re_img_cache_t *images);
void reader_engine_prime_art(reader_engine_t *scratch, const char *path,
                             const mogo_page_source_t *src, mogo_position_t pos,
                             const mogo_type_t *type, const reader_format_t *fmt,
                             bool (*cancel)(void *), void *ctx);

bool reader_engine_text(reader_engine_t *engine,const mogo_type_t *type,
    const reader_format_t *format,bool ahead,reader_text_t *text);
// Storage lock held. Only the caller's text buffer survives the speculative read.
bool reader_engine_chapter_text(reader_engine_t *engine,const mogo_page_source_t *src,
    const mogo_type_t *type,const reader_format_t *format,reader_text_t *text,
    bool (*cancel)(void *),void *ctx);
