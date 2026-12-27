#ifndef RECO_CORE_CRYPTO_NOISE_H
#define RECO_CORE_CRYPTO_NOISE_H

#include "reco/reco.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NOISE_KEY_SIZE 32
#define NOISE_HASH_SIZE 64
#define NOISE_TAG_SIZE 16
#define NOISE_INIT_OVERHEAD (NOISE_KEY_SIZE + NOISE_KEY_SIZE + 2 * NOISE_TAG_SIZE)
#define NOISE_REPLY_OVERHEAD (NOISE_KEY_SIZE + NOISE_TAG_SIZE)

enum noise_step {
    NOISE_SPENT,
    NOISE_WRITE_INIT,
    NOISE_READ_INIT,
    NOISE_WRITE_REPLY,
    NOISE_READ_REPLY,
    NOISE_DONE
};

struct noise_keypair {
    uint8_t secret_key[NOISE_KEY_SIZE];
    uint8_t public_key[NOISE_KEY_SIZE];
};

struct noise_handshake {
    enum noise_step step;
    bool initiator;
    uint8_t chaining_key[NOISE_HASH_SIZE];
    uint8_t hash[NOISE_HASH_SIZE];
    uint8_t key[NOISE_KEY_SIZE];
    uint64_t nonce;
    struct noise_keypair local_static;
    struct noise_keypair local_ephemeral;
    bool has_ephemeral;
    uint8_t remote_static[NOISE_KEY_SIZE];
    uint8_t remote_ephemeral[NOISE_KEY_SIZE];
};

struct noise_keys {
    uint8_t send[NOISE_KEY_SIZE];
    uint8_t receive[NOISE_KEY_SIZE];
};

reco_status noise_public_key(const uint8_t *secret_key, uint8_t *public_key);

reco_status noise_start_initiator(struct noise_handshake *handshake,
                                  const struct noise_keypair *local_static,
                                  const uint8_t *remote_static, const uint8_t *prologue,
                                  size_t prologue_len);

reco_status noise_start_responder(struct noise_handshake *handshake,
                                  const struct noise_keypair *local_static, const uint8_t *prologue,
                                  size_t prologue_len);

reco_status noise_write_init(struct noise_handshake *handshake, const uint8_t *payload,
                             size_t payload_len, uint8_t *out, size_t cap);

reco_status noise_read_init(struct noise_handshake *handshake, const uint8_t *message, size_t len,
                            uint8_t *payload, size_t cap);

reco_status noise_write_reply(struct noise_handshake *handshake, const uint8_t *payload,
                              size_t payload_len, uint8_t *out, size_t cap);

reco_status noise_read_reply(struct noise_handshake *handshake, const uint8_t *message, size_t len,
                             uint8_t *payload, size_t cap);

reco_status noise_split(struct noise_handshake *handshake, struct noise_keys *keys);

void noise_wipe(struct noise_handshake *handshake);

#endif
