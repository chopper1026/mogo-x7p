#ifndef UI_SCALE_H
#define UI_SCALE_H
#include <stdbool.h>
#include <stdint.h>

/* Keep stored IDs stable. The picker walks these values in either direction. */
#define UI_SCALE_VALUES 90,95,100,110,120,130,140,150,160,170,180,190,200
enum { UI_SCALE_STANDARD=2, UI_SCALE_COUNT=13 };

/* Prepare before saving; applying a prepared scale cannot allocate or fail. */
bool ui_scale_prepare(unsigned index);
bool ui_scale_ready(unsigned index);
int ui_scale_prepare_step(unsigned index);
void ui_scale_prepare_cancel(void);
void ui_scale_apply(unsigned index);
unsigned ui_scale_percent_at(unsigned index);

#endif
