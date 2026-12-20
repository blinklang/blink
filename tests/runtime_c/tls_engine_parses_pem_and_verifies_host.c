/* The TLS engine links into a C program through bootstrap/runtime_tls.h: it parses a PEM
 * certificate, checks a chain against a trust anchor and a host name, starts up the client
 * defaults, and takes its random bytes from the OS hook. The certificate is self-signed, with
 * subject "CN=blink.test, O=Blink Test" and the name blink.test in its subject alternative names. */
#include "runtime.h"
#include <stdio.h>
#include <string.h>

static const char CERT[] =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIBoDCCAUegAwIBAgIUas6LYHdYEXRV4FSKLenw4ijO7SwwCgYIKoZIzj0EAwIw\n"
    "KjETMBEGA1UEAwwKYmxpbmsudGVzdDETMBEGA1UECgwKQmxpbmsgVGVzdDAgFw0y\n"
    "NjEyMjAwNTMyMTVaGA8yMTI2MTEyNjA1MzIxNVowKjETMBEGA1UEAwwKYmxpbmsu\n"
    "dGVzdDETMBEGA1UECgwKQmxpbmsgVGVzdDBZMBMGByqGSM49AgEGCCqGSM49AwEH\n"
    "A0IABLryXxEKnHkTaDedjF9A8E8/AJ39/s8LeDJomSr/dNuPFNtYjk0embw1AxfW\n"
    "WkXzi8l8wmh97tPmpK9aVcnWOvajSTBHMB0GA1UdDgQWBBTHTaXoWFprVcKGTStc\n"
    "Io9NCtDPHjAPBgNVHRMBAf8EBTADAQH/MBUGA1UdEQQOMAyCCmJsaW5rLnRlc3Qw\n"
    "CgYIKoZIzj0EAwIDRwAwRAIgM8pc5Nhj5eOd7s19r2TJIB9/7frD+0a7p4yK7AZt\n"
    "ghMCIErLhwP4sBT467aV3lRuqYsNYAG183B5jK3SqCXJKeII\n"
    "-----END CERTIFICATE-----\n";

/* A root signed with SHA-1, as older roots in system bundles are. The engine must still parse it
 * as a trust anchor. LEAF_SHA256 is signed by it with SHA-256; LEAF_SHA1 with SHA-1. */
static const char ROOT_SHA1[] =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIDOjCCAiKgAwIBAgIUa9c6o28FkrXp2YVXHB2k5BXWliowDQYJKoZIhvcNAQEF\n"
    "BQAwNDEdMBsGA1UEAwwUQmxpbmsgVGVzdCBTSEExIFJvb3QxEzARBgNVBAoMCkJs\n"
    "aW5rIFRlc3QwIBcNMjYxMjIwMDYwNzQ4WhgPMjEyNjExMjYwNjA3NDhaMDQxHTAb\n"
    "BgNVBAMMFEJsaW5rIFRlc3QgU0hBMSBSb290MRMwEQYDVQQKDApCbGluayBUZXN0\n"
    "MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEAonTU+yrOpawXN8gvKJH5\n"
    "bhTZfV/wPgUP7NPJdGLx/k1JYtEBqP8cKPZ6HDft3UobkXem8OX7OSIMIDaugUPh\n"
    "J9oytNPixte8plNKN30qOSZsJjZGx/aDew2f68uDjUOJdp0P57VcHrtQc0dUQaEr\n"
    "0fbUjLktX/WHwGw8NZRfGvZVm0528LoMIBtFIP82FvWBPB8YNrWFs66cN+kXLj2I\n"
    "RC+IwNfnflY+pXuvyahXy84tjMutb0bxQN60NE/ds+A+HfpYbz0SF1IsHpQFFZF3\n"
    "L3H9J9W/KECbR/an1h9eG8DrgnZ72iC9qoKujCmdaMB+v6Zj2gUB5HxWqtElpN4I\n"
    "NwIDAQABo0IwQDAdBgNVHQ4EFgQUj8qGJ9g3bF2vTdoh/E3Rh0tUfuowDwYDVR0T\n"
    "AQH/BAUwAwEB/zAOBgNVHQ8BAf8EBAMCAQYwDQYJKoZIhvcNAQEFBQADggEBAF53\n"
    "BbECCPx4EtEmFjPPjNZV0LkOObRYJ6RoR8iPTQIOE8448uUWiKtcyrg61CCR6P7l\n"
    "2dn8VqYuxbgpGVf1hymDX8zAv6hexMsTtKCPE30R3/Ghq065T+AHkeJBY+5ieWTU\n"
    "FqAZwtUu0JqfTtQmwlN+5VJrGomUWkL47PLYmqDcQSxyajT/JyaHurbnNG+sA1wg\n"
    "+jkOYjnzHxQjrmbYRwrhhJLWEds9+DUgmI8gPWDLLLH4CQr6lakQqYqYvjvUtJ5W\n"
    "wxwGUFHxcNuFDNHfipx6ykYH6YZcfJBpVwhl1m/GmMcZIRpHyA8BnuyzzIjRsHgX\n"
    "I9sSQCqDbMBDtoxIppE=\n"
    "-----END CERTIFICATE-----\n";

static const char LEAF_SHA256[] =
    "-----BEGIN CERTIFICATE-----\n"
    "MIICMjCCARqgAwIBAgIUMuzHGP8yp8O9q7g+tO+j0G1uHrAwDQYJKoZIhvcNAQEL\n"
    "BQAwNDEdMBsGA1UEAwwUQmxpbmsgVGVzdCBTSEExIFJvb3QxEzARBgNVBAoMCkJs\n"
    "aW5rIFRlc3QwIBcNMjYxMjIwMDYwNzQ4WhgPMjEyNjExMjYwNjA3NDhaMBUxEzAR\n"
    "BgNVBAMMCmJsaW5rLnRlc3QwWTATBgcqhkjOPQIBBggqhkjOPQMBBwNCAASfVfD1\n"
    "nREC7zYWRdMkqf+zt+bOsG3uFHnrV4yrTD+KgJ2u43y5sblMMqRruXjvaCn1NkV/\n"
    "zoOCU2PtGDslA5YloyQwIjAVBgNVHREEDjAMggpibGluay50ZXN0MAkGA1UdEwQC\n"
    "MAAwDQYJKoZIhvcNAQELBQADggEBABoKjtOR7qLjG05+RIPlJZXFTSNdk19mjWTj\n"
    "vNEpbTN+3ZIBDrRpLwrd7NTEZYgxyTkx/yL6Ie7fuizvA8C7uE4faT6l+7w6XGoM\n"
    "GO17xXmU0LFh9+xNUBID838Btb2wzNpTxlJJHy7K5UsKyEZC8XcwiQu/bCDUtY5G\n"
    "bxwnseuYwlddvQGtag0eSrEqDF8QYqskkczSqAHsxzbq3xuX7SyJ9ENG6wnluSLl\n"
    "M0zoV6XgzR17ZxMloqHY6BQTfRziyeZ8FUSkYlQs7yEyS6/i+QGMJOSpOjVGXRpV\n"
    "XebHR5GXCJ37UqBAjBnuIYtVBRR9dNhua8w7wbhGIo9+1jOhb4I=\n"
    "-----END CERTIFICATE-----\n";

static const char LEAF_SHA1[] =
    "-----BEGIN CERTIFICATE-----\n"
    "MIICMjCCARqgAwIBAgIUMuzHGP8yp8O9q7g+tO+j0G1uHrEwDQYJKoZIhvcNAQEF\n"
    "BQAwNDEdMBsGA1UEAwwUQmxpbmsgVGVzdCBTSEExIFJvb3QxEzARBgNVBAoMCkJs\n"
    "aW5rIFRlc3QwIBcNMjYxMjIwMDYwNzQ4WhgPMjEyNjExMjYwNjA3NDhaMBUxEzAR\n"
    "BgNVBAMMCmJsaW5rLnRlc3QwWTATBgcqhkjOPQIBBggqhkjOPQMBBwNCAASfVfD1\n"
    "nREC7zYWRdMkqf+zt+bOsG3uFHnrV4yrTD+KgJ2u43y5sblMMqRruXjvaCn1NkV/\n"
    "zoOCU2PtGDslA5YloyQwIjAVBgNVHREEDjAMggpibGluay50ZXN0MAkGA1UdEwQC\n"
    "MAAwDQYJKoZIhvcNAQEFBQADggEBACWwJdn6N4rNwyUCGUovaY3P2Y9/sIXmOV9a\n"
    "sYukvAjBnDocFL/CIiYlKDHDPnxT4ZzyQbf/9lCEsqpKODnO4IR766y1v1ofmCB8\n"
    "CtFM4WCLqhqUIguuDux1ttc0krRcOUsVeKgUWyglsGV4bQ3UbyAc0gPHbjEI3WiS\n"
    "l2Gr/BvMKi/shbt5YupK1/6mPhYEa7MDlwpuL2vrIc20dU2WSWZ7G16Mw1ONiYlr\n"
    "RY9JWab1deK0ImNhy9NdzYFCceajhZKw+ksaynCAyXilVojD3cg9poD/B11wjX53\n"
    "hUGjE/AcQdfU1rvGpqzfiGfx9xZvjBBWCrrkCGQnix/kaqe9KiQ=\n"
    "-----END CERTIFICATE-----\n";

/* A block that is not a certificate. */
static const char JUNK[] =
    "-----BEGIN CERTIFICATE-----\n"
    "AAAA\n"
    "-----END CERTIFICATE-----\n";

static int failures = 0;

#define CHECK(cond, msg) do { if (!(cond)) { fprintf(stderr, "FAIL: %s\n", msg); failures++; } } while (0)

int main(void) {
    int64_t len = (int64_t)strlen(CERT);
    char out[256];

    CHECK(blink_tls_engine_init() == 0, "engine init: client defaults build");
    CHECK(strcmp(blink_tls_engine_version(), "3.6.8") == 0, "engine version is the pinned one");

    CHECK(blink_tls_cert_pem_field(CERT, len, 0, out, sizeof out) == 3, "certificate is X.509 v3");
    int64_t n = blink_tls_cert_pem_field(CERT, len, 1, out, sizeof out);
    CHECK(n > 0 && strcmp(out, "CN=blink.test, O=Blink Test") == 0, "subject text");
    CHECK(blink_tls_cert_pem_field(CERT, len, 1, out, 4) == -1, "a small buffer is refused");
    CHECK(blink_tls_cert_pem_field("not a certificate", 17, 0, out, sizeof out) < 0, "junk is not a certificate");

    CHECK(blink_tls_cert_pem_verify(CERT, len, CERT, len, "blink.test") == 0, "chain verifies for its own name");
    CHECK(blink_tls_cert_pem_verify(CERT, len, CERT, len, "other.test") > 0, "a wrong host name is flagged");

    int64_t rlen = (int64_t)strlen(ROOT_SHA1);
    int64_t llen = (int64_t)strlen(LEAF_SHA256);
    int64_t l1len = (int64_t)strlen(LEAF_SHA1);
    CHECK(blink_tls_cert_pem_field(ROOT_SHA1, rlen, 0, out, sizeof out) == 3, "a SHA-1 root parses");
    CHECK(blink_tls_cert_pem_verify(ROOT_SHA1, rlen, LEAF_SHA256, llen, "blink.test") == 0, "a SHA-256 leaf verifies under a SHA-1 root");
    CHECK(blink_tls_cert_pem_verify(ROOT_SHA1, rlen, LEAF_SHA1, l1len, "blink.test") > 0, "a SHA-1 leaf is refused by the default profile");

    /* One good certificate and one junk block: the parser counts the junk and the good one stays. */
    char mixed[4096];
    snprintf(mixed, sizeof mixed, "%s%s", CERT, JUNK);
    int64_t mlen = (int64_t)strlen(mixed);
    CHECK(blink_tls_cert_pem_field(mixed, mlen, 0, out, sizeof out) == 3, "a junk block beside a good certificate is not an error");
    CHECK(blink_tls_cert_pem_verify(mixed, mlen, CERT, len, "blink.test") == 0, "a junk block in the trust text is not a verify flag");
    CHECK(blink_tls_cert_pem_verify(CERT, len, mixed, mlen, "blink.test") == 0, "a junk block in the chain text is not a verify flag");
    CHECK(blink_tls_cert_pem_field(JUNK, (int64_t)strlen(JUNK), 0, out, sizeof out) < 0, "only a junk block is an error");

    uint8_t a[32], b[32];
    memset(a, 0, sizeof a);
    memset(b, 0, sizeof b);
    CHECK(blink_tls_random_bytes(a, sizeof a) == 0, "random read a");
    CHECK(blink_tls_random_bytes(b, sizeof b) == 0, "random read b");
    CHECK(blink_tls_random_error_take() == 0, "no random error is pending");
    CHECK(memcmp(a, b, sizeof a) != 0, "two random reads differ");
    CHECK(blink_tls_rng(NULL, b, sizeof b) == 0 && memcmp(a, b, sizeof a) != 0, "the ssl rng callback reads the same source");
    uint8_t zero[32];
    memset(zero, 0, sizeof zero);
    CHECK(memcmp(a, zero, sizeof a) != 0, "a random read is not all zero");

    if (failures == 0) printf("tls engine: ok\n");
    return failures == 0 ? 0 : 1;
}
