// SPDX-License-Identifier: GPL-3.0-only
#include "reading_tls.h"
#include "mbedtls/platform_util.h"
#include <string.h>

bool reading_sync_allowed(uint32_t address,uint32_t mask,uint32_t peer) {
    uint32_t hosts=~mask;
    return mask && hosts>=3 && !(hosts&(hosts+1)) && (address&mask)==(peer&mask) &&
           address!=peer && (peer&hosts)!=0 && (peer&hosts)!=hosts &&
           (peer>>24)!=0 && (peer>>24)!=127 && (peer>>24)<224;
}

bool sync_tls_init(sync_tls_t *s,bool host) {
    static const unsigned char personal[]="mogo-x7p-reading-v1";
    static const int suites[]={MBEDTLS_TLS_ECDHE_PSK_WITH_AES_128_CBC_SHA256,0};
    static const mbedtls_ecp_group_id curves[]={MBEDTLS_ECP_DP_SECP256R1,MBEDTLS_ECP_DP_NONE};
    mbedtls_ssl_init(&s->ssl);
    mbedtls_ssl_config_init(&s->conf);
    mbedtls_ctr_drbg_init(&s->rng);
    mbedtls_entropy_init(&s->entropy);
    if (mbedtls_ctr_drbg_seed(&s->rng,mbedtls_entropy_func,&s->entropy,personal,sizeof personal-1) ||
        mbedtls_ssl_config_defaults(&s->conf,host?MBEDTLS_SSL_IS_SERVER:MBEDTLS_SSL_IS_CLIENT,
                                    MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT)) return false;
    mbedtls_ssl_conf_rng(&s->conf,mbedtls_ctr_drbg_random,&s->rng);
    mbedtls_ssl_conf_min_version(&s->conf,MBEDTLS_SSL_MAJOR_VERSION_3,MBEDTLS_SSL_MINOR_VERSION_3);
    mbedtls_ssl_conf_max_version(&s->conf,MBEDTLS_SSL_MAJOR_VERSION_3,MBEDTLS_SSL_MINOR_VERSION_3);
    mbedtls_ssl_conf_ciphersuites(&s->conf,suites);
    mbedtls_ssl_conf_curves(&s->conf,curves);
    mbedtls_ssl_conf_encrypt_then_mac(&s->conf,MBEDTLS_SSL_ETM_ENABLED);
    mbedtls_ssl_conf_extended_master_secret(&s->conf,MBEDTLS_SSL_EXTENDED_MS_ENABLED);
    return true;
}
bool sync_tls_code(sync_tls_t *s,char code[SYNC_DIGITS+1]) {
    unsigned i=0;
    while (i<SYNC_DIGITS) {
        unsigned char v;
        if (mbedtls_ctr_drbg_random(&s->rng,&v,1)) return false;
        if (v<250) code[i++]=(char)('0'+v%10);
    }
    code[i]=0;
    return true;
}

/* The creator displays the one-session secret locally. There is exactly one
 * handshake per session, no TLS tickets, connection reuse or stored peers. */
bool sync_tls_pair(sync_tls_t *s,const char *code,void *ctx,
                   mbedtls_ssl_send_t *send_fn,mbedtls_ssl_recv_t *recv_fn) {
    static const unsigned char identity[]="X7P/reading/1";
    if (strlen(code)!=SYNC_DIGITS || strspn(code,"0123456789")!=SYNC_DIGITS ||
        mbedtls_ssl_conf_psk(&s->conf,(const unsigned char *)code,SYNC_DIGITS,identity,sizeof identity-1) ||
        mbedtls_ssl_setup(&s->ssl,&s->conf)) return false;
    mbedtls_ssl_set_bio(&s->ssl,ctx,send_fn,recv_fn,NULL);
    int rc;
    do { rc=mbedtls_ssl_handshake(&s->ssl); }
    while (rc==MBEDTLS_ERR_SSL_WANT_READ || rc==MBEDTLS_ERR_SSL_WANT_WRITE);
    return !rc && s->ssl.session && s->ssl.session->encrypt_then_mac;
}
bool sync_tls_io(sync_tls_t *s,void *data,size_t n,bool sending) {
    unsigned char *p=data;
    while (n) {
        int r=sending?mbedtls_ssl_write(&s->ssl,p,n):mbedtls_ssl_read(&s->ssl,p,n);
        if (r==MBEDTLS_ERR_SSL_WANT_READ || r==MBEDTLS_ERR_SSL_WANT_WRITE) continue;
        if (r<=0 || (size_t)r>n) return false;
        p+=r;
        n-=(size_t)r;
    }
    return true;
}
void sync_tls_release(sync_tls_t *s) {
    mbedtls_ssl_free(&s->ssl);
    mbedtls_ssl_config_free(&s->conf);
    mbedtls_ctr_drbg_free(&s->rng);
    mbedtls_entropy_free(&s->entropy);
    mbedtls_platform_zeroize(s,sizeof *s);
}
