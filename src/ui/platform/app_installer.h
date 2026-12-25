#pragma once
#include <stdbool.h>
/* The factory board service polls this contract on restart and shutdown.
 * There is no installation worker in static firmware. */
static inline bool app_installer_busy(void) { return false; }
static inline void app_installer_process(void) {}
