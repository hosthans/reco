/*
 * reco: public C API of the protocol library.
 *
 * This header is the contract. The Linux app, the relay server and the Rust
 * crate all use the library only through this file. Rules: docs/api-rules.md
 */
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

/* Values are part of the ABI: only add new ones, never renumber. */
typedef enum reco_status {
    RECO_OK = 0,
    RECO_ERR_INVALID_ARGUMENT = -1,
    RECO_ERR_BUFFER_TOO_SMALL = -2,
    RECO_ERR_CRYPTO_INIT = -3,
} reco_status;

/* Call once before anything else. Calling it again is harmless. */
RECO_API reco_status reco_init(void);

/* Version of the library that is really linked, e.g. "0.1.0". Never NULL. */
RECO_API const char *reco_version(void);

/* Short English text for a status. Never NULL, also for unknown values. */
RECO_API const char *reco_status_text(reco_status status);

#ifdef __cplusplus
}
#endif

#endif
