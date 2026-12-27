// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

enum { COVER_BYTES_LIMIT=3*1024*1024, COVER_W=164, COVER_H=214 };
/* Header-only probe for supported static WebP. */
bool cover_webp_dimensions(const uint8_t *data,size_t size,uint16_t *w,uint16_t *h);
/* Center crop and sample into an L8 thumbnail. Discard output on failure. */
bool cover_thumbnail(const uint8_t *data,size_t size,uint8_t *out,unsigned width,unsigned height);

/* Preserve the entire image within portrait bounds. Caller owns gray. */
typedef struct { uint8_t *gray; unsigned width,height; } cover_image_t;
/* Borrow the verified PNG bytes through discard. A step returns -1 on
 * failure, 0 while pending, or 1 and transfers the complete L8 image. */
typedef struct cover_png cover_png_t;
cover_png_t *cover_png_begin(const uint8_t *data,size_t size);
int cover_png_step(cover_png_t *d,cover_image_t *empty);
void cover_png_discard(cover_png_t *d);
/* Read exactly length bytes. A null destination skips bytes in the stream. */
typedef bool (*cover_read_fn)(void *source,uint8_t *dst,size_t length);
typedef bool (*cover_cancel_fn)(void *ctx);
enum { PHOTO_BYTES_LIMIT=50*1024*1024 };
bool cover_stream(cover_read_fn read,void *source,size_t size,cover_image_t *empty);
/* Fast preview, with aggressive JPEG scaling and point sampling for PNG.
 * Crop fills the exact target from the center. Otherwise fit within the bounds. */
bool cover_stream_fast(cover_read_fn read,void *source,size_t size,
                       unsigned max_w,unsigned max_h,bool crop,
                       cover_cancel_fn cancel,void *cancel_ctx,
                       cover_image_t *empty);
/* Decode PNG/JPEG with alpha channel (native PNG alpha or flat-border keyed alpha for opaque/JPEG). */
bool cover_stream_alpha(cover_read_fn read,void *source,size_t size,
                        uint8_t **out_gray,uint8_t **out_alpha,unsigned *out_w,unsigned *out_h);
bool cover_stream_alpha_fast(cover_read_fn read,void *source,size_t size,
                             unsigned max_w,unsigned max_h,
                             cover_cancel_fn cancel,void *cancel_ctx,
                             uint8_t **out_gray,uint8_t **out_alpha,unsigned *out_w,unsigned *out_h);
bool cover_portrait(const uint8_t *data,size_t size,cover_image_t *empty);
/* Cancellable opaque VP8 only. Other formats keep their foreground decoder. */
bool cover_idle_webp(const uint8_t *data,size_t size,cover_image_t *empty,
                     bool (*cancel)(void *),void *ctx);
