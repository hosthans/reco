#include "core/crypto/cpace.h"

#include <sodium.h>
#include <string.h>

#define HASH_BLOCK_SIZE 128
#define BUFFER_SIZE 512
#define MAX_SHORT_LENGTH 127

static const char group_name[] = "CPaceRistretto255";
static const char key_name[] = "CPaceRistretto255_ISK";
static const char tag_name[] = "CPaceMac";

struct buffer {
    size_t len;
    uint8_t data[BUFFER_SIZE];
};

static void add(struct buffer *buffer, const void *data, size_t len) {
    if (len != 0) {
        memcpy(buffer->data + buffer->len, data, len);
        buffer->len += len;
    }
}

static void add_with_length(struct buffer *buffer, const void *data, size_t len) {
    buffer->data[buffer->len++] = (uint8_t)len;
    add(buffer, data, len);
}

static bool usable(struct cpace_bytes bytes) {
    return bytes.len <= CPACE_MAX_INPUT && (bytes.data != NULL || bytes.len == 0);
}

_Static_assert(CPACE_MAX_INPUT <= MAX_SHORT_LENGTH, "lengths must fit into one byte");
_Static_assert(HASH_BLOCK_SIZE + 2 * CPACE_MAX_INPUT + CPACE_SID_SIZE + 4 <= BUFFER_SIZE,
               "buffer too small");

reco_status cpace_start(struct cpace *cpace, struct cpace_bytes password,
                        struct cpace_bytes channel, const uint8_t *sid) {
    if (cpace == NULL || sid == NULL || !usable(password) || !usable(channel) ||
        password.len == 0 || cpace->started) {
        return RECO_ERR_INVALID_ARGUMENT;
    }

    struct buffer input = {0};
    add_with_length(&input, group_name, sizeof group_name - 1);
    add_with_length(&input, password.data, password.len);
    size_t used = 1 + input.len;
    size_t padding = used < HASH_BLOCK_SIZE ? HASH_BLOCK_SIZE - used : 0;
    input.data[input.len++] = (uint8_t)padding;
    input.len += padding;
    add_with_length(&input, channel.data, channel.len);
    add_with_length(&input, sid, CPACE_SID_SIZE);

    uint8_t hash[crypto_hash_sha512_BYTES];
    uint8_t generator[crypto_core_ristretto255_BYTES];
    crypto_hash_sha512(hash, input.data, input.len);
    reco_status status = RECO_ERR_MALFORMED;
    if (crypto_core_ristretto255_from_hash(generator, hash) == 0) {
        if (!cpace->has_scalar) {
            crypto_core_ristretto255_scalar_random(cpace->scalar);
            cpace->has_scalar = true;
        }
        if (crypto_scalarmult_ristretto255(cpace->share, cpace->scalar, generator) == 0) {
            memcpy(cpace->sid, sid, CPACE_SID_SIZE);
            cpace->started = true;
            status = RECO_OK;
        }
    }
    sodium_memzero(&input, sizeof input);
    sodium_memzero(hash, sizeof hash);
    sodium_memzero(generator, sizeof generator);
    return status;
}

static void make_tag(const uint8_t *tag_key, const uint8_t *share, struct cpace_bytes data,
                     uint8_t *tag) {
    struct buffer message = {0};
    add_with_length(&message, share, CPACE_SHARE_SIZE);
    add_with_length(&message, data.data, data.len);
    crypto_auth_hmacsha512_state state;
    crypto_auth_hmacsha512_init(&state, tag_key, CPACE_KEY_SIZE);
    crypto_auth_hmacsha512_update(&state, message.data, message.len);
    crypto_auth_hmacsha512_final(&state, tag);
    sodium_memzero(&state, sizeof state);
}

reco_status cpace_finish(struct cpace *cpace, bool initiator, const uint8_t *peer_share,
                         struct cpace_bytes own_data, struct cpace_bytes peer_data,
                         struct cpace_keys *keys) {
    if (cpace == NULL || peer_share == NULL || keys == NULL || !usable(own_data) ||
        !usable(peer_data) || !cpace->started) {
        return RECO_ERR_INVALID_ARGUMENT;
    }

    uint8_t secret[crypto_scalarmult_ristretto255_BYTES];
    if (crypto_scalarmult_ristretto255(secret, cpace->scalar, peer_share) != 0) {
        return RECO_ERR_MALFORMED;
    }

    struct buffer transcript = {0};
    add_with_length(&transcript, key_name, sizeof key_name - 1);
    add_with_length(&transcript, cpace->sid, CPACE_SID_SIZE);
    add_with_length(&transcript, secret, sizeof secret);
    add_with_length(&transcript, initiator ? cpace->share : peer_share, CPACE_SHARE_SIZE);
    add_with_length(&transcript, initiator ? own_data.data : peer_data.data,
                    initiator ? own_data.len : peer_data.len);
    add_with_length(&transcript, initiator ? peer_share : cpace->share, CPACE_SHARE_SIZE);
    add_with_length(&transcript, initiator ? peer_data.data : own_data.data,
                    initiator ? peer_data.len : own_data.len);
    crypto_hash_sha512(keys->isk, transcript.data, transcript.len);

    struct buffer seed = {0};
    add(&seed, tag_name, sizeof tag_name - 1);
    add(&seed, cpace->sid, CPACE_SID_SIZE);
    add(&seed, keys->isk, CPACE_KEY_SIZE);
    uint8_t tag_key[CPACE_KEY_SIZE];
    crypto_hash_sha512(tag_key, seed.data, seed.len);
    make_tag(tag_key, cpace->share, own_data, keys->own_tag);
    make_tag(tag_key, peer_share, peer_data, keys->peer_tag);

    sodium_memzero(secret, sizeof secret);
    sodium_memzero(&transcript, sizeof transcript);
    sodium_memzero(&seed, sizeof seed);
    sodium_memzero(tag_key, sizeof tag_key);
    cpace_wipe(cpace);
    return RECO_OK;
}

void cpace_wipe(struct cpace *cpace) {
    sodium_memzero(cpace, sizeof *cpace);
}
