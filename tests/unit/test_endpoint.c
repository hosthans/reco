#include "world.h"

#include <string.h>

static void test_connect_exchange_close(void) {
    struct world world = make_world(CLIENT_SEED, 20);
    run(&world, 1000);
    CHECK(world.client.answers == 20);
    CHECK(world.client.state == ENDPOINT_CLOSED);
    CHECK(!world.client.failed);
    CHECK(world.client.channel == 0);
    CHECK(world.host.state == ENDPOINT_REGISTERED);
    CHECK(world.host.channel == 0);
    CHECK(world.readable == 0);
    CHECK(!world.client.current.active && !world.host.current.active);
}

static void test_wrong_client_is_ignored(void) {
    struct world world = make_world(STRANGER_SEED, 20);
    run(&world, 40000);
    CHECK(!world.host.current.active && !world.host.next.active);
    CHECK(world.client.answers == 0);
    CHECK(world.client.failed);
}

static void test_packet_not_from_relay(void) {
    struct world world = make_world(CLIENT_SEED, 0);
    struct endpoint_output sent, answer;
    CHECK(endpoint_tick(&world.client, world.now, &sent) == 1);
    struct relay_output out[RELAY_MAX_OUTPUTS];
    CHECK(relay_handle(&world.relay, sent.data, sent.len, &world.client_address, 1000, out) == 1);
    CHECK(endpoint_handle(&world.client, out[0].data, out[0].len, &world.host_address, world.now,
                          &answer) == 0);
    CHECK(world.client.state == ENDPOINT_REGISTERING);
}

static void test_ping_keeps_registration(void) {
    struct world world = make_world(CLIENT_SEED, 0);
    world.client.client = false;
    run(&world, 300000);
    CHECK(world.host.state == ENDPOINT_REGISTERED);
    CHECK(world.host.missed_pings == 0);
    CHECK(world.host.relay_ms != 0 && world.host.asked_at == 0);
    CHECK(relay_find(&world.relay, world.host.identity.public_key) != NULL);
}

static void test_silent_relay_means_register_again(void) {
    struct world world = make_world(CLIENT_SEED, 0);
    world.client.client = false;
    run(&world, 1000);
    world.relay_down = true;
    run(&world, 60000);
    CHECK(world.host.state == ENDPOINT_REGISTERING);
    memset(world.relay.endpoints, 0, sizeof world.relay.endpoints);
    world.relay_down = false;
    run(&world, 7000);
    CHECK(world.host.state == ENDPOINT_REGISTERED);
}

static void test_close_without_answer_gives_up(void) {
    struct noise_keys keys = {.send = {1}, .receive = {2}};
    struct endpoint endpoint = {.state = ENDPOINT_CONNECTED, .channel = 5};
    session_start(&endpoint.hop, &keys, 1, 0, 0);
    endpoint.hop.type = PACKET_CONTROL;
    struct endpoint_output out;
    CHECK(endpoint_close(&endpoint, 0, &out) == 1);
    CHECK(endpoint.channel == 0);
    unsigned sent = 1;
    for (uint64_t now = 0; now <= 10000; now += 500) {
        sent += (unsigned)endpoint_tick(&endpoint, now, &out);
    }
    CHECK(sent == ENDPOINT_MAX_CLOSE_ATTEMPTS);
    CHECK(endpoint.state == ENDPOINT_CLOSED);
}

static void test_forgotten_host_is_reported_and_found_again(void) {
    struct world world = make_world(CLIENT_SEED, 0);
    run(&world, 1000);
    uint32_t first = world.client.channel;
    CHECK(first != 0);

    struct endpoint saved = world.host;
    world.host.state = ENDPOINT_CLOSED;
    world.queue.count = 0;
    world.client.answer_at = ENDPOINT_NEVER;
    run(&world, RELAY_FORGET_MS + 5000);
    CHECK(world.client.channel == 0);
    CHECK(world.client.state == ENDPOINT_REGISTERED);

    world.host = saved;
    world.host.channel = 0;
    world.host.state = ENDPOINT_REGISTERING;
    world.host.retry_at = world.now;
    run(&world, 8000);
    CHECK(world.client.channel != 0 && world.client.channel != first);
    CHECK(world.host.channel == world.client.channel);
}

static void test_new_keys_while_data_flows(void) {
    struct world world = make_world(CLIENT_SEED, 0);
    run(&world, 5000);
    uint16_t first = world.client.current.key_id;
    CHECK(world.client.current.active && world.host.current.active);
    run(&world, ENDPOINT_REKEY_MS);
    CHECK(world.client.current.active);
    CHECK(world.client.current.key_id != first);
    CHECK(world.host.current.key_id == world.client.current.key_id);
    unsigned answers = world.client.answers;
    run(&world, 5000);
    CHECK(world.client.answers > answers);
    CHECK(!world.client.failed);
}

static void test_keys_expire_without_handshake(void) {
    struct world world = make_world(CLIENT_SEED, 0);
    run(&world, 2000);
    CHECK(world.host.current.active);
    world.relay_down = true;
    world.queue.count = 0;
    run(&world, ENDPOINT_KEY_LIFETIME_MS);
    CHECK(!world.host.current.active);
}

int main(void) {
    CHECK(reco_init() == RECO_OK);
    test_connect_exchange_close();
    test_wrong_client_is_ignored();
    test_packet_not_from_relay();
    test_ping_keeps_registration();
    test_silent_relay_means_register_again();
    test_close_without_answer_gives_up();
    test_forgotten_host_is_reported_and_found_again();
    test_new_keys_while_data_flows();
    test_keys_expire_without_handshake();
    return TEST_RESULT();
}
