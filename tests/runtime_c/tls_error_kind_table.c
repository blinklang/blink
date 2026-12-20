/* The table from an engine error code and a phase to a TlsFailure index (spec 4.4.6 "TLS failure
 * kinds"): 0 Untrusted, 1 Expired, 2 NameMismatch, 4 Handshake, 5 Protocol, 6 Truncated, and -1 for
 * a fault of the library itself. Codes: -0x2700 certificate verify failed, -0x7280 connection
 * ended, -0x6F03 a reset the glue reports, -0x7780 a fatal alert, -0x7180 invalid MAC, -0x7F00
 * allocation failure, -0x7100 bad input. Verify flags: 0x08 not trusted, 0x02 revoked, 0x01
 * expired, 0x200 not yet valid, 0x04 name. */
#include "runtime.h"
#include <stdio.h>

static int failures;
#define CHECK(cond, msg) do { if (!(cond)) { printf("FAIL: %s\n", msg); failures++; } } while (0)

int main(void) {
    CHECK(blink_tls_classify(-0x2700, 0x08, 0) == 0, "not trusted is Untrusted");
    CHECK(blink_tls_classify(-0x2700, 0x02, 0) == 0, "revoked is Untrusted");
    CHECK(blink_tls_classify(-0x2700, 0x01, 0) == 1, "expired is Expired");
    CHECK(blink_tls_classify(-0x2700, 0x200, 0) == 1, "not yet valid is Expired");
    CHECK(blink_tls_classify(-0x2700, 0x04, 0) == 2, "a name flag is NameMismatch");
    CHECK(blink_tls_classify(-0x2700, 0x09, 0) == 0, "Untrusted wins over Expired");
    CHECK(blink_tls_classify(-0x2700, 0x05, 0) == 1, "Expired wins over NameMismatch");
    CHECK(blink_tls_classify(-0x7780, 0, 0) == 4, "a fatal alert in the handshake is Handshake");
    CHECK(blink_tls_classify(-0x7280, 0, 0) == 4, "an end in the handshake is Handshake");
    CHECK(blink_tls_classify(-0x7280, 0, 1) == 6, "an end after the handshake is Truncated");
    CHECK(blink_tls_classify(-0x6F03, 0, 1) == 6, "a reset after the handshake is Truncated");
    CHECK(blink_tls_classify(-0x7780, 0, 1) == 5, "a fatal alert after the handshake is Protocol");
    CHECK(blink_tls_classify(-0x7180, 0, 1) == 5, "a bad MAC is Protocol");
    CHECK(blink_tls_classify(-0x7F00, 0, 0) == -1, "an allocation failure is a library fault");
    CHECK(blink_tls_classify(-0x7100, 0, 1) == -1, "bad input is a library fault");
    if (failures == 0) printf("tls error kind table: ok\n");
    return failures == 0 ? 0 : 1;
}
