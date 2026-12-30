#ifndef RECO_TEST_STORM_H
#define RECO_TEST_STORM_H

#include "world.h"

#include "core/wire/bytes.h"

#define STORM_IN_FLIGHT 64
#define STORM_HISTORY 32
#define STORM_SENT 4096
#define STORM_INNER_SIZE 64
#define ATTACKER_PORT 6666

enum storm_fate {
    STORM_DELIVER,
    STORM_DROP,
    STORM_DUPLICATE,
    STORM_FLIP,
    STORM_CUT,
    STORM_GROW,
    STORM_REPLAY,
    STORM_SPOOF,
    STORM_REDIRECT,
    STORM_JUNK,
    STORM_FATES
};

typedef uint8_t (*storm_source)(void *context);

struct storm_packet {
    bool used;
    bool to_relay;
    struct sockaddr_in from;
    struct sockaddr_in to;
    size_t len;
    uint8_t data[PACKET_DATA_MAX_SIZE + 64];
};

struct storm {
    struct world world;
    storm_source source;
    void *context;
    bool calm;
    struct storm_packet flight[STORM_IN_FLIGHT];
    struct storm_packet history[STORM_HISTORY];
    size_t history_count;
    uint32_t sent[2];
    bool delivered[2][STORM_SENT];
    unsigned long arrived[2];
    unsigned long fates[STORM_FATES];
    unsigned restarts;
    const char *broken;
};

static inline uint32_t storm_number(struct storm *storm, uint32_t below) {
    uint32_t value = (uint32_t)storm->source(storm->context) << 8;
    value |= storm->source(storm->context);
    return value % below;
}

static inline void storm_require(struct storm *storm, bool holds, const char *what) {
    if (!holds && storm->broken == NULL) {
        storm->broken = what;
    }
}

static inline bool storm_same_key(const uint8_t *a, const uint8_t *b) {
    return memcmp(a, b, NOISE_KEY_SIZE) == 0;
}

static inline void storm_send(struct storm *storm, bool to_relay, const struct sockaddr_in *from,
                              const struct sockaddr_in *to, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < STORM_IN_FLIGHT; i++) {
        struct storm_packet *packet = &storm->flight[i];
        if (!packet->used) {
            *packet = (struct storm_packet){
                .used = true, .to_relay = to_relay, .from = *from, .to = *to, .len = len};
            memcpy(packet->data, data, len);
            return;
        }
    }
}

static inline void storm_from_endpoint(struct storm *storm, const struct endpoint *from,
                                       const struct endpoint_output *out) {
    struct world *world = &storm->world;
    const struct sockaddr_in *source =
        from == &world->client ? &world->client_address : &world->host_address;
    for (size_t at = 0; at + sizeof MARKER - 1 <= out->len; at++) {
        storm_require(storm, memcmp(out->data + at, MARKER, sizeof MARKER - 1) != 0,
                      "content is readable on the network");
    }
    storm_send(storm, true, source, &world->relay_address, out->data, out->len);
}

static inline void storm_from_relay(struct storm *storm, const struct relay_output *out,
                                    size_t count) {
    for (size_t i = 0; i < count; i++) {
        storm_send(storm, false, &storm->world.relay_address, &out[i].to, out[i].data, out[i].len);
    }
}

static inline void storm_inner(const struct storm *storm, size_t side, uint32_t number,
                               uint8_t *packet) {
    memset(packet, 0, STORM_INNER_SIZE);
    packet[0] = 0x45;
    packet[3] = STORM_INNER_SIZE;
    packet[9] = 6;
    packet[33] = 0x10;
    const struct endpoint *sender = side == 0 ? &storm->world.client : &storm->world.host;
    memcpy(packet + 12, &sender->own_address.s_addr, 4);
    memcpy(packet + 16, &sender->peer_address.s_addr, 4);
    write_u32(packet + 36, number);
    memcpy(packet + 40, MARKER, sizeof MARKER - 1);
}

static inline void storm_received(struct storm *storm, struct endpoint *endpoint) {
    if (endpoint->inbound_len == 0) {
        return;
    }
    size_t side = endpoint == &storm->world.client ? 1 : 0;
    uint32_t number = read_u32(endpoint->inbound + 36);
    uint8_t expected[STORM_INNER_SIZE];
    storm_inner(storm, side, number, expected);
    bool known = endpoint->inbound_len == STORM_INNER_SIZE && number < storm->sent[side] &&
                 number < STORM_SENT && memcmp(endpoint->inbound, expected, sizeof expected) == 0;
    storm_require(storm, known, "a packet arrived that the other side never sent");
    if (known) {
        storm_require(storm, !storm->delivered[side][number], "a packet arrived twice");
        storm->delivered[side][number] = true;
        storm->arrived[side]++;
    }
    endpoint->inbound_len = 0;
}

static inline void storm_arrive(struct storm *storm, const struct storm_packet *packet) {
    struct world *world = &storm->world;
    if (packet->to_relay) {
        struct relay_output out[RELAY_MAX_OUTPUTS];
        size_t count =
            relay_handle(&world->relay, packet->data, packet->len, &packet->from, world->now, out);
        for (size_t i = 0; i < count; i++) {
            if (out[i].to.sin_port == htons(ATTACKER_PORT) &&
                packet->from.sin_port == htons(ATTACKER_PORT)) {
                storm_require(storm, out[i].len <= packet->len, "the relay amplifies");
            }
        }
        storm_from_relay(storm, out, count);
        return;
    }
    struct endpoint *to = NULL;
    if (packet->to.sin_port == world->client_address.sin_port) {
        to = &world->client;
    } else if (packet->to.sin_port == world->host_address.sin_port) {
        to = &world->host;
    } else {
        return;
    }
    struct endpoint_output answer;
    if (endpoint_handle(to, packet->data, packet->len, &packet->from, world->now, &answer) == 1) {
        storm_from_endpoint(storm, to, &answer);
    }
    storm_received(storm, to);
}

static inline void storm_deliver_one(struct storm *storm) {
    size_t start = storm->calm ? 0 : storm_number(storm, STORM_IN_FLIGHT);
    struct storm_packet packet = {0};
    size_t found = STORM_IN_FLIGHT;
    for (size_t i = 0; i < STORM_IN_FLIGHT && found == STORM_IN_FLIGHT; i++) {
        if (storm->flight[(start + i) % STORM_IN_FLIGHT].used) {
            found = (start + i) % STORM_IN_FLIGHT;
        }
    }
    if (found == STORM_IN_FLIGHT) {
        return;
    }
    packet = storm->flight[found];
    storm->flight[found].used = false;
    storm->history[storm->history_count++ % STORM_HISTORY] = packet;

    enum storm_fate fate = STORM_DELIVER;
    if (!storm->calm && storm_number(storm, 100) < 45) {
        fate = (enum storm_fate)(1 + storm_number(storm, STORM_FATES - 1));
    }
    storm->fates[fate]++;
    struct sockaddr_in attacker = address(ATTACKER_PORT);
    switch (fate) {
    case STORM_DROP:
        return;
    case STORM_DUPLICATE:
        storm_arrive(storm, &packet);
        break;
    case STORM_FLIP:
        packet.data[storm_number(storm, (uint32_t)packet.len)] ^=
            (uint8_t)(1u << storm_number(storm, 8));
        break;
    case STORM_CUT:
        packet.len = storm_number(storm, (uint32_t)packet.len);
        break;
    case STORM_GROW: {
        size_t more = 1 + storm_number(storm, 64);
        for (size_t i = 0; i < more; i++) {
            packet.data[packet.len++] = storm->source(storm->context);
        }
        break;
    }
    case STORM_REPLAY: {
        size_t kept = storm->history_count < STORM_HISTORY ? storm->history_count : STORM_HISTORY;
        storm_arrive(storm, &packet);
        packet = storm->history[storm_number(storm, (uint32_t)kept)];
        break;
    }
    case STORM_SPOOF:
        packet.from = attacker;
        break;
    case STORM_REDIRECT:
        packet.to_relay = !packet.to_relay;
        packet.to = packet.to_relay ? storm->world.relay_address : packet.from;
        packet.from = packet.to_relay ? attacker : storm->world.relay_address;
        break;
    case STORM_JUNK:
        storm_arrive(storm, &packet);
        packet.len = 1 + storm_number(storm, 200);
        for (size_t i = 0; i < packet.len; i++) {
            packet.data[i] = storm->source(storm->context);
        }
        packet.data[0] %= 16;
        packet.data[1] = PACKET_VERSION;
        break;
    case STORM_DELIVER:
    case STORM_FATES:
        break;
    }
    storm_arrive(storm, &packet);
}

static inline void storm_check(struct storm *storm) {
    struct world *world = &storm->world;
    struct noise_keypair client = keypair(CLIENT_SEED);
    struct noise_keypair host = keypair(HOST_SEED);
    struct noise_keypair relay = keypair(RELAY_SEED);
    storm_require(storm, storm_same_key(world->client.peer, host.public_key),
                  "client peer changed");
    storm_require(storm, storm_same_key(world->host.peer, client.public_key), "host peer changed");
    storm_require(storm, storm_same_key(world->client.relay_key, relay.public_key),
                  "client relay key changed");
    storm_require(storm, storm_same_key(world->host.relay_key, relay.public_key),
                  "host relay key changed");
    size_t members = 0;
    size_t pairs = 0;
    for (size_t i = 0; i < RELAY_MAX_MEMBERS; i++) {
        members += world->relay.members[i].used ? 1u : 0u;
    }
    for (size_t i = 0; i < RELAY_MAX_PAIRS; i++) {
        pairs += world->relay.pairs[i].used ? 1u : 0u;
    }
    storm_require(storm, members == 2 && pairs == 1, "the lists of the relay changed");
    storm_require(storm, relay_pair_allowed(&world->relay, client.public_key, host.public_key),
                  "the pair was removed");
}

static inline struct endpoint storm_endpoint(const struct world *world, uint8_t seed) {
    struct endpoint result = {.relay = world->relay_address,
                              .identity = keypair(seed),
                              .client = seed == CLIENT_SEED,
                              .tunnel = true,
                              .wall_offset = 1000000 + world->now};
    memcpy(result.relay_key, world->relay.identity.public_key, NOISE_KEY_SIZE);
    memcpy(result.peer, keypair(seed == CLIENT_SEED ? HOST_SEED : CLIENT_SEED).public_key,
           NOISE_KEY_SIZE);
    result.own_address.s_addr = htonl(seed == CLIENT_SEED ? 0x0a4d0002 : 0x0a4d0001);
    result.peer_address.s_addr = htonl(seed == CLIENT_SEED ? 0x0a4d0001 : 0x0a4d0002);
    return result;
}

static inline void storm_start(struct storm *storm, storm_source source, void *context) {
    memset(storm, 0, sizeof *storm);
    storm->source = source;
    storm->context = context;
    storm->world = make_world(CLIENT_SEED, 0);
    storm->world.client = storm_endpoint(&storm->world, CLIENT_SEED);
    storm->world.host = storm_endpoint(&storm->world, HOST_SEED);
}

static inline void storm_step(struct storm *storm) {
    struct world *world = &storm->world;
    world->now += storm->calm ? 200 : 20 + storm_number(storm, 400);

    struct relay_output expired[RELAY_MAX_CHANNELS];
    storm_from_relay(storm, expired, relay_expire(&world->relay, world->now, expired));

    struct endpoint *endpoints[] = {&world->client, &world->host};
    for (size_t side = 0; side < 2; side++) {
        struct endpoint *endpoint = endpoints[side];
        struct endpoint_output out;
        if (endpoint_tick(endpoint, world->now, &out) == 1) {
            storm_from_endpoint(storm, endpoint, &out);
        }
        uint8_t inner[STORM_INNER_SIZE];
        if (storm->sent[side] < STORM_SENT) {
            storm_inner(storm, side, storm->sent[side], inner);
            if (endpoint_send_packet(endpoint, inner, sizeof inner, world->now, &out) == 1) {
                storm->sent[side]++;
                storm_from_endpoint(storm, endpoint, &out);
            }
        }
    }
    struct endpoint_output typed;
    if (world->client.access.code_needed &&
        endpoint_enter_code(&world->client, world->host.access.code, world->now, &typed) == 1) {
        storm_from_endpoint(storm, &world->client, &typed);
    }

    size_t rounds = storm->calm ? STORM_IN_FLIGHT : 1 + storm_number(storm, 8);
    for (size_t i = 0; i < rounds; i++) {
        storm_deliver_one(storm);
    }
    storm_check(storm);

    if (world->client.state == ENDPOINT_CLOSED) {
        world->client = storm_endpoint(world, CLIENT_SEED);
        storm->restarts++;
    }
}

static inline bool storm_recovers(struct storm *storm) {
    storm->calm = true;
    unsigned long before_client = storm->arrived[0];
    unsigned long before_host = storm->arrived[1];
    for (int i = 0; i < 3000; i++) {
        storm_step(storm);
        if (i > 100 && storm->arrived[0] > before_client + 10 &&
            storm->arrived[1] > before_host + 10) {
            return true;
        }
    }
    return false;
}

#endif
