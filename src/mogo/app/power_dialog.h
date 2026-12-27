/* SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-License-Identifier: Apache-2.0
 * Adapted from E4P main/ui/ui_power_dialog.h for X7pro. */
#pragma once
#include "display/canvas.h"

typedef enum { POWER_NONE, POWER_CANCEL, POWER_SHUTDOWN, POWER_RESTART } power_action_t;
typedef enum { POWER_IDLE_VIEW, POWER_PRESSED_VIEW, POWER_BUSY_VIEW } power_button_view_t;
typedef struct {
    power_action_t target;
    int x,y;
} power_dialog_t;

mogo_rect_t power_button_rect(power_action_t action);
void power_dialog_press(power_dialog_t *dialog,int x,int y);
power_action_t power_dialog_move(power_dialog_t *dialog,int x,int y,bool release);
void power_dialog_draw(mogo_canvas_t *c,bool english);
void power_button_draw(mogo_canvas_t *c,power_action_t action,power_button_view_t state,bool english);
