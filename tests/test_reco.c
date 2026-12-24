#include "reco/reco.h"
#include "test.h"

#include <string.h>

int main(void) {
    CHECK(reco_init() == RECO_OK);
    CHECK(reco_init() == RECO_OK); /* twice is fine */

    CHECK(strcmp(reco_version(), "0.1.0") == 0);

    CHECK(strcmp(reco_status_text(RECO_OK), "ok") == 0);
    CHECK(strcmp(reco_status_text((reco_status)-999), "unknown status") == 0);

    return TEST_RESULT();
}
