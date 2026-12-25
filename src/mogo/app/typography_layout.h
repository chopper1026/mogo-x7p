// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "typography.h"
static inline bool inside(mogo_rect_t r,int x,int y) {
    return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}
static inline int top(unsigned line) { return !line?970:line==3?634:450; }
static inline mogo_rect_t line_card(unsigned line,int option) {
    return (mogo_rect_t){36+option*156,top(line)+110,144,110};
}
static inline mogo_rect_t level_card(int row,int level) {
    return (mogo_rect_t){204+level*90,690+row*92,84,88};
}
static const mogo_rect_t moves[]={{204,1106,136,80},{350,1106,152,80},{512,1106,136,80}};
static inline book_guide_field_t field(unsigned line,int row) {
    if (line==3 || !row) return BOOK_GUIDE_INK;
    if (line==2) return row==1?BOOK_GUIDE_DOT_SIZE:BOOK_GUIDE_DOT_DENSITY;
    return row==1?BOOK_GUIDE_DASH_LENGTH:BOOK_GUIDE_DASH_DENSITY;
}
static inline mogo_rect_t slot_card(int i) { return (mogo_rect_t){36,486+136*i,612,122}; }
static inline mogo_rect_t more(int i) { return (mogo_rect_t){574,510+136*i,58,74}; }
static inline mogo_rect_t action(int i) { return (mogo_rect_t){104,626+86*i,476,74}; }
static inline mogo_rect_t confirm(bool yes) { return (mogo_rect_t){yes?356:92,814,236,66}; }

