#pragma once
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

enum { MOGO_WIDTH=684, MOGO_HEIGHT=1216, MOGO_PIXELS=MOGO_WIDTH*MOGO_HEIGHT };
typedef struct { int x,y,w,h; } mogo_rect_t;
typedef struct {
    uint8_t *bits;
    unsigned rotation;
    mogo_rect_t dirty; /* Physical portrait space, exclusive end. */
    bool track_writes; /* Scratch layers must also count paper-on-paper writes. */
} mogo_canvas_t;

bool mogo_canvas_init(mogo_canvas_t *canvas, uint8_t *pixels, size_t capacity);
bool mogo_touch_map(unsigned rotation, int *x, int *y);
void mogo_pixel(mogo_canvas_t *c, int x, int y, uint8_t gray);
void mogo_invert(mogo_canvas_t *c, mogo_rect_t r);
void mogo_fill(mogo_canvas_t *c, mogo_rect_t r, uint8_t gray);
bool mogo_present(mogo_canvas_t *c, uint8_t *l8, size_t stride, size_t capacity, mogo_rect_t *area);

/* Pack a row-major GRAY4 window for the X7pro LCD. Only the caller can
 * acknowledge damage, after the driver confirms a completed frame. */
bool mogo_pack_gray4(const mogo_canvas_t *, uint8_t *, size_t, mogo_rect_t *);

/* previous must be a confirmed physical GRAY4 frame of the same dimensions. */
void mogo_changed_area(mogo_canvas_t *canvas,const uint8_t *previous);

uint8_t mogo_gray(const mogo_canvas_t *c,int x,int y);
