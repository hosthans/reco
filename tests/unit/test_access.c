#include "world.h"

#include <string.h>

static void waiting_for_code(struct world *world) {
    *world = make_world(CLIENT_SEED, 0);
    world->types_code = false;
    run(world, 2000);
    CHECK(world->client.access.code_needed);
    CHECK(strlen(world->host.access.code) == ACCESS_CODE_DIGITS);
    CHECK(strspn(world->host.access.code, "0123456789") == ACCESS_CODE_DIGITS);
}

static void wrong_code(const struct world *world, char *digits) {
    memcpy(digits, world->host.access.code, ACCESS_CODE_DIGITS + 1);
    digits[0] = digits[0] == '9' ? '0' : (char)(digits[0] + 1);
}

static void test_no_data_without_the_code(void) {
    struct world world;
    waiting_for_code(&world);
    run(&world, 30000);
    CHECK(world.client.answers == 0);
    CHECK(!world.host.access.verified);
    CHECK(!world.client.failed);

    uint8_t packet[PACKET_DATA_MAX_SIZE];
    uint8_t data[64] = MARKER;
    size_t len = 0;
    struct endpoint_output answer;
    CHECK(session_seal(&world.client.current, data, sizeof data, packet, sizeof packet, &len) ==
          RECO_OK);
    CHECK(endpoint_handle(&world.host, packet, len, &world.relay_address, world.now, &answer) == 0);

    enter_code(&world, world.host.access.code);
    run(&world, 1000);
    CHECK(world.host.access.verified);
    CHECK(world.client.answers > 0);
}

static void test_three_wrong_codes_close_the_connection(void) {
    struct world world;
    waiting_for_code(&world);
    char digits[ACCESS_CODE_DIGITS + 1];
    wrong_code(&world, digits);
    enter_code(&world, "12345");
    enter_code(&world, "12345x");
    CHECK(world.client.access.code_needed);
    CHECK(world.host.access.failures == 0);
    for (int i = 0; i < ACCESS_ATTEMPTS; i++) {
        CHECK(world.client.access.code_needed);
        enter_code(&world, digits);
    }
    run(&world, 1000);
    CHECK(world.client.state == ENDPOINT_CLOSED);
    CHECK(world.client.answers == 0);
    CHECK(world.client.failed);
    CHECK(world.host.state == ENDPOINT_REGISTERED);
    CHECK(world.host.channel == 0);
    CHECK(world.host.access.code_channel == 0);
    CHECK(world.host.access.failures == ACCESS_ATTEMPTS);
}

static void test_too_many_wrong_codes_lock_the_host(void) {
    struct world world;
    waiting_for_code(&world);
    world.host.access.failures = ACCESS_MAX_FAILURES - 1;
    char digits[ACCESS_CODE_DIGITS + 1];
    wrong_code(&world, digits);
    enter_code(&world, digits);
    run(&world, 1000);
    CHECK(world.client.state == ENDPOINT_CLOSED);

    world.client = (struct endpoint){.relay = world.relay_address,
                                     .identity = world.client.identity,
                                     .client = true,
                                     .wall_offset = 2000000};
    memcpy(world.client.relay_key, world.relay.identity.public_key, NOISE_KEY_SIZE);
    memcpy(world.client.peer, world.host.identity.public_key, NOISE_KEY_SIZE);
    run(&world, 3000);
    CHECK(!world.client.access.code_needed);
    CHECK(world.host.access.code_channel == 0);
    CHECK(world.client.state == ENDPOINT_CLOSED);
}

static void test_code_expires(void) {
    struct world world;
    waiting_for_code(&world);
    run(&world, ACCESS_CODE_LIFETIME_MS);
    CHECK(world.client.state == ENDPOINT_CLOSED);
    CHECK(world.host.channel == 0);
    CHECK(world.client.answers == 0);
}

static void test_new_keys_need_no_new_code(void) {
    struct world world;
    waiting_for_code(&world);
    enter_code(&world, world.host.access.code);
    run(&world, 1000);
    uint16_t first = world.client.current.key_id;
    run(&world, 2 * ENDPOINT_REKEY_MS + 5000);
    CHECK(world.client.current.key_id != first);
    CHECK(world.host.access.verified && world.client.access.verified);
    CHECK(world.host.access.code_channel == 0);
    unsigned answers = world.client.answers;
    run(&world, 2000);
    CHECK(world.client.answers > answers);
}

static void test_next_connection_needs_a_new_code(void) {
    struct world world;
    waiting_for_code(&world);
    enter_code(&world, world.host.access.code);
    run(&world, 1000);
    struct endpoint_output out;
    CHECK(endpoint_close(&world.client, world.now, &out) == 1);
    to_relay(&world, &world.client, &out);
    drain(&world);
    CHECK(world.client.state == ENDPOINT_CLOSED);
    CHECK(world.client.access.token_channel == 0);
    CHECK(!world.client.failed);
    CHECK(world.host.access.token_channel == 0);
    CHECK(!world.host.access.verified);
}

static void test_token_is_needed_for_new_keys(void) {
    struct world world;
    waiting_for_code(&world);
    enter_code(&world, world.host.access.code);
    run(&world, 1000);
    memset(world.client.access.token, 0, sizeof world.client.access.token);
    run(&world, ENDPOINT_REKEY_MS);
    CHECK(!world.host.access.verified);
    CHECK(world.client.access.code_needed);
    CHECK(world.host.access.code_channel == world.host.channel);
}

static const uint8_t app_secret[] = "12345678901234567890";

static void use_app(struct world *world) {
    world->host.access.app = true;
    memcpy(world->host.access.app_secret, app_secret, TOTP_SECRET_SIZE);
    // RFC 6238: the code of this second is 050471.
    world->host.access.wall_ms = 1111111111000u;
}

static void test_code_of_the_app_passes_once(void) {
    struct world world;
    waiting_for_code(&world);
    use_app(&world);
    enter_code(&world, "050471");
    run(&world, 1000);
    CHECK(world.host.access.verified);
    CHECK(world.client.answers > 0);
    CHECK(world.host.access.app_step == 1111111111u / TOTP_STEP_SECONDS);

    waiting_for_code(&world);
    use_app(&world);
    world.host.access.app_step = 1111111111u / TOTP_STEP_SECONDS;
    enter_code(&world, "050471");
    run(&world, 1000);
    CHECK(!world.host.access.verified);
    CHECK(world.host.access.failures == 1);
}

static void test_shown_code_passes_with_an_app_too(void) {
    struct world world;
    waiting_for_code(&world);
    use_app(&world);
    enter_code(&world, world.host.access.code);
    run(&world, 1000);
    CHECK(world.host.access.verified);
}

static void test_lock_of_an_app_ends_after_a_while(void) {
    struct world world;
    waiting_for_code(&world);
    use_app(&world);
    world.host.access.failures = ACCESS_MAX_FAILURES - 1;
    char digits[ACCESS_CODE_DIGITS + 1];
    wrong_code(&world, digits);
    enter_code(&world, digits);
    run(&world, 1000);
    CHECK(world.host.access.locked_until > world.now);
    struct access_message hello = {.len = 2 + ACCESS_TOKEN_SIZE};
    hello.data[1] = ACCESS_CONTINUE;
    struct access_message reply;
    CHECK(access_host(&world.host.access, 7, world.now, hello.data, hello.len, &reply) ==
          ACCESS_REFUSE);
    CHECK(access_host(&world.host.access, 8, world.host.access.locked_until, hello.data, hello.len,
                      &reply) == ACCESS_REPLY);
    CHECK(world.host.access.failures == 0);
}

int main(void) {
    CHECK(reco_init() == RECO_OK);
    test_no_data_without_the_code();
    test_three_wrong_codes_close_the_connection();
    test_too_many_wrong_codes_lock_the_host();
    test_code_expires();
    test_new_keys_need_no_new_code();
    test_next_connection_needs_a_new_code();
    test_token_is_needed_for_new_keys();
    test_code_of_the_app_passes_once();
    test_shown_code_passes_with_an_app_too();
    test_lock_of_an_app_ends_after_a_while();
    return TEST_RESULT();
}
