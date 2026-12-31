#include "core/crypto/totp.h"
#include "reco/reco.h"
#include "test.h"

#include <string.h>

static const uint8_t secret[] = "12345678901234567890";

static bool code_is(uint64_t seconds, const char *wanted) {
    char code[TOTP_DIGITS + 1];
    totp_code(secret, seconds / TOTP_STEP_SECONDS, code);
    return strcmp(code, wanted) == 0;
}

static bool passes(uint64_t seconds, const char *digits, uint64_t *last) {
    return totp_check(secret, seconds, (const uint8_t *)digits, last);
}

int main(void) {
    CHECK(reco_init() == RECO_OK);
    // The last six digits of the SHA-1 values in RFC 6238, appendix B.
    CHECK(code_is(59, "287082"));
    CHECK(code_is(1111111109, "081804"));
    CHECK(code_is(1111111111, "050471"));
    CHECK(code_is(1234567890, "005924"));
    CHECK(code_is(2000000000, "279037"));
    CHECK(code_is(20000000000u, "353130"));

    uint64_t last = 0;
    CHECK(!passes(1111111111, "000000", &last));
    CHECK(passes(1111111111, "081804", &last));
    CHECK(!passes(1111111111, "081804", &last));
    CHECK(passes(1111111111, "050471", &last));
    CHECK(!passes(1111111111, "081804", &last));
    last = 0;
    CHECK(!passes(1111111111 + 60, "050471", &last));

    char text[TOTP_TEXT_SIZE];
    totp_text(secret, text);
    CHECK(strcmp(text, "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ") == 0);
    return TEST_RESULT();
}
