// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "ui_keyboard.h"
#include "services/highlights.h"

enum { NOTE_TOP=688 };
typedef enum { AN_NONE, AN_NEW, AN_SAVED, AN_EXISTING, AN_ADJUST, AN_EDITOR } an_mode_t;
typedef enum { AN_DISMISS, AN_ADD, AN_LOOKUP, AN_NOTE, AN_REDO, AN_DELETE, AN_SAVE } an_action_t;
typedef struct {
    an_mode_t mode;
    unsigned current;
    size_t preview_start,preview_end;
    an_action_t commands[4];
    mogo_rect_t buttons[4];
    int count;
    bool repeated;
    ui_text_edit_t edit;
    char draft[HL_NOTE+1];
    unsigned lines[HL_NOTE+2],first,rows;
} annotation_ui_t;
void an_reset(annotation_ui_t *a,reader_selection_t *s);
bool an_select(annotation_ui_t *a,reader_selection_t *s,const mogo_page_map_t *m,
               const highlights_t *h,unsigned current,unsigned generation);
void an_draw(painter_t p,annotation_ui_t *a,const reader_selection_t *s,const mogo_page_map_t *m,
             const highlights_t *h,unsigned chapter,bool dark,bool english,bool guides);
mogo_rect_t an_next_span(const mogo_page_map_t *m,size_t *at,size_t end,bool vertical);
void an_draw_marks(painter_t p,const annotation_ui_t *a,const mogo_page_map_t *m,
                   const highlights_t *h,unsigned chapter,bool dark,bool guides,bool vertical);
mogo_rect_t an_draw_range(painter_t p,const reader_selection_t *s,const mogo_page_map_t *m,
                          bool dark,bool vertical,mogo_rect_t clip);
void an_draw_menu(painter_t p,annotation_ui_t *a,const reader_selection_t *s,const mogo_page_map_t *m,
                  const highlights_t *h,mogo_rect_t bounds,bool english);
void an_draw_selection(painter_t p,annotation_ui_t *a,const reader_selection_t *s,const mogo_page_map_t *m,
                       const highlights_t *h,bool dark,bool english,bool vertical,mogo_rect_t clip);
an_action_t an_hit(const annotation_ui_t *a,int x,int y);
void an_edit(annotation_ui_t *a,const char *note);
void an_editor_draw(painter_t p,annotation_ui_t *a,const char *quote,bool english);
an_action_t an_editor_tap(annotation_ui_t *a,int x,int y,uint32_t now,mogo_glyph_fn glyph);
