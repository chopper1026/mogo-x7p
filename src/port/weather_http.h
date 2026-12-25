// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "services/weather_service.h"
const char *component_host(void);
bool weather_submit(void (*run)(void *),void *arg);
typedef struct { bool active; } component_net_t;
bool component_net_acquire(component_net_t *lease,const unsigned *cancel);
void component_net_release(component_net_t *lease);
bool component_auto_network_ready(void);
weather_status_t weather_get(const char *path,uint8_t *body,size_t limit,size_t *size,int64_t *utc,const unsigned *cancel);
bool weather_digest(const uint8_t *body,size_t size,uint8_t digest[32]);


bool component_signed(void);
typedef enum { ASSET_PRIMARY, ASSET_EDGE } asset_route_t;
typedef struct { int status; bool retry; } asset_result_t;
weather_status_t component_get(asset_route_t route,const char *path,uint8_t *body,size_t limit,
    size_t *size,int64_t *utc,const unsigned *cancel,asset_result_t *result);
bool component_edge_allowed(const char *path);
bool component_edge_get(const char *path,uint8_t *body,size_t limit,size_t *size,
    const unsigned *cancel,int *status);
