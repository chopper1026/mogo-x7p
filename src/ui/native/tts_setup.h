#pragma once
#include "mogo_native.h"

void tts_setup_start(bool from_book);
void tts_setup_enter(void);
void tts_setup_leave(void);
void tts_setup_back(void);
void tts_setup_paint(mogo_canvas_t *canvas);
bool tts_setup_input(point_t first,point_t last);
bool tts_setup_tick(native_page_t page);
void home_tts_resume_book(uint32_t session);
bool home_tts_power(void);
bool home_tts_locked(void);
bool home_tts_controls(void);
unsigned home_tts_wait(unsigned limit);
