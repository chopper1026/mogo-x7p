#pragma once
#include <stdbool.h>
#include <string.h>
#include <strings.h>
static inline bool tts_reserved_name(const char *name) {
    return !strcasecmp(name,"mimo.key") || !strcasecmp(name,"mimo.key.tmp") ||
        !strcasecmp(name,"mimo.key.bak") ||
        (!strncasecmp(name,"mim",3) && strchr(name,'~') &&
         strchr(name,'.'));
}
static inline bool tts_private_path(const char *path) {
    return path && !strncasecmp(path,"/sdcard/",8) && tts_reserved_name(path+8);
}
