#ifndef RECO_CORE_CRYPTO_SESSION_H
#define RECO_CORE_CRYPTO_SESSION_H

#include "core/crypto/noise.h"
#include "core/wire/packet.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SESSION_WINDOW_SIZE 2048
#define SESSION_PROLOGUE_SIZE 12
#define SESSION_LAYER_HOP 1
#define SESSION_LAYER_TUNNEL 2
#define SESSION_TIMESTAMP_SIZE 8
#define SESSION_MAX_COUNTER (UINT64_C(1) << 60)
#define SESSION_MAX_PLAIN_SIZE (PACKET_DATA_MAX_SIZE - PACKET_DATA_MIN_SIZE)

struct session {
    bool active;
    uint8_t type;
    struct noise_keys keys;
    uint16_t key_id;
    uint32_t channel;
    uint64_t send_counter;
    uint64_t highest;
    bool received;
    uint64_t window[SESSION_WINDOW_SIZE / 64];
    uint64_t created_at;
};

void session_prologue(uint8_t *out, uint8_t layer, uint16_t key_id, uint32_t channel);

void session_start(struct session *session, const struct noise_keys *keys, uint16_t key_id,
                   uint32_t channel, uint64_t now);

reco_status session_seal(struct session *session, const uint8_t *plain, size_t len, uint8_t *out,
                         size_t cap, size_t *out_len);

reco_status session_open(struct session *session, const uint8_t *packet, size_t len, uint8_t *plain,
                         size_t cap, size_t *plain_len);

void session_wipe(struct session *session);

#endif
