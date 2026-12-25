#pragma once
#include "mogo_result.h"
#include "book_index.h"

typedef struct { uint32_t chapter, offset; } mogo_position_t;
typedef struct {
    char *bytes;
    size_t len;
    uint32_t chapters, source_size;
    uint32_t start, end; /* absolute, exclusive end of the active navigation range */
    mogo_index_t *index;
    struct book_epub *epub;
    book_txt_encoding_t encoding;
    bool resident;
} mogo_page_source_t;
/* Opening is bounded. No volume handles survive the call. On error the old
 * source and position remain valid. TXT offsets are encoded file positions. */
mogo_result_t mogo_read_source(mogo_page_source_t *out, const char *path, mogo_position_t *position);
mogo_result_t mogo_read_entry(mogo_page_source_t *out,const char *path,mogo_position_t *pos,unsigned row);
unsigned mogo_toc_count(const mogo_page_source_t *s);
unsigned mogo_toc_selected(const mogo_page_source_t *s,mogo_position_t pos);
const char *mogo_toc_label(const mogo_page_source_t *s,unsigned row);
uint8_t mogo_toc_level(const mogo_page_source_t *s,unsigned row);
void mogo_source_close(mogo_page_source_t *source);

mogo_position_t mogo_chapter_start(const mogo_page_source_t *s,unsigned chapter);
const char *mogo_chapter_title(const mogo_page_source_t *s,unsigned chapter);
unsigned mogo_chapter_progress(const mogo_page_source_t *s,mogo_position_t pos);

/* Percent preview never performs I/O. Only commit reads a TXT boundary. */
bool mogo_seek_percent(const mogo_page_source_t *s,const char *path,unsigned percent,uint32_t *offset);

unsigned mogo_book_progress(const mogo_page_source_t *s,mogo_position_t pos);
unsigned mogo_preview_percent(const mogo_page_source_t *s,unsigned percent);
mogo_result_t mogo_read_percent(mogo_page_source_t *s,const char *path,mogo_position_t *pos,unsigned percent);
