// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <stdbool.h>

/* Scope the black/white transition override to one synchronous draw_rect.
 * Only calibrated GL16_FAST uses it. Full and recovery scans take priority. */
void epd_reader_night_stage(bool enabled);
