// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "lock_clock.h"

void lock_calendar_draw(mogo_canvas_t *c,lock_face_t face,bool monthly,bool english);
void lock_calendar_off_hint(mogo_canvas_t *c,bool english);
