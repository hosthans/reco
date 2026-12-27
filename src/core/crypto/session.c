#include "core/crypto/session.h"

#include "core/wire/bytes.h"

#include <sodium.h>
#include <string.h>

#define NONCE_SIZE 12

static void make_nonce(uint8_t *nonce, uint64_t counter) {
    memset(nonce, 0, 4);
    write_u64(nonce + 4, counter);
}

void session_prologue(uint8_t *out, uint8_t layer, uint16_t key_id, uint32_t channel) {
    memcpy(out, "reco", 4);
    out[4] = PACKET_VERSION;
    out[5] = layer;
    write_u16(out + 6, key_id);
    write_u32(out + 8, channel);
}

void session_start(struct session *session, const struct noise_keys *keys, uint16_t key_id,
                   uint32_t channel, uint64_t now) {
    session_wipe(session);
    session->active = true;
    session->type = PACKET_DATA;
    session->keys = *keys;
    session->key_id = key_id;
    session->channel = channel;
    session->created_at = now;
}

reco_status session_seal(struct session *session, const uint8_t *plain, size_t len, uint8_t *out,
                         size_t cap, size_t *out_len) {
    if (!session->active || session->send_counter >= SESSION_MAX_COUNTER ||
        len > SESSION_MAX_PLAIN_SIZE) {
        return RECO_ERR_INVALID_ARGUMENT;
    }
    if (cap < len + PACKET_DATA_MIN_SIZE) {
        return RECO_ERR_BUFFER_TOO_SMALL;
    }
    struct packet_header header = {.type = session->type,
                                   .key_id = session->key_id,
                                   .channel = session->channel,
                                   .counter = session->send_counter};
    reco_status status = packet_write_header(&header, out, cap);
    if (status != RECO_OK) {
        return status;
    }
    uint8_t nonce[NONCE_SIZE];
    make_nonce(nonce, session->send_counter++);
    crypto_aead_chacha20poly1305_ietf_encrypt(out + PACKET_HEADER_SIZE, NULL, plain, len, out,
                                              PACKET_HEADER_SIZE, NULL, nonce, session->keys.send);
    *out_len = len + PACKET_DATA_MIN_SIZE;
    return RECO_OK;
}

static bool is_seen(const struct session *session, uint64_t counter) {
    uint64_t bit = counter % SESSION_WINDOW_SIZE;
    return (session->window[bit / 64] >> (bit % 64)) & 1;
}

static void set_seen(struct session *session, uint64_t counter, bool seen) {
    uint64_t bit = counter % SESSION_WINDOW_SIZE;
    uint64_t mask = UINT64_C(1) << (bit % 64);
    if (seen) {
        session->window[bit / 64] |= mask;
    } else {
        session->window[bit / 64] &= ~mask;
    }
}

static bool is_fresh(const struct session *session, uint64_t counter) {
    if (counter >= SESSION_MAX_COUNTER) {
        return false;
    }
    if (!session->received || counter > session->highest) {
        return true;
    }
    return session->highest - counter < SESSION_WINDOW_SIZE && !is_seen(session, counter);
}

static void remember(struct session *session, uint64_t counter) {
    if (!session->received) {
        session->received = true;
        session->highest = counter;
    } else if (counter > session->highest) {
        if (counter - session->highest >= SESSION_WINDOW_SIZE) {
            memset(session->window, 0, sizeof session->window);
        } else {
            for (uint64_t i = session->highest + 1; i <= counter; i++) {
                set_seen(session, i, false);
            }
        }
        session->highest = counter;
    }
    set_seen(session, counter, true);
}

reco_status session_open(struct session *session, const uint8_t *packet, size_t len, uint8_t *plain,
                         size_t cap, size_t *plain_len) {
    struct packet_header header;
    if (!session->active || packet_parse(packet, len, &header) != RECO_OK ||
        header.type != session->type || header.key_id != session->key_id ||
        header.channel != session->channel || !is_fresh(session, header.counter)) {
        return RECO_ERR_MALFORMED;
    }
    if (cap < len - PACKET_DATA_MIN_SIZE) {
        return RECO_ERR_BUFFER_TOO_SMALL;
    }
    uint8_t nonce[NONCE_SIZE];
    make_nonce(nonce, header.counter);
    if (crypto_aead_chacha20poly1305_ietf_decrypt(
            plain, NULL, NULL, packet + PACKET_HEADER_SIZE, len - PACKET_HEADER_SIZE, packet,
            PACKET_HEADER_SIZE, nonce, session->keys.receive) != 0) {
        return RECO_ERR_MALFORMED;
    }
    remember(session, header.counter);
    *plain_len = len - PACKET_DATA_MIN_SIZE;
    return RECO_OK;
}

void session_wipe(struct session *session) {
    sodium_memzero(session, sizeof *session);
}
