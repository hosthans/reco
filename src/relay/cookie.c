#include "relay/internal.h"

#include "core/wire/bytes.h"
#include "reco/reco.h"

#include <sodium.h>
#include <string.h>

static uint64_t make_cookie(const struct relay *relay, const struct sockaddr_in *from,
                            uint64_t slot) {
    uint8_t input[4 + 2 + 8];
    memcpy(input, &from->sin_addr.s_addr, 4);
    memcpy(input + 4, &from->sin_port, 2);
    write_u64(input + 6, slot);
    uint8_t hash[crypto_generichash_BYTES_MIN];
    crypto_generichash(hash, sizeof hash, input, sizeof input, relay->cookie_secret,
                       sizeof relay->cookie_secret);
    uint64_t cookie = read_u64(hash);
    return cookie != 0 ? cookie : 1;
}

static bool cookie_valid(const struct relay *relay, const struct sockaddr_in *from, uint64_t now,
                         uint64_t cookie) {
    uint64_t slot = now / RELAY_COOKIE_MS;
    return cookie == make_cookie(relay, from, slot) ||
           (slot > 0 && cookie == make_cookie(relay, from, slot - 1));
}

bool relay_admit(struct relay *relay, const struct packet_header *header,
                 const struct sockaddr_in *from, uint64_t now, struct relay_output *out,
                 size_t *replies) {
    *replies = 0;
    if (!relay->has_cookie_secret) {
        randombytes_buf(relay->cookie_secret, sizeof relay->cookie_secret);
        relay->has_cookie_secret = true;
    }
    relay_new_window(relay, now);
    if (header->counter != 0 && cookie_valid(relay, from, now, header->counter)) {
        return relay_within_limit(relay, from, now);
    }
    if (relay->free_inits < RELAY_FREE_INITS) {
        relay->free_inits++;
        return true;
    }
    struct packet_header reply = {.type = PACKET_COOKIE,
                                  .key_id = header->key_id,
                                  .channel = header->channel,
                                  .counter = make_cookie(relay, from, now / RELAY_COOKIE_MS)};
    if (packet_write_header(&reply, out->data, sizeof out->data) == RECO_OK) {
        out->to = *from;
        out->len = PACKET_HEADER_SIZE;
        *replies = 1;
    }
    return false;
}
