#include "core/crypto/noise.h"

#include "core/wire/bytes.h"

#include <sodium.h>
#include <string.h>

#define BLOCK_SIZE 128
#define NONCE_SIZE 12

static const char protocol_name[] = "Noise_IK_25519_ChaChaPoly_BLAKE2b";

struct part {
    const uint8_t *data;
    size_t len;
};

static void hash_parts(uint8_t *out, struct part first, struct part second) {
    crypto_generichash_blake2b_state state;
    crypto_generichash_blake2b_init(&state, NULL, 0, NOISE_HASH_SIZE);
    crypto_generichash_blake2b_update(&state, first.data, first.len);
    crypto_generichash_blake2b_update(&state, second.data, second.len);
    crypto_generichash_blake2b_final(&state, out, NOISE_HASH_SIZE);
    sodium_memzero(&state, sizeof state);
}

static void hmac(uint8_t *out, const uint8_t *key, struct part data) {
    uint8_t inner_key[BLOCK_SIZE];
    uint8_t outer_key[BLOCK_SIZE];
    for (size_t i = 0; i < BLOCK_SIZE; i++) {
        uint8_t byte = i < NOISE_HASH_SIZE ? key[i] : 0;
        inner_key[i] = byte ^ 0x36;
        outer_key[i] = byte ^ 0x5c;
    }
    uint8_t inner[NOISE_HASH_SIZE];
    hash_parts(inner, (struct part){inner_key, sizeof inner_key}, data);
    hash_parts(out, (struct part){outer_key, sizeof outer_key}, (struct part){inner, sizeof inner});
    sodium_memzero(inner_key, sizeof inner_key);
    sodium_memzero(outer_key, sizeof outer_key);
    sodium_memzero(inner, sizeof inner);
}

static void derive(const uint8_t *chaining_key, struct part input, uint8_t *first,
                   uint8_t *second) {
    uint8_t temp[NOISE_HASH_SIZE];
    uint8_t block[NOISE_HASH_SIZE + 1];
    const uint8_t one = 1;
    hmac(temp, chaining_key, input);
    hmac(first, temp, (struct part){&one, 1});
    memcpy(block, first, NOISE_HASH_SIZE);
    block[NOISE_HASH_SIZE] = 2;
    hmac(second, temp, (struct part){block, sizeof block});
    sodium_memzero(temp, sizeof temp);
    sodium_memzero(block, sizeof block);
}

static void mix_hash(struct noise_handshake *handshake, const uint8_t *data, size_t len) {
    hash_parts(handshake->hash, (struct part){handshake->hash, NOISE_HASH_SIZE},
               (struct part){data, len});
}

static void mix_key(struct noise_handshake *handshake, const uint8_t *input) {
    uint8_t chaining_key[NOISE_HASH_SIZE];
    uint8_t key[NOISE_HASH_SIZE];
    derive(handshake->chaining_key, (struct part){input, NOISE_KEY_SIZE}, chaining_key, key);
    memcpy(handshake->chaining_key, chaining_key, NOISE_HASH_SIZE);
    memcpy(handshake->key, key, NOISE_KEY_SIZE);
    handshake->nonce = 0;
    sodium_memzero(chaining_key, sizeof chaining_key);
    sodium_memzero(key, sizeof key);
}

static reco_status mix_dh(struct noise_handshake *handshake, const uint8_t *secret_key,
                          const uint8_t *public_key) {
    uint8_t shared[NOISE_KEY_SIZE];
    if (crypto_scalarmult_curve25519(shared, secret_key, public_key) != 0) {
        return RECO_ERR_MALFORMED;
    }
    mix_key(handshake, shared);
    sodium_memzero(shared, sizeof shared);
    return RECO_OK;
}

static void make_nonce(uint8_t *nonce, uint64_t counter) {
    memset(nonce, 0, 4);
    write_u64(nonce + 4, counter);
}

static void encrypt_and_hash(struct noise_handshake *handshake, const uint8_t *plain, size_t len,
                             uint8_t *out) {
    uint8_t nonce[NONCE_SIZE];
    make_nonce(nonce, handshake->nonce++);
    crypto_aead_chacha20poly1305_ietf_encrypt(out, NULL, plain, len, handshake->hash,
                                              NOISE_HASH_SIZE, NULL, nonce, handshake->key);
    mix_hash(handshake, out, len + NOISE_TAG_SIZE);
}

static reco_status decrypt_and_hash(struct noise_handshake *handshake, const uint8_t *cipher,
                                    size_t len, uint8_t *out) {
    uint8_t nonce[NONCE_SIZE];
    make_nonce(nonce, handshake->nonce++);
    if (crypto_aead_chacha20poly1305_ietf_decrypt(out, NULL, NULL, cipher, len, handshake->hash,
                                                  NOISE_HASH_SIZE, nonce, handshake->key) != 0) {
        return RECO_ERR_MALFORMED;
    }
    mix_hash(handshake, cipher, len);
    return RECO_OK;
}

static void write_ephemeral(struct noise_handshake *handshake, uint8_t *out) {
    if (!handshake->has_ephemeral) {
        randombytes_buf(handshake->local_ephemeral.secret_key, NOISE_KEY_SIZE);
        crypto_scalarmult_curve25519_base(handshake->local_ephemeral.public_key,
                                          handshake->local_ephemeral.secret_key);
        handshake->has_ephemeral = true;
    }
    memcpy(out, handshake->local_ephemeral.public_key, NOISE_KEY_SIZE);
    mix_hash(handshake, out, NOISE_KEY_SIZE);
}

reco_status noise_public_key(const uint8_t *secret_key, uint8_t *public_key) {
    if (crypto_scalarmult_curve25519_base(public_key, secret_key) != 0) {
        return RECO_ERR_INVALID_ARGUMENT;
    }
    return RECO_OK;
}

static void start(struct noise_handshake *handshake, const struct noise_keypair *local_static,
                  const uint8_t *prologue, size_t prologue_len) {
    memset(handshake, 0, sizeof *handshake);
    handshake->local_static = *local_static;
    memcpy(handshake->hash, protocol_name, sizeof protocol_name - 1);
    memcpy(handshake->chaining_key, handshake->hash, NOISE_HASH_SIZE);
    mix_hash(handshake, prologue, prologue_len);
}

reco_status noise_start_initiator(struct noise_handshake *handshake,
                                  const struct noise_keypair *local_static,
                                  const uint8_t *remote_static, const uint8_t *prologue,
                                  size_t prologue_len) {
    start(handshake, local_static, prologue, prologue_len);
    handshake->initiator = true;
    handshake->step = NOISE_WRITE_INIT;
    memcpy(handshake->remote_static, remote_static, NOISE_KEY_SIZE);
    mix_hash(handshake, remote_static, NOISE_KEY_SIZE);
    return RECO_OK;
}

reco_status noise_start_responder(struct noise_handshake *handshake,
                                  const struct noise_keypair *local_static, const uint8_t *prologue,
                                  size_t prologue_len) {
    start(handshake, local_static, prologue, prologue_len);
    handshake->step = NOISE_READ_INIT;
    mix_hash(handshake, local_static->public_key, NOISE_KEY_SIZE);
    return RECO_OK;
}

reco_status noise_write_init(struct noise_handshake *handshake, const uint8_t *payload,
                             size_t payload_len, uint8_t *out, size_t cap) {
    if (handshake->step != NOISE_WRITE_INIT) {
        return RECO_ERR_INVALID_ARGUMENT;
    }
    if (cap < NOISE_INIT_OVERHEAD || payload_len > cap - NOISE_INIT_OVERHEAD) {
        return RECO_ERR_BUFFER_TOO_SMALL;
    }
    struct noise_handshake next = *handshake;
    uint8_t *sealed_static = out + NOISE_KEY_SIZE;
    uint8_t *sealed_payload = sealed_static + NOISE_KEY_SIZE + NOISE_TAG_SIZE;

    write_ephemeral(&next, out);
    reco_status status = mix_dh(&next, next.local_ephemeral.secret_key, next.remote_static);
    if (status == RECO_OK) {
        encrypt_and_hash(&next, next.local_static.public_key, NOISE_KEY_SIZE, sealed_static);
        status = mix_dh(&next, next.local_static.secret_key, next.remote_static);
    }
    if (status == RECO_OK) {
        encrypt_and_hash(&next, payload, payload_len, sealed_payload);
        next.step = NOISE_READ_REPLY;
        *handshake = next;
    }
    sodium_memzero(&next, sizeof next);
    return status;
}

reco_status noise_read_init(struct noise_handshake *handshake, const uint8_t *message, size_t len,
                            uint8_t *payload, size_t cap) {
    if (handshake->step != NOISE_READ_INIT) {
        return RECO_ERR_INVALID_ARGUMENT;
    }
    if (len < NOISE_INIT_OVERHEAD) {
        return RECO_ERR_MALFORMED;
    }
    if (cap < len - NOISE_INIT_OVERHEAD) {
        return RECO_ERR_BUFFER_TOO_SMALL;
    }
    struct noise_handshake next = *handshake;
    const uint8_t *sealed_static = message + NOISE_KEY_SIZE;
    const uint8_t *sealed_payload = sealed_static + NOISE_KEY_SIZE + NOISE_TAG_SIZE;
    size_t sealed_len = len - (size_t)(sealed_payload - message);

    memcpy(next.remote_ephemeral, message, NOISE_KEY_SIZE);
    mix_hash(&next, message, NOISE_KEY_SIZE);
    reco_status status = mix_dh(&next, next.local_static.secret_key, next.remote_ephemeral);
    if (status == RECO_OK) {
        status = decrypt_and_hash(&next, sealed_static, NOISE_KEY_SIZE + NOISE_TAG_SIZE,
                                  next.remote_static);
    }
    if (status == RECO_OK) {
        status = mix_dh(&next, next.local_static.secret_key, next.remote_static);
    }
    if (status == RECO_OK) {
        status = decrypt_and_hash(&next, sealed_payload, sealed_len, payload);
    }
    if (status == RECO_OK) {
        next.step = NOISE_WRITE_REPLY;
        *handshake = next;
    }
    sodium_memzero(&next, sizeof next);
    return status;
}

reco_status noise_write_reply(struct noise_handshake *handshake, const uint8_t *payload,
                              size_t payload_len, uint8_t *out, size_t cap) {
    if (handshake->step != NOISE_WRITE_REPLY) {
        return RECO_ERR_INVALID_ARGUMENT;
    }
    if (cap < NOISE_REPLY_OVERHEAD || payload_len > cap - NOISE_REPLY_OVERHEAD) {
        return RECO_ERR_BUFFER_TOO_SMALL;
    }
    struct noise_handshake next = *handshake;

    write_ephemeral(&next, out);
    reco_status status = mix_dh(&next, next.local_ephemeral.secret_key, next.remote_ephemeral);
    if (status == RECO_OK) {
        status = mix_dh(&next, next.local_ephemeral.secret_key, next.remote_static);
    }
    if (status == RECO_OK) {
        encrypt_and_hash(&next, payload, payload_len, out + NOISE_KEY_SIZE);
        next.step = NOISE_DONE;
        *handshake = next;
    }
    sodium_memzero(&next, sizeof next);
    return status;
}

reco_status noise_read_reply(struct noise_handshake *handshake, const uint8_t *message, size_t len,
                             uint8_t *payload, size_t cap) {
    if (handshake->step != NOISE_READ_REPLY) {
        return RECO_ERR_INVALID_ARGUMENT;
    }
    if (len < NOISE_REPLY_OVERHEAD) {
        return RECO_ERR_MALFORMED;
    }
    if (cap < len - NOISE_REPLY_OVERHEAD) {
        return RECO_ERR_BUFFER_TOO_SMALL;
    }
    struct noise_handshake next = *handshake;

    memcpy(next.remote_ephemeral, message, NOISE_KEY_SIZE);
    mix_hash(&next, message, NOISE_KEY_SIZE);
    reco_status status = mix_dh(&next, next.local_ephemeral.secret_key, next.remote_ephemeral);
    if (status == RECO_OK) {
        status = mix_dh(&next, next.local_static.secret_key, next.remote_ephemeral);
    }
    if (status == RECO_OK) {
        status = decrypt_and_hash(&next, message + NOISE_KEY_SIZE, len - NOISE_KEY_SIZE, payload);
    }
    if (status == RECO_OK) {
        next.step = NOISE_DONE;
        *handshake = next;
    }
    sodium_memzero(&next, sizeof next);
    return status;
}

reco_status noise_split(struct noise_handshake *handshake, struct noise_keys *keys) {
    if (handshake->step != NOISE_DONE) {
        return RECO_ERR_INVALID_ARGUMENT;
    }
    uint8_t first[NOISE_HASH_SIZE];
    uint8_t second[NOISE_HASH_SIZE];
    derive(handshake->chaining_key, (struct part){handshake->hash, 0}, first, second);
    memcpy(keys->send, handshake->initiator ? first : second, NOISE_KEY_SIZE);
    memcpy(keys->receive, handshake->initiator ? second : first, NOISE_KEY_SIZE);
    sodium_memzero(first, sizeof first);
    sodium_memzero(second, sizeof second);
    noise_wipe(handshake);
    return RECO_OK;
}

void noise_wipe(struct noise_handshake *handshake) {
    sodium_memzero(handshake, sizeof *handshake);
    handshake->step = NOISE_SPENT;
}
