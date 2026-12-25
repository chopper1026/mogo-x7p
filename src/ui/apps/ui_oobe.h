/* SPDX-License-Identifier: Apache-2.0 */
#ifndef UI_OOBE_H
#define UI_OOBE_H

#include "lvgl.h"
#include <stdbool.h>

void ui_oobe_create(lv_obj_t *screen);
bool ui_oobe_action(int *target);

#endif
