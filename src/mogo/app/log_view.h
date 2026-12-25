// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "display/canvas.h"
#include "services/device_log.h"
#include "services/log_send.h"
typedef enum { LOG_NONE,LOG_TOGGLE,LOG_CLEAR,LOG_SEND,LOG_ACCEPT,LOG_CLOSE } log_action_t;
log_action_t log_view_hit(int x,int y);
void log_view_draw(mogo_canvas_t *canvas,const device_log_status_t *status,bool confirm,bool english,
                   bool available,const log_send_view_t *upload);
bool log_confirm_current(log_send_view_t *view,const device_log_status_t *current);
log_action_t log_send_hit(log_send_phase_t phase,int x,int y);
