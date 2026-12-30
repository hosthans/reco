#include "quiet.h"
#include "seeded.h"
#include "storm.h"

#include "core/crypto/session.h"

#include <sodium.h>
#include <stdlib.h>
#include <string.h>

#define STORM_SEEDS 40
#define STORM_STEPS 1500

static uint8_t from_generator(void *context) {
    uint64_t *state = context;
    *state = *state * 6364136223846793005u + 1442695040888963407u;
    return (uint8_t)(*state >> 56);
}

static void test_hostile_network(uint32_t first, uint32_t count, uint32_t steps) {
    static struct storm storm;
    unsigned long arrived = 0;
    unsigned long fates = 0;
    unsigned restarts = 0;
    for (uint32_t seed = first; seed < first + count; seed++) {
        reseed(seed);
        uint64_t generator = seed * 0x9e3779b97f4a7c15u + 1;
        int saved = hide_log();
        storm_start(&storm, from_generator, &generator);
        for (uint32_t i = 0; i < steps; i++) {
            storm_step(&storm);
        }
        for (size_t fate = 1; fate < STORM_FATES; fate++) {
            fates += storm.fates[fate];
        }
        bool recovered = storm_recovers(&storm);
        show_log(saved);
        arrived += storm.arrived[0] + storm.arrived[1];
        restarts += storm.restarts;
        if (storm.broken != NULL || !recovered) {
            printf("storm seed %u: %s\n", seed,
                   storm.broken != NULL ? storm.broken : "the tunnel does not come back");
        }
        CHECK(storm.broken == NULL);
        CHECK(recovered);
    }
    printf("test_attack_network: %u storms, %lu attacked packets, %lu inner packets arrived, "
           "%u restarts of the client\n",
           count, fates, arrived, restarts);
    CHECK(arrived > 0);
}

static void test_replay_window_against_a_model(void) {
    struct noise_keys ours = {.send = {1}, .receive = {2}};
    struct noise_keys theirs = {.send = {2}, .receive = {1}};
    static struct session sender;
    static struct session receiver;
    session_start(&sender, &ours, 1, 7, 0);
    session_start(&receiver, &theirs, 1, 7, 0);

    enum { PACKETS = 12000, SIZE = PACKET_DATA_MIN_SIZE };
    static uint8_t packets[PACKETS][SIZE];
    static bool seen[PACKETS];
    for (size_t i = 0; i < PACKETS; i++) {
        size_t len = 0;
        CHECK(session_seal(&sender, NULL, 0, packets[i], SIZE, &len) == RECO_OK);
    }

    uint64_t generator = 12345;
    uint64_t highest = 0;
    size_t front = 0;
    size_t wrong = 0;
    for (size_t i = 0; i < 200000; i++) {
        size_t kind = from_generator(&generator) % 8u;
        size_t number = (size_t)from_generator(&generator) << 8;
        number |= from_generator(&generator);
        if (kind == 0) {
            front += number % (3 * SESSION_WINDOW_SIZE / 2);
        } else {
            front += number % 2;
        }
        front = front < PACKETS ? front : PACKETS - 1;
        size_t back = number % (SESSION_WINDOW_SIZE + 64);
        size_t pick = kind < 4 ? front : front - (back < front ? back : front);

        uint8_t plain[SIZE];
        size_t len = 0;
        bool accepted =
            session_open(&receiver, packets[pick], SIZE, plain, sizeof plain, &len) == RECO_OK;
        bool allowed = !seen[pick] && (pick > highest || highest - pick < SESSION_WINDOW_SIZE);
        wrong += accepted != allowed ? 1u : 0u;
        if (accepted) {
            seen[pick] = true;
            highest = pick > highest ? pick : highest;
        }
    }
    CHECK(wrong == 0);
}

static void connect_world(struct world *world) {
    *world = make_world(CLIENT_SEED, 0);
    run(world, 2000);
    CHECK(world->client.connected && world->host.connected);
}

static void test_only_the_relay_may_talk_to_an_endpoint(void) {
    static struct world world;
    connect_world(&world);
    struct sockaddr_in wrong_port = address(2000);
    struct sockaddr_in wrong_ip = world.relay_address;
    wrong_ip.sin_addr.s_addr = htonl(INADDR_LOOPBACK + 1);
    const struct sockaddr_in *sources[] = {&wrong_port, &wrong_ip, &world.client_address,
                                           &world.host_address};
    static const uint8_t payload[64] = MARKER " test traffic";
    struct endpoint_output fresh;
    CHECK(session_seal(&world.host.current, payload, sizeof payload, fresh.data, sizeof fresh.data,
                       &fresh.len) == RECO_OK);
    struct endpoint before = world.client;
    struct endpoint_output out;
    for (size_t i = 0; i < sizeof sources / sizeof *sources; i++) {
        CHECK(endpoint_handle(&world.client, fresh.data, fresh.len, sources[i], world.now, &out) ==
              0);
        CHECK(memcmp(&before, &world.client, sizeof before) == 0);
    }
    CHECK(endpoint_handle(&world.client, fresh.data, fresh.len, &world.relay_address, world.now,
                          &out) == 1);
}

static void test_a_stranger_cannot_use_a_channel(void) {
    static struct world world;
    connect_world(&world);
    struct sockaddr_in stranger = address(2000);
    for (uint8_t type = PACKET_TUNNEL_INIT; type <= PACKET_DATA; type++) {
        const struct relay_output *seen = &world.recorded[type];
        struct relay_output out[RELAY_MAX_OUTPUTS];
        CHECK(seen->len != 0);
        CHECK(relay_handle(&world.relay, seen->data, seen->len, &stranger, world.now, out) == 0);
    }
}

static void test_a_stranger_with_the_channel_cannot_start_a_tunnel(void) {
    static struct world world;
    connect_world(&world);
    struct noise_keypair stranger = keypair(STRANGER_SEED);
    uint8_t prologue[SESSION_PROLOGUE_SIZE];
    session_prologue(prologue, SESSION_LAYER_TUNNEL, 77, world.host.channel);
    uint8_t payload[SESSION_TIMESTAMP_SIZE];
    write_u64(payload, UINT64_C(1) << 50);
    struct packet_header header = {
        .type = PACKET_TUNNEL_INIT, .key_id = 77, .channel = world.host.channel};
    uint8_t packet[PACKET_INIT_SIZE] = {0};
    struct noise_handshake handshake;
    CHECK(packet_write_header(&header, packet, sizeof packet) == RECO_OK);
    CHECK(noise_start_initiator(&handshake, &stranger, world.host.identity.public_key, prologue,
                                sizeof prologue) == RECO_OK);
    CHECK(noise_write_init(&handshake, payload, sizeof payload, packet + PACKET_HEADER_SIZE,
                           sizeof packet - PACKET_HEADER_SIZE) == RECO_OK);
    struct endpoint_output out;
    CHECK(endpoint_handle(&world.host, packet, sizeof packet, &world.relay_address, world.now,
                          &out) == 0);
    CHECK(!world.host.next.active);
}

static void test_a_flood_of_junk_changes_nothing(void) {
    static struct world world;
    connect_world(&world);
    static struct relay relay_before;
    static struct endpoint host_before;
    relay_before = world.relay;
    host_before = world.host;
    uint64_t generator = 99;
    int saved = hide_log();
    size_t to_strangers = 0;
    size_t from_strangers = 0;
    for (size_t i = 0; i < 200000; i++) {
        uint8_t junk[2048];
        randombytes_buf(junk, sizeof junk);
        size_t len = (size_t)from_generator(&generator) << 8;
        len = (len | from_generator(&generator)) % (i % 10 == 0 ? sizeof junk : 200u);
        if (len >= PACKET_HEADER_SIZE && i % 3 != 0) {
            junk[0] = (uint8_t)(1 + i % 13);
            junk[1] = PACKET_VERSION;
        }
        struct sockaddr_in stranger = address((uint16_t)(1000 + i % 60000));
        stranger.sin_addr.s_addr = htonl(0x0a000000u + (uint32_t)i);
        struct relay_output out[RELAY_MAX_OUTPUTS];
        size_t count = relay_handle(&world.relay, junk, len, &stranger, world.now, out);
        from_strangers += len;
        for (size_t k = 0; k < count; k++) {
            to_strangers += out[k].len;
        }
        struct endpoint_output answer;
        CHECK(endpoint_handle(&world.host, junk, len, &world.relay_address, world.now, &answer) ==
              0);
    }
    show_log(saved);
    CHECK(to_strangers < from_strangers / 4);
    CHECK(memcmp(relay_before.members, world.relay.members, sizeof relay_before.members) == 0);
    CHECK(memcmp(relay_before.pairs, world.relay.pairs, sizeof relay_before.pairs) == 0);
    CHECK(memcmp(relay_before.endpoints, world.relay.endpoints, sizeof relay_before.endpoints) ==
          0);
    CHECK(memcmp(&host_before, &world.host, sizeof host_before) == 0);
    world.now += 1000;
    run(&world, 20000);
    CHECK(world.client.connected && world.host.connected);
}

static void test_the_relay_cannot_guess_the_code_of_a_connection(void) {
    static struct world world;
    connect_world(&world);
    struct access access = {0};
    unsigned guesses = 0;
    access_new_keys(&world.host.access);
    for (uint32_t channel = 1; channel < 100; channel++) {
        struct access_message hello;
        struct access_message reply;
        access_hello(&access, channel, &hello);
        enum access_result result = access_host(&world.host.access, channel + 1000, world.now,
                                                hello.data, hello.len, &reply);
        for (unsigned attempt = 0; attempt < 20 && result == ACCESS_REPLY; attempt++) {
            struct access_message guess = {.len = 2 + ACCESS_CODE_DIGITS,
                                           .data = {0, ACCESS_CODE, 'x', 'x', 'x', 'x', 'x', 'x'}};
            result = access_host(&world.host.access, channel + 1000, world.now, guess.data,
                                 guess.len, &reply);
            guesses++;
        }
        access_new_keys(&world.host.access);
    }
    CHECK(guesses == ACCESS_MAX_FAILURES);
}

static void test_points_of_small_order_are_refused(void) {
    static const uint8_t points[][NOISE_KEY_SIZE] = {
        {0},
        {1},
        {0xe0, 0xeb, 0x7a, 0x7c, 0x3b, 0x41, 0xb8, 0xae, 0x16, 0x56, 0xe3,
         0xfa, 0xf1, 0x9f, 0xc4, 0x6a, 0xda, 0x09, 0x8d, 0xeb, 0x9c, 0x32,
         0xb1, 0xfd, 0x86, 0x62, 0x05, 0x16, 0x5f, 0x49, 0xb8, 0x00},
        {0x5f, 0x9c, 0x95, 0xbc, 0xa3, 0x50, 0x8c, 0x24, 0xb1, 0xd0, 0xb1,
         0x55, 0x9c, 0x83, 0xef, 0x5b, 0x04, 0x44, 0x5c, 0xc4, 0x58, 0x1c,
         0x8e, 0x86, 0xd8, 0x22, 0x4e, 0xdd, 0xd0, 0x9f, 0x11, 0x57},
    };
    struct noise_keypair relay = keypair(RELAY_SEED);
    for (size_t i = 0; i < sizeof points / sizeof *points; i++) {
        uint8_t message[PACKET_INIT_SIZE - PACKET_HEADER_SIZE] = {0};
        memcpy(message, points[i], NOISE_KEY_SIZE);
        struct noise_handshake handshake;
        uint8_t payload[SESSION_TIMESTAMP_SIZE];
        CHECK(noise_start_responder(&handshake, &relay, NULL, 0) == RECO_OK);
        CHECK(noise_read_init(&handshake, message, sizeof message, payload, sizeof payload) ==
              RECO_ERR_MALFORMED);
    }
    for (size_t i = 0; i < 2; i++) {
        uint8_t share[CPACE_SHARE_SIZE];
        memset(share, i == 0 ? 0x00 : 0xff, sizeof share);
        struct code code = {.ticket = 5, .secret = "K7QM4TXR"};
        static struct exchange client;
        static struct exchange host;
        exchange_wipe(&client);
        exchange_wipe(&host);
        CHECK(exchange_start(&client, EXCHANGE_PAIR, &code, relay.public_key) == RECO_OK);
        uint8_t start[PACKET_EXCHANGE_SIZE];
        memcpy(start, client.start, sizeof start);
        memcpy(start + PACKET_HEADER_SIZE + CPACE_SID_SIZE, share, sizeof share);
        CHECK(exchange_answer(&host, EXCHANGE_PAIR, &code, relay.public_key, relay.public_key,
                              start) != RECO_OK);
        uint8_t reply[PACKET_EXCHANGE_SIZE] = {PACKET_PAIR_REPLY, PACKET_VERSION};
        write_u32(reply + 4, code.ticket);
        memcpy(reply + PACKET_HEADER_SIZE, share, sizeof share);
        CHECK(exchange_accept_reply(&client, reply) != RECO_OK);
    }
}

static void test_the_relay_cannot_slip_in_its_own_keys(void) {
    struct noise_keypair client = keypair(CLIENT_SEED);
    struct noise_keypair host = keypair(HOST_SEED);
    struct noise_keypair relay = keypair(RELAY_SEED);
    struct noise_keypair evil = keypair(STRANGER_SEED);
    const struct code code = {.ticket = 5, .secret = "K7QM4TXR"};
    const struct code guess = {.ticket = 5, .secret = "K7QM4TXS"};
    static struct exchange a;
    static struct exchange b;

    CHECK(exchange_start(&a, EXCHANGE_PAIR, &code, client.public_key) == RECO_OK);
    CHECK(exchange_answer(&b, EXCHANGE_PAIR, &guess, evil.public_key, evil.public_key, a.start) ==
          RECO_OK);
    CHECK(exchange_accept_reply(&a, b.reply) == RECO_ERR_MALFORMED);
    CHECK(exchange_accept_reply(&a, b.reply) != RECO_OK);

    exchange_wipe(&a);
    exchange_wipe(&b);
    CHECK(exchange_start(&a, EXCHANGE_PAIR, &code, client.public_key) == RECO_OK);
    uint8_t start[PACKET_EXCHANGE_SIZE];
    memcpy(start, a.start, sizeof start);
    memcpy(start + PACKET_HEADER_SIZE + CPACE_SID_SIZE + CPACE_SHARE_SIZE, evil.public_key,
           EXCHANGE_KEY_SIZE);
    CHECK(exchange_answer(&b, EXCHANGE_PAIR, &code, host.public_key, relay.public_key, start) ==
          RECO_OK);
    CHECK(exchange_accept_reply(&a, b.reply) == RECO_ERR_MALFORMED);

    exchange_wipe(&a);
    exchange_wipe(&b);
    CHECK(exchange_start(&a, EXCHANGE_PAIR, &code, client.public_key) == RECO_OK);
    CHECK(exchange_answer(&b, EXCHANGE_PAIR, &code, host.public_key, relay.public_key, a.start) ==
          RECO_OK);
    uint8_t reply[PACKET_EXCHANGE_SIZE];
    for (size_t at = PACKET_EXCHANGE_SIZE - CPACE_TAG_SIZE - 2 * EXCHANGE_KEY_SIZE;
         at < PACKET_EXCHANGE_SIZE - CPACE_TAG_SIZE; at += EXCHANGE_KEY_SIZE) {
        static struct exchange copy;
        copy = a;
        memcpy(reply, b.reply, sizeof reply);
        memcpy(reply + at, evil.public_key, EXCHANGE_KEY_SIZE);
        CHECK(exchange_accept_reply(&copy, reply) == RECO_ERR_MALFORMED);
    }
}

int main(int argc, char **argv) {
    CHECK(seeded_install());
    CHECK(reco_init() == RECO_OK);
    if (argc == 4) {
        test_hostile_network((uint32_t)strtoul(argv[1], NULL, 10),
                             (uint32_t)strtoul(argv[2], NULL, 10),
                             (uint32_t)strtoul(argv[3], NULL, 10));
        return TEST_RESULT();
    }
    test_replay_window_against_a_model();
    test_only_the_relay_may_talk_to_an_endpoint();
    test_a_stranger_cannot_use_a_channel();
    test_a_stranger_with_the_channel_cannot_start_a_tunnel();
    test_a_flood_of_junk_changes_nothing();
    test_the_relay_cannot_guess_the_code_of_a_connection();
    test_points_of_small_order_are_refused();
    test_the_relay_cannot_slip_in_its_own_keys();
    test_hostile_network(1, STORM_SEEDS, STORM_STEPS);
    return TEST_RESULT();
}
