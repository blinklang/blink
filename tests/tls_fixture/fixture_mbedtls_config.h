/* Test-only Mbed TLS config for the local TLS test server. It is the shipped client config plus
 * the server side. The shipped build never sees this file. */
#ifndef FIXTURE_MBEDTLS_CONFIG_H
#define FIXTURE_MBEDTLS_CONFIG_H

#include "blink_mbedtls_config.h"

/* The server handshake code (ssl_tls12_server.c, ssl_tls13_server.c). */
#define MBEDTLS_SSL_SRV_C

#endif /* FIXTURE_MBEDTLS_CONFIG_H */
