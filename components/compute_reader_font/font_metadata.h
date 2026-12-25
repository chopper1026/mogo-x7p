#ifndef EPD_READER_FONT_METADATA_H
#define EPD_READER_FONT_METADATA_H
#include "compute_reader_font.h"

/* Internal read hint from the already validated SFNT directory. This is safe
 * during the engine's provider callback and does not perform I/O. */
int crf_read_is_metadata(const crf_context *context, uint32_t offset, size_t length);

typedef struct { uint32_t offset, length; } crf_range;
#ifndef CORE_ACPU
/* Offsets into the same immutable source used by an open context. */
typedef struct {
    crf_range loca, hmtx, cmap, glyf;
    uint32_t glyphs, entry_bytes;
} crf_font_tables;
int crf_get_tables(const crf_context *context, crf_font_tables *out);

#endif

/* Optional fast path for pre-indexed glyf bounding boxes (<= 8 bytes).
 * Returns nonzero if [offset, offset + length) was satisfied without block I/O. */
typedef int (*crf_read_box_fn)(void *user, uint32_t offset, void *dst, size_t length);
void crf_set_box_reader(crf_context *context, crf_read_box_fn fn, void *user);
#endif
