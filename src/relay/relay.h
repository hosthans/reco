#ifndef RECO_RELAY_RELAY_H
#define RECO_RELAY_RELAY_H

#include "core/crypto/code.h"
#include "core/crypto/exchange.h"
#include "core/crypto/noise.h"
#include "core/crypto/session.h"
#include "core/wire/packet.h"
#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>

#define RELAY_KEY_SIZE 32
#define RELAY_MAX_ENDPOINTS 16
#define RELAY_MAX_CHANNELS 16
#define RELAY_MAX_OUTPUTS 2
#define RELAY_FORGET_MS 90000
#define RELAY_KEY_LIFETIME_MS 180000
#define RELAY_MAX_MEMBERS 16
#define RELAY_MAX_PAIRS 32
#define RELAY_MAX_SOURCES 64
#define RELAY_INITS_PER_SOURCE 10
#define RELAY_INITS_TOTAL 1000
#define RELAY_MAX_OFFERS 4
#define RELAY_OFFER_MS 300000
#define RELAY_INVITE_MS 600000

struct relay_member {
    bool used;
    bool host;
    uint8_t public_key[RELAY_KEY_SIZE];
    uint64_t timestamp_seen;
};

struct relay_pair {
    bool used;
    uint8_t client[RELAY_KEY_SIZE];
    uint8_t host[RELAY_KEY_SIZE];
};

struct relay_endpoint {
    bool used;
    uint8_t public_key[RELAY_KEY_SIZE];
    bool reachable;
    struct sockaddr_in address;
    struct session current;
    struct session next;
    uint64_t last_seen;
};

struct relay_join {
    bool active;
    struct code code;
    uint64_t until;
    struct exchange exchange;
};

struct relay_offer {
    bool used;
    bool taken;
    uint32_t ticket;
    uint64_t until;
    uint8_t host[RELAY_KEY_SIZE];
    struct sockaddr_in client;
    uint8_t start[PACKET_EXCHANGE_SIZE];
};

struct relay_source {
    uint32_t address;
    unsigned inits;
};

struct relay_channel {
    bool used;
    uint32_t id;
    struct relay_endpoint *client;
    struct relay_endpoint *host;
};

struct relay_output {
    struct sockaddr_in to;
    size_t len;
    uint8_t data[PACKET_DATA_MAX_SIZE];
};

struct relay {
    struct noise_keypair identity;
    struct relay_member members[RELAY_MAX_MEMBERS];
    struct relay_pair pairs[RELAY_MAX_PAIRS];
    struct relay_endpoint endpoints[RELAY_MAX_ENDPOINTS];
    struct relay_channel channels[RELAY_MAX_CHANNELS];
    struct relay_source sources[RELAY_MAX_SOURCES];
    uint64_t rate_window;
    unsigned inits_total;
    struct relay_join join;
    struct relay_offer offers[RELAY_MAX_OFFERS];
    bool changed;
};

bool relay_add_member(struct relay *relay, const uint8_t *public_key, bool host);

void relay_invite(struct relay *relay, const struct code *code, uint64_t until);

bool relay_allow_pair(struct relay *relay, const uint8_t *client, const uint8_t *host);

bool relay_pair_allowed(const struct relay *relay, const uint8_t *client, const uint8_t *host);

struct relay_endpoint *relay_find(struct relay *relay, const uint8_t *public_key);

struct relay_endpoint *relay_register(struct relay *relay, const uint8_t *public_key);

struct relay_channel *relay_find_channel(struct relay *relay, uint32_t id);

struct relay_channel *relay_open_channel(struct relay *relay, struct relay_endpoint *client,
                                         struct relay_endpoint *host);

size_t relay_handle(struct relay *relay, const uint8_t *data, size_t len,
                    const struct sockaddr_in *from, uint64_t now, struct relay_output *out);

size_t relay_expire(struct relay *relay, uint64_t now, struct relay_output *out);

#endif
