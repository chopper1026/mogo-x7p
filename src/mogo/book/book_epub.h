// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "re_zip_archive.h"

typedef struct book_epub book_epub_t;
/* Archive handles always belong to the caller. Only the spine, labels and
 * resolved positions survive between page reads. */
mogo_result_t epub_package(re_zip_archive_t *zip,book_epub_t **out);
/* Extract the same visible text and resolve TOC anchors for an already
 * verified chapter. The caller owns the returned buffer, never the archive. */
mogo_result_t mogo_epub_text(book_epub_t *book,re_zip_archive_t *zip,unsigned chapter,
                            size_t limit,char **bytes,size_t *len);
uint32_t epub_fingerprint(const book_epub_t *b);
bool epub_matches(const book_epub_t *book,re_zip_archive_t *zip);
void epub_release(book_epub_t *book);
const char *epub_entry(const book_epub_t *book,re_zip_archive_t *zip,unsigned chapter);
unsigned epub_spine_count(const book_epub_t *book);
unsigned epub_toc_count(const book_epub_t *book);
const char *epub_title(const book_epub_t *book,unsigned chapter);
const char *epub_label(const book_epub_t *book,unsigned row);
uint8_t epub_level(const book_epub_t *book,unsigned row);
unsigned epub_selected(const book_epub_t *book,unsigned chapter,uint32_t offset);
bool epub_target(const book_epub_t *book,unsigned row,uint32_t *chapter,uint32_t *offset);
void epub_anchor(book_epub_t *book,unsigned chapter,const char *attrs,const char *end,uint32_t offset);
unsigned epub_progress(const book_epub_t *b,unsigned chapter,unsigned local);
unsigned epub_find_percent(const book_epub_t *b,unsigned percent,unsigned *local);
