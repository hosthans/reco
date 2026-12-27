#include "reco/reco.h"

#include <sodium.h>

#define STR_(x) #x
#define STR(x) STR_(x)

reco_status reco_init(void) {
    return sodium_init() < 0 ? RECO_ERR_CRYPTO_INIT : RECO_OK;
}

const char *reco_version(void) {
    return STR(RECO_VERSION_MAJOR) "." STR(RECO_VERSION_MINOR) "." STR(RECO_VERSION_PATCH);
}

const char *reco_status_text(reco_status status) {
    switch (status) {
    case RECO_OK:
        return "ok";
    case RECO_ERR_INVALID_ARGUMENT:
        return "invalid argument";
    case RECO_ERR_BUFFER_TOO_SMALL:
        return "buffer too small";
    case RECO_ERR_CRYPTO_INIT:
        return "crypto library could not start";
    case RECO_ERR_MALFORMED:
        return "malformed packet";
    }
    return "unknown status";
}
