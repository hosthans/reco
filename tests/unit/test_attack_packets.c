#include "quiet.h"
#include "seeded.h"
#include "world.h"

#include "relay/internal.h"

#include <sodium.h>
#include <stdlib.h>
#include <string.h>

#define TYPES 14
#define EXTRA_BYTES 600

enum direction { TO_RELAY, TO_ENDPOINT, DIRECTIONS };

enum effect { TRUST = 1, SESSION = 2, PAIRING = 4 };

struct specimen {
    bool used;
    size_t len;
    uint8_t data[PACKET_DATA_MAX_SIZE];
    uint64_t now;
    struct sockaddr_in from;
    struct endpoint *endpoint;
    struct endpoint endpoint_before;
    struct relay relay_before;
};

static struct world world;
static struct specimen specimens[DIRECTIONS][TYPES];

static const struct code invite = {.ticket = 4711, .secret = "K7QM4TXR"};

static struct specimen *new_specimen(enum direction direction, const uint8_t *data, size_t len) {
    if (len == 0 || data[0] >= TYPES || specimens[direction][data[0]].used) {
        return NULL;
    }
    struct specimen *specimen = &specimens[direction][data[0]];
    specimen->used = true;
    specimen->len = len;
    memcpy(specimen->data, data, len);
    specimen->now = world.now;
    return specimen;
}

static void record_upload(struct world *w, const struct endpoint *from,
                          const struct endpoint_output *packet) {
    struct specimen *specimen = new_specimen(TO_RELAY, packet->data, packet->len);
    if (specimen != NULL) {
        specimen->from = from == &w->client ? w->client_address : w->host_address;
        specimen->relay_before = w->relay;
    }
}

static void record_download(struct world *w, struct relay_output *packet) {
    struct specimen *specimen = new_specimen(TO_ENDPOINT, packet->data, packet->len);
    if (specimen != NULL) {
        specimen->from = w->relay_address;
        specimen->endpoint =
            packet->to.sin_port == w->client_address.sin_port ? &w->client : &w->host;
        specimen->endpoint_before = *specimen->endpoint;
    }
}

static void record_all_types(void) {
    world = make_world(CLIENT_SEED, 0);
    memset(world.relay.members, 0, sizeof world.relay.members);
    memset(world.relay.pairs, 0, sizeof world.relay.pairs);
    memset(world.host.relay_key, 0, NOISE_KEY_SIZE);
    memset(world.host.peer, 0, NOISE_KEY_SIZE);
    world.client.state = ENDPOINT_CLOSED;
    world.upload = record_upload;
    world.tamper = record_download;

    relay_invite(&world.relay, &invite, world.now + RELAY_INVITE_MS);
    endpoint_start_join(&world.host, &invite);
    world.relay.free_inits = RELAY_FREE_INITS;
    world.relay.rate_window = world.now;
    run(&world, 12000);
    endpoint_start_offer(&world.host);
    run(&world, 2000);

    struct code code = world.host.pairing.code;
    world.client = (struct endpoint){.relay = world.relay_address,
                                     .identity = keypair(CLIENT_SEED),
                                     .client = true,
                                     .wall_offset = 1000000};
    endpoint_start_pair(&world.client, &code);
    run(&world, 30000);
    CHECK(world.client.connected && world.host.connected);
}

struct outcome {
    unsigned effects;
    bool disturbed;
    size_t sent;
    bool forwarded_unchanged;
};

static bool same(const void *a, const void *b, size_t len) {
    return memcmp(a, b, len) == 0;
}

#define SAME(field) same(&before->field, &after->field, sizeof before->field)

static unsigned relay_effects(const struct relay *before, const struct relay *after) {
    unsigned effects = 0;
    if (!SAME(members) || !SAME(pairs)) {
        effects |= TRUST;
    }
    if (!SAME(endpoints) || !SAME(channels[0].id) || !SAME(channels[0].used)) {
        effects |= SESSION;
    }
    if (!SAME(join) || !SAME(offers)) {
        effects |= PAIRING;
    }
    return effects;
}

static unsigned endpoint_effects(const struct endpoint *before, const struct endpoint *after) {
    unsigned effects = 0;
    if (!SAME(peer) || !SAME(relay_key) || !SAME(pairing.candidate)) {
        effects |= TRUST;
    }
    if (!SAME(current.keys) || !SAME(next.keys) || !SAME(hop.keys) || !SAME(access.verified) ||
        !SAME(inbound_len) || !SAME(answers)) {
        effects |= SESSION;
    }
    if (!SAME(pairing.failures) || !SAME(pairing.exchange) || !SAME(state)) {
        effects |= PAIRING;
    }
    return effects;
}

static struct outcome deliver(enum direction direction, const struct specimen *target,
                              const uint8_t *data, size_t len) {
    struct outcome outcome = {0};
    if (direction == TO_RELAY) {
        static struct relay before;
        struct relay_output out[RELAY_MAX_OUTPUTS];
        world.relay = target->relay_before;
        before = world.relay;
        size_t count = relay_handle(&world.relay, data, len, &target->from, target->now, out);
        for (size_t i = 0; i < count; i++) {
            outcome.sent += out[i].len;
        }
        outcome.forwarded_unchanged = count == 1 && out[0].len == len &&
                                      memcmp(out[0].data, data, len) == 0 &&
                                      !relay_same_address(&out[0].to, &target->from);
        outcome.effects = relay_effects(&before, &world.relay);
    } else {
        static struct endpoint before;
        struct endpoint_output out;
        *target->endpoint = target->endpoint_before;
        before = *target->endpoint;
        if (endpoint_handle(target->endpoint, data, len, &target->from, target->now, &out) == 1) {
            outcome.sent = out.len;
        }
        outcome.effects = endpoint_effects(&before, target->endpoint);
        outcome.disturbed = memcmp(&before, target->endpoint, sizeof before) != 0;
    }
    return outcome;
}

struct accepted {
    enum direction direction;
    uint8_t type;
    unsigned effect;
    size_t first;
    size_t last;
};

static const struct accepted accepted[] = {
    {TO_RELAY, PACKET_REGISTER_INIT, SESSION, 8, 15},
    {TO_RELAY, PACKET_JOIN_START, PAIRING, 2, 3},
    {TO_RELAY, PACKET_JOIN_START, PAIRING, 8, PACKET_EXCHANGE_SIZE - 1},
    {TO_RELAY, PACKET_JOIN_CONFIRM, TRUST | PAIRING, 2, 3},
    {TO_RELAY, PACKET_PAIR_START, PAIRING, 2, 3},
    {TO_RELAY, PACKET_PAIR_START, PAIRING, 8, PACKET_EXCHANGE_SIZE - 1},
    {TO_ENDPOINT, PACKET_JOIN_REPLY, TRUST, 2, 3},
    {TO_ENDPOINT, PACKET_PAIR_REPLY, TRUST, 2, 3},
    {TO_ENDPOINT, PACKET_PAIR_CONFIRM, TRUST, 2, 3},
};

static bool is_accepted(enum direction direction, uint8_t type, unsigned effect, size_t byte) {
    for (size_t i = 0; i < sizeof accepted / sizeof *accepted; i++) {
        const struct accepted *entry = &accepted[i];
        if (entry->direction == direction && entry->type == type &&
            (effect & ~entry->effect) == 0 && byte >= entry->first && byte <= entry->last) {
            return true;
        }
    }
    return false;
}

static unsigned long mutants;

static void test_every_bit_flip(enum direction direction, const struct specimen *specimen) {
    uint8_t type = specimen->data[0];
    for (size_t byte = 0; byte < specimen->len; byte++) {
        unsigned effects = 0;
        for (unsigned bit = 0; bit < 8; bit++) {
            uint8_t data[PACKET_DATA_MAX_SIZE];
            memcpy(data, specimen->data, specimen->len);
            data[byte] ^= (uint8_t)(1u << bit);
            effects |= deliver(direction, specimen, data, specimen->len).effects;
            mutants++;
        }
        if (direction == TO_ENDPOINT) {
            effects &= ~(unsigned)PAIRING;
        }
        if (effects != 0 && !is_accepted(direction, type, effects, byte)) {
            fprintf(stderr, "%s type %u: flipping byte %zu has effect %u\n",
                    direction == TO_RELAY ? "to relay" : "to endpoint", type, byte, effects);
            CHECK(false);
        }
    }
}

static void test_every_length(enum direction direction, const struct specimen *specimen) {
    uint8_t type = specimen->data[0];
    bool tunnel = type == PACKET_DATA;
    for (size_t len = 0; len <= specimen->len + EXTRA_BYTES && len <= 2048; len++) {
        if (len == specimen->len) {
            continue;
        }
        uint8_t data[2048] = {0};
        randombytes_buf(data, sizeof data);
        memcpy(data, specimen->data, len < specimen->len ? len : specimen->len);
        struct outcome outcome = deliver(direction, specimen, data, len);
        mutants++;
        CHECK(outcome.effects == 0);
        CHECK(!outcome.disturbed);
        if (direction == TO_RELAY && tunnel) {
            CHECK(outcome.sent == 0 || outcome.forwarded_unchanged);
        } else {
            CHECK(outcome.sent == 0);
        }
    }
}

static void test_genuine_packet_is_alive(enum direction direction,
                                         const struct specimen *specimen) {
    struct outcome outcome = deliver(direction, specimen, specimen->data, specimen->len);
    bool alive = outcome.effects != 0 || outcome.sent != 0 || outcome.disturbed;
    if (!alive) {
        fprintf(stderr, "direction %d type %u: the recorded packet does nothing\n", direction,
                specimen->data[0]);
    }
    CHECK(alive);
}

static void test_wrong_recipient(enum direction direction, const struct specimen *specimen) {
    for (int other = 0; other < DIRECTIONS; other++) {
        for (int type = 0; type < TYPES; type++) {
            const struct specimen *target = &specimens[other][type];
            if (!target->used || (other == (int)direction && type == specimen->data[0]) ||
                (other == TO_ENDPOINT && direction == TO_ENDPOINT &&
                 target->endpoint == specimen->endpoint) ||
                (target->len == specimen->len &&
                 memcmp(target->data, specimen->data, specimen->len) == 0)) {
                continue;
            }
            struct outcome outcome =
                deliver((enum direction)other, target, specimen->data, specimen->len);
            unsigned forbidden = TRUST | (other == TO_ENDPOINT ? SESSION : 0u);
            if ((outcome.effects & forbidden) != 0) {
                fprintf(stderr, "packet of direction %d type %u has an effect on %d type %d\n",
                        direction, specimen->data[0], other, type);
            }
            CHECK((outcome.effects & forbidden) == 0);
            mutants++;
        }
    }
}

static void test_answers_are_not_larger_than_questions(enum direction direction,
                                                       const struct specimen *specimen) {
    if (direction != TO_RELAY) {
        return;
    }
    struct specimen copy = *specimen;
    copy.from = address(999);
    struct outcome outcome = deliver(TO_RELAY, &copy, copy.data, copy.len);
    CHECK(outcome.sent <= copy.len);
}

int main(int argc, char **argv) {
    CHECK(seeded_install());
    reseed(argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 10) : 1);
    CHECK(reco_init() == RECO_OK);
    int saved = hide_log();
    record_all_types();
    static const uint8_t to_relay_types[] = {1, 3, 4, 5, 6, 7, 9, 10, 11, 12};
    static const uint8_t to_endpoint_types[] = {2, 3, 4, 5, 6, 8, 10, 11, 12, 13};
    for (size_t i = 0; i < sizeof to_relay_types; i++) {
        CHECK(specimens[TO_RELAY][to_relay_types[i]].used);
    }
    for (size_t i = 0; i < sizeof to_endpoint_types; i++) {
        CHECK(specimens[TO_ENDPOINT][to_endpoint_types[i]].used);
    }
    for (int direction = 0; direction < DIRECTIONS; direction++) {
        for (int type = 0; type < TYPES; type++) {
            const struct specimen *specimen = &specimens[direction][type];
            if (!specimen->used) {
                continue;
            }
            test_genuine_packet_is_alive((enum direction)direction, specimen);
            test_every_bit_flip((enum direction)direction, specimen);
            test_every_length((enum direction)direction, specimen);
            test_wrong_recipient((enum direction)direction, specimen);
            test_answers_are_not_larger_than_questions((enum direction)direction, specimen);
        }
    }
    show_log(saved);
    if (checks_failed != 0) {
        printf("run with RECO_TEST_LOG=1 to see which packets\n");
    }
    printf("test_attack_packets: %lu forged packets\n", mutants);
    return TEST_RESULT();
}
