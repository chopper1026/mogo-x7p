// SPDX-License-Identifier: GPL-3.0-only
#include "services/theme_bg_release.h"
#include "mbedtls/ecdsa.h"
#include "component_origin.h"
#ifndef MOGO_HOST
const char *theme_public_key(void) { return COMPONENT_KEY; }
#endif

bool theme_signature(const uint8_t point[65],const uint8_t sig[64],const uint8_t digest[32]) {
    mbedtls_ecp_group group;
    mbedtls_ecp_point key;
    mbedtls_mpi r,s;
    mbedtls_ecp_group_init(&group);
    mbedtls_ecp_point_init(&key);
    mbedtls_mpi_init(&r);
    mbedtls_mpi_init(&s);
    bool ok=!mbedtls_ecp_group_load(&group,MBEDTLS_ECP_DP_SECP256R1) &&
            !mbedtls_ecp_point_read_binary(&group,&key,point,65) &&
            !mbedtls_ecp_check_pubkey(&group,&key) &&
            !mbedtls_mpi_read_binary(&r,sig,32) && !mbedtls_mpi_read_binary(&s,sig+32,32) &&
            !mbedtls_ecdsa_verify(&group,digest,32,&key,&r,&s);
    mbedtls_mpi_free(&s);
    mbedtls_mpi_free(&r);
    mbedtls_ecp_point_free(&key);
    mbedtls_ecp_group_free(&group);
    return ok;
}
