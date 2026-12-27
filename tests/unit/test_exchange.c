#include "core/crypto/exchange.h"
#include "test.h"

#include <string.h>

static const uint8_t host_key[EXCHANGE_KEY_SIZE] = {1};
static const uint8_t client_key[EXCHANGE_KEY_SIZE] = {2};
static const uint8_t relay_key[EXCHANGE_KEY_SIZE] = {3};

static const struct code right = {.ticket = 77, .secret = "K7QM4TXR"};
static const struct code wrong = {.ticket = 77, .secret = "K7QM4TXS"};

static void test_both_learn_the_keys(void) {
    struct exchange client = {0};
    struct exchange host = {0};
    CHECK(exchange_start(&client, EXCHANGE_PAIR, &right, client_key) == RECO_OK);
    CHECK(exchange_answer(&host, EXCHANGE_PAIR, &right, host_key, relay_key, client.start) ==
          RECO_OK);
    CHECK(exchange_accept_reply(&client, host.reply) == RECO_OK);
    CHECK(client.done);
    CHECK(memcmp(client.peer, host_key, EXCHANGE_KEY_SIZE) == 0);
    CHECK(memcmp(client.relay, relay_key, EXCHANGE_KEY_SIZE) == 0);
    CHECK(exchange_accept_confirm(&host, client.confirm) == RECO_OK);
    CHECK(host.done);
    CHECK(memcmp(host.peer, client_key, EXCHANGE_KEY_SIZE) == 0);
    CHECK(exchange_accept_confirm(&host, client.confirm) == RECO_ERR_INVALID_ARGUMENT);
}

static void test_wrong_code(void) {
    struct exchange client = {0};
    struct exchange host = {0};
    CHECK(exchange_start(&client, EXCHANGE_PAIR, &wrong, client_key) == RECO_OK);
    CHECK(exchange_answer(&host, EXCHANGE_PAIR, &right, host_key, relay_key, client.start) ==
          RECO_OK);
    CHECK(exchange_accept_reply(&client, host.reply) == RECO_ERR_MALFORMED);
    CHECK(!client.done && client.failed);

    struct exchange guesser = {0};
    CHECK(exchange_answer(&guesser, EXCHANGE_PAIR, &wrong, host_key, relay_key, client.start) ==
          RECO_OK);
    CHECK(exchange_accept_reply(&client, guesser.reply) == RECO_ERR_INVALID_ARGUMENT);
}

static void test_every_changed_byte_is_noticed(void) {
    struct exchange client = {0};
    struct exchange host = {0};
    CHECK(exchange_start(&client, EXCHANGE_JOIN, &right, host_key) == RECO_OK);
    CHECK(exchange_answer(&host, EXCHANGE_JOIN, &right, relay_key, relay_key, client.start) ==
          RECO_OK);
    for (size_t i = PACKET_HEADER_SIZE; i < PACKET_EXCHANGE_SIZE; i++) {
        struct exchange copy = client;
        uint8_t reply[PACKET_EXCHANGE_SIZE];
        memcpy(reply, host.reply, sizeof reply);
        reply[i] ^= 1;
        CHECK(exchange_accept_reply(&copy, reply) == RECO_ERR_MALFORMED);
    }
    CHECK(exchange_accept_reply(&client, host.reply) == RECO_OK);
    for (size_t i = PACKET_HEADER_SIZE; i < PACKET_CONFIRM_SIZE; i++) {
        uint8_t confirm[PACKET_CONFIRM_SIZE];
        memcpy(confirm, client.confirm, sizeof confirm);
        confirm[i] ^= 1;
        CHECK(exchange_accept_confirm(&host, confirm) == RECO_ERR_MALFORMED);
    }
    CHECK(exchange_accept_confirm(&host, client.confirm) == RECO_OK);
}

static void test_another_key_in_start_is_noticed(void) {
    struct exchange client = {0};
    struct exchange host = {0};
    CHECK(exchange_start(&client, EXCHANGE_PAIR, &right, client_key) == RECO_OK);
    uint8_t changed[PACKET_EXCHANGE_SIZE];
    memcpy(changed, client.start, sizeof changed);
    changed[PACKET_HEADER_SIZE + CPACE_SID_SIZE + CPACE_SHARE_SIZE] ^= 1;
    CHECK(exchange_answer(&host, EXCHANGE_PAIR, &right, host_key, relay_key, changed) == RECO_OK);
    CHECK(exchange_accept_reply(&client, host.reply) == RECO_ERR_MALFORMED);
}

static void test_join_and_pair_do_not_mix(void) {
    struct exchange client = {0};
    struct exchange host = {0};
    CHECK(exchange_start(&client, EXCHANGE_JOIN, &right, client_key) == RECO_OK);
    CHECK(exchange_answer(&host, EXCHANGE_PAIR, &right, host_key, relay_key, client.start) ==
          RECO_ERR_MALFORMED);
}

int main(void) {
    CHECK(reco_init() == RECO_OK);
    test_both_learn_the_keys();
    test_wrong_code();
    test_every_changed_byte_is_noticed();
    test_another_key_in_start_is_noticed();
    test_join_and_pair_do_not_mix();
    return TEST_RESULT();
}
