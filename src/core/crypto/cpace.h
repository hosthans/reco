#ifndef RECO_CORE_CRYPTO_CPACE_H
#define RECO_CORE_CRYPTO_CPACE_H

#include "reco/reco.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CPACE_SHARE_SIZE 32
#define CPACE_SCALAR_SIZE 32
#define CPACE_SID_SIZE 16
#define CPACE_KEY_SIZE 64
#define CPACE_TAG_SIZE 64
#define CPACE_MAX_INPUT 64

struct cpace {
    bool started;
    bool has_scalar;
    uint8_t scalar[CPACE_SCALAR_SIZE];
    uint8_t sid[CPACE_SID_SIZE];
    uint8_t share[CPACE_SHARE_SIZE];
};

struct cpace_bytes {
    const uint8_t *data;
    size_t len;
};

struct cpace_keys {
    uint8_t isk[CPACE_KEY_SIZE];
    uint8_t own_tag[CPACE_TAG_SIZE];
    uint8_t peer_tag[CPACE_TAG_SIZE];
};

reco_status cpace_start(struct cpace *cpace, struct cpace_bytes password,
                        struct cpace_bytes channel, const uint8_t *sid);

reco_status cpace_finish(struct cpace *cpace, bool initiator, const uint8_t *peer_share,
                         struct cpace_bytes own_data, struct cpace_bytes peer_data,
                         struct cpace_keys *keys);

void cpace_wipe(struct cpace *cpace);

#endif
