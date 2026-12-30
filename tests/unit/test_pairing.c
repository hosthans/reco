#include "world.h"

#include "core/wire/control.h"

#include <sodium.h>
#include <string.h>

static const struct code invite = {.ticket = 4711, .secret = "K7QM4TXR"};

static void set_up(struct world *world) {
    *world = make_world(CLIENT_SEED, 0);
    memset(world->relay.members, 0, sizeof world->relay.members);
    memset(world->relay.pairs, 0, sizeof world->relay.pairs);
    memset(world->client.relay_key, 0, NOISE_KEY_SIZE);
    memset(world->client.peer, 0, NOISE_KEY_SIZE);
    memset(world->host.relay_key, 0, NOISE_KEY_SIZE);
    memset(world->host.peer, 0, NOISE_KEY_SIZE);
    world->client.state = ENDPOINT_CLOSED;
}

static void join(struct world *world, const struct code *code) {
    relay_invite(&world->relay, &invite, world->now + RELAY_INVITE_MS);
    endpoint_start_join(&world->host, code);
    run(world, 8000);
}

static struct code pair_code(const struct world *world) {
    return world->host.pairing.code;
}

static void offering_host(struct world *world) {
    set_up(world);
    join(world, &invite);
    endpoint_start_offer(&world->host);
    run(world, 2000);
    CHECK(world->host.pairing.code.ticket != 0);
}

static void connect_new_client(struct world *world, const struct code *code) {
    world->client = (struct endpoint){.relay = world->relay_address,
                                      .identity = keypair(CLIENT_SEED),
                                      .client = true,
                                      .wall_offset = 1000000};
    endpoint_start_pair(&world->client, code);
}

static void test_join(void) {
    struct world world;
    set_up(&world);
    join(&world, &invite);
    CHECK(world.host.state == ENDPOINT_REGISTERED);
    CHECK(world.host.changed);
    CHECK(memcmp(world.host.relay_key, world.relay.identity.public_key, NOISE_KEY_SIZE) == 0);
    CHECK(world.relay.changed);
    CHECK(!world.relay.join.active);
}

static void test_only_an_answered_invite_is_used_up(void) {
    struct world world;
    set_up(&world);
    join(&world, &invite);
    CHECK(world.relay.invite_used);
    world.relay.invite_used = false;
    endpoint_start_offer(&world.host);
    run(&world, 60000);
    CHECK(!world.relay.invite_used);

    struct code second = {.ticket = 4712, .secret = "M3NP7WXY"};
    relay_invite(&world.relay, &second, world.now + RELAY_INVITE_MS);
    run(&world, 60000);
    CHECK(!world.relay.invite_used);
    CHECK(world.relay.join.active);
}

static void test_join_with_wrong_code(void) {
    struct world world;
    set_up(&world);
    struct code wrong = invite;
    wrong.secret[0] = 'M';
    join(&world, &wrong);
    CHECK(world.host.state == ENDPOINT_CLOSED && world.host.failed);
    CHECK(!world.relay.changed);
    CHECK(relay_find(&world.relay, world.host.identity.public_key) == NULL);

    world.host = (struct endpoint){
        .relay = world.relay_address, .identity = keypair(HOST_SEED), .wall_offset = 5000000};
    join(&world, &invite);
    run(&world, 90000);
    CHECK(world.host.state == ENDPOINT_CLOSED && world.host.failed);
    CHECK(!world.relay.changed);
}

static void test_pair_and_connect_without_a_second_code(void) {
    struct world world;
    offering_host(&world);
    world.types_code = false;
    struct code code = pair_code(&world);
    connect_new_client(&world, &code);
    run(&world, 30000);

    CHECK(memcmp(world.host.peer, world.client.identity.public_key, NOISE_KEY_SIZE) == 0);
    CHECK(memcmp(world.client.peer, world.host.identity.public_key, NOISE_KEY_SIZE) == 0);
    CHECK(memcmp(world.client.relay_key, world.relay.identity.public_key, NOISE_KEY_SIZE) == 0);
    CHECK(world.client.changed && world.host.changed);
    CHECK(!world.host.pairing.offering && !world.host.pairing.allow_pending);
    CHECK(world.host.pairing.code.ticket == 0);
    CHECK(relay_pair_allowed(&world.relay, world.client.identity.public_key,
                             world.host.identity.public_key));
    CHECK(world.client.state == ENDPOINT_CONNECTED);
    CHECK(!world.client.access.code_needed);
    CHECK(world.client.answers > 0);
}

static void test_wrong_pair_code_gives_a_new_one(void) {
    struct world world;
    offering_host(&world);
    struct code first = pair_code(&world);
    struct code wrong = first;
    wrong.secret[0] = wrong.secret[0] == 'A' ? 'B' : 'A';
    connect_new_client(&world, &wrong);
    run(&world, 8000);
    CHECK(world.client.state == ENDPOINT_CLOSED && world.client.failed);
    CHECK(world.host.pairing.offering);
    CHECK(world.host.pairing.failures == 1);
    CHECK(world.host.pairing.code.ticket != 0 && world.host.pairing.code.ticket != first.ticket);
    CHECK(sodium_is_zero(world.host.peer, NOISE_KEY_SIZE));

    connect_new_client(&world, &first);
    run(&world, 90000);
    CHECK(world.client.failed);
    CHECK(sodium_is_zero(world.host.peer, NOISE_KEY_SIZE));
}

static void test_an_open_code_is_not_replaced(void) {
    struct world world;
    offering_host(&world);
    struct code first = pair_code(&world);
    struct control_message slot = {.kind = CONTROL_SLOT, .channel = first.ticket + 1};
    struct relay_output out;
    struct relay_endpoint *host = relay_find(&world.relay, world.host.identity.public_key);
    uint8_t plain[CONTROL_SIZE];
    struct endpoint_output answer;
    CHECK(control_write(&slot, plain, sizeof plain) == RECO_OK);
    CHECK(session_seal(&host->current, plain, sizeof plain, out.data, sizeof out.data, &out.len) ==
          RECO_OK);
    CHECK(endpoint_handle(&world.host, out.data, out.len, &world.relay_address, world.now,
                          &answer) == 0);
    CHECK(world.host.pairing.code.ticket == first.ticket);
    CHECK(strcmp(world.host.pairing.code.secret, first.secret) == 0);
}

static void keep_the_relay_busy(struct world *world, struct relay_output *packet) {
    (void)packet;
    world->relay.free_inits = RELAY_FREE_INITS;
}

static void test_pairing_while_the_relay_is_busy(void) {
    struct world world;
    offering_host(&world);
    struct code code = pair_code(&world);
    world.tamper = keep_the_relay_busy;
    world.relay.free_inits = RELAY_FREE_INITS;
    world.relay.rate_window = world.now;
    connect_new_client(&world, &code);
    run(&world, 30000);
    CHECK(world.seen[PACKET_COOKIE] > 0);
    CHECK(world.client.state == ENDPOINT_CONNECTED && !world.client.failed);
}

static void test_a_person_allows_the_client(void) {
    const uint64_t waits[] = {8000, 8000, ENDPOINT_APPROVAL_MS - 8000};
    for (int i = 0; i < 3; i++) {
        int yes = i != 0;
        struct world world;
        offering_host(&world);
        world.host.pairing.ask = true;
        struct code code = pair_code(&world);
        connect_new_client(&world, &code);
        run(&world, waits[i]);
        CHECK(world.host.pairing.approval_pending);
        CHECK(sodium_is_zero(world.host.peer, NOISE_KEY_SIZE));
        CHECK(!world.client.current.active);

        struct endpoint_output out;
        if (endpoint_approve(&world.host, yes != 0, world.now, &out) == 1) {
            to_relay(&world, &world.host, &out);
            drain(&world);
        }
        run(&world, 30000);
        CHECK(!world.host.pairing.approval_pending);
        CHECK(sodium_is_zero(world.host.peer, NOISE_KEY_SIZE) == (yes == 0));
        CHECK(world.client.connected == (yes != 0));
    }
}

static void test_no_answer_means_no(void) {
    struct world world;
    offering_host(&world);
    world.host.pairing.ask = true;
    struct code code = pair_code(&world);
    connect_new_client(&world, &code);
    run(&world, ENDPOINT_APPROVAL_MS + 10000);
    CHECK(!world.host.pairing.approval_pending);
    CHECK(sodium_is_zero(world.host.peer, NOISE_KEY_SIZE));
}

static void test_only_a_host_offers_and_allows(void) {
    struct world world;
    offering_host(&world);
    struct code code = pair_code(&world);
    connect_new_client(&world, &code);
    run(&world, 30000);
    struct relay_output out[RELAY_MAX_OUTPUTS];
    struct control_message allow = {.kind = CONTROL_ALLOW};
    memcpy(allow.public_key, keypair(STRANGER_SEED).public_key, NOISE_KEY_SIZE);
    struct control_message offer = {.kind = CONTROL_OFFER};
    const struct control_message *messages[] = {&allow, &offer};
    for (size_t i = 0; i < 2; i++) {
        uint8_t plain[CONTROL_SIZE], packet[PACKET_CONTROL_SIZE];
        size_t len = 0;
        CHECK(control_write(messages[i], plain, sizeof plain) == RECO_OK);
        CHECK(session_seal(&world.client.hop, plain, sizeof plain, packet, sizeof packet, &len) ==
              RECO_OK);
        CHECK(relay_handle(&world.relay, packet, len, &world.client_address, world.now, out) == 0);
    }
}

static void test_unpair(void) {
    struct world world;
    offering_host(&world);
    struct code code = pair_code(&world);
    connect_new_client(&world, &code);
    run(&world, 30000);
    CHECK(world.client.state == ENDPOINT_CONNECTED);

    endpoint_start_unpair(&world.client);
    run(&world, 3000);
    CHECK(world.client.state == ENDPOINT_CLOSED && !world.client.failed);
    CHECK(!relay_pair_allowed(&world.relay, world.client.identity.public_key,
                              world.host.identity.public_key));
    CHECK(relay_find(&world.relay, world.client.identity.public_key) == NULL);
    CHECK(world.host.state == ENDPOINT_REGISTERED && world.host.channel == 0);
}

static void test_pair_code_expires(void) {
    struct world world;
    offering_host(&world);
    uint32_t first = world.host.pairing.code.ticket;
    run(&world, ENDPOINT_OFFER_MS + 2000);
    CHECK(world.host.pairing.code.ticket != 0 && world.host.pairing.code.ticket != first);
    run(&world, 2 * ENDPOINT_OFFER_MS + 10000);
    CHECK(world.host.state == ENDPOINT_CLOSED && world.host.failed);
}

int main(void) {
    CHECK(reco_init() == RECO_OK);
    test_join();
    test_only_an_answered_invite_is_used_up();
    test_join_with_wrong_code();
    test_pair_and_connect_without_a_second_code();
    test_wrong_pair_code_gives_a_new_one();
    test_an_open_code_is_not_replaced();
    test_pairing_while_the_relay_is_busy();
    test_a_person_allows_the_client();
    test_no_answer_means_no();
    test_only_a_host_offers_and_allows();
    test_unpair();
    test_pair_code_expires();
    return TEST_RESULT();
}
