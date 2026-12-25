// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "services/reading_sync.h"
#include "mbedtls/ssl.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"

typedef struct {
    mbedtls_ssl_config conf;
    mbedtls_ssl_context ssl;
    mbedtls_ctr_drbg_context rng;
    mbedtls_entropy_context entropy;
} sync_tls_t;

bool sync_tls_init(sync_tls_t *s,bool host);
bool sync_tls_code(sync_tls_t *s,char code[SYNC_DIGITS+1]);
bool sync_tls_pair(sync_tls_t *s,const char *code,void *ctx,
                   mbedtls_ssl_send_t *send_fn,mbedtls_ssl_recv_t *recv_fn);
bool sync_tls_io(sync_tls_t *s,void *data,size_t n,bool sending);
void sync_tls_release(sync_tls_t *s);
