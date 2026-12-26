// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "font_prefetch.h"
#include "font_wire.h"
#include <string.h>

typedef struct {
    epd_font_command_t header;
    crf_codepoint codes[FONT_BATCH];
} font_command_t;

typedef struct {
    crf_glyph glyphs[FONT_BATCH];
    int baseline;
    unsigned received,used;
    uint8_t pixels[64*64*FONT_BATCH];
} font_result_batch_t;

/* Private until FINAL has been acknowledged. Discard the whole batch on error.
 * The remote command uses the same unweighted, unkerned A8 as resolve_with_book.
 * Stroke weight, italics, rotation and antialiasing stay in the local painter. */
static bool font_packet_append(font_result_batch_t *out,const font_command_t *cmd,
                               const uint8_t *data,size_t length) {
    epd_font_output_t h;
    if (length<sizeof h || length>EPD_FONT_PACKET_BYTES) return false;
    memcpy(&h,data,sizeof h);
    if (h.version!=EPD_FONT_VERSION || h.bytes!=length || h.status!=CRF_OK ||
        h.request_id!=cmd->header.request_id || !h.request_id ||
        memcmp(&h.font,&cmd->header.font,sizeof h.font) ||
        memcmp(&h.style,&cmd->header.style,sizeof h.style) ||
        h.total!=cmd->header.count || h.total>FONT_BATCH || h.first!=out->received ||
        h.first>=h.total || !h.completed || h.completed>h.total-h.first ||
        h.flags!=(h.first+h.completed==h.total?EPD_FONT_OUTPUT_FINAL:0)) return false;
    size_t offset=sizeof h+h.completed*sizeof(crf_glyph);
    if (offset>length || h.bitmap_bytes!=length-offset ||
        h.bitmap_bytes>sizeof(out->pixels)-out->used) return false;
    int64_t baseline=(int64_t)h.metrics.line_height-h.metrics.base_line;
    if (baseline < -512 || baseline>512 || (h.first && baseline!=out->baseline)) return false;
    out->baseline=(int)baseline;
    for (unsigned i=0;i<h.completed;i++) {
        crf_glyph *g=&out->glyphs[h.first+i];
        memcpy(g,data+sizeof h+i*sizeof *g,sizeof *g);
        if (g->codepoint!=cmd->codes[h.first+i].codepoint) return false;
        if (g->flags || !g->bitmap_size) { g->bitmap_size=0; continue; }
        if (!g->box_w || g->box_w>128 || !g->box_h || g->box_h>128 ||
            g->stride!=((g->box_w+3u)&~3u) || g->bitmap_size!=g->stride*g->box_h ||
            g->advance_px>512 || g->ofs_x < -512 || g->ofs_x>512 ||
            g->ofs_y < -512 || g->ofs_y>512 || g->bitmap_offset>h.bitmap_bytes ||
            g->bitmap_size>h.bitmap_bytes-g->bitmap_offset) return false;
        g->bitmap_offset+=out->used;
    }
    memcpy(out->pixels+out->used,data+offset,h.bitmap_bytes);
    out->used+=h.bitmap_bytes;
    out->received+=h.completed;
    return true;
}
