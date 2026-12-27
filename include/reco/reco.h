#ifndef RECO_RECO_H
#define RECO_RECO_H

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#define RECO_API
#else
#define RECO_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define RECO_VERSION_MAJOR 0
#define RECO_VERSION_MINOR 1
#define RECO_VERSION_PATCH 0

typedef enum reco_status {
    RECO_OK = 0,
    RECO_ERR_INVALID_ARGUMENT = -1,
    RECO_ERR_BUFFER_TOO_SMALL = -2,
    RECO_ERR_CRYPTO_INIT = -3,
    RECO_ERR_MALFORMED = -4,
} reco_status;

RECO_API reco_status reco_init(void);

RECO_API const char *reco_version(void);

RECO_API const char *reco_status_text(reco_status status);

#ifdef __cplusplus
}
#endif

#endif
