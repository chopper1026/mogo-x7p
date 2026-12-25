#pragma once
#include "platform/epd_memory_manager.h"
/* Compatibility queries required by the factory power and refresh drivers. */
static inline bool app_modules_retiring(void) { return false; }
epd_memory_owner_t app_module_owner_acquire(const char *id);
