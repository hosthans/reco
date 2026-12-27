#include "core/wire/control.h"
#include "test.h"

#include <stdlib.h>
#include <string.h>

// Closed, reason 2, channel 0xA1B2C3D4, a key that starts with 0x11 and ends with 0x99
static const uint8_t example[CONTROL_SIZE] = {[0] = 0x05, [1] = 0x02, [4] = 0xd4, [5] = 0xc3,
                                              [6] = 0xb2, [7] = 0xa1, [8] = 0x11, [39] = 0x99};

// Parses a message in which only the given fields are set. key_at sets one byte of the key.
static reco_status parse(uint8_t kind, uint8_t reason, uint8_t channel, int key_at) {
    uint8_t data[CONTROL_SIZE] = {[0] = kind, [1] = reason, [4] = channel};
    if (key_at >= 0) {
        data[8 + key_at] = 1;
    }
    struct control_message message;
    return control_parse(data, sizeof data, &message);
}

#define NO_KEY (-1)

static void test_parse_example(void) {
    struct control_message message;
    memset(&message, 0xff, sizeof message);
    CHECK(control_parse(example, sizeof example, &message) == RECO_OK);
    CHECK(message.kind == CONTROL_CLOSED);
    CHECK(message.reason == CONTROL_REASON_ENDPOINT_NOT_REGISTERED);
    CHECK(message.channel == 0xA1B2C3D4);
    CHECK(memcmp(message.public_key, example + 8, CONTROL_KEY_SIZE) == 0);
}

static void test_write_example(void) {
    const struct control_message message = {.kind = CONTROL_CLOSED,
                                            .reason = CONTROL_REASON_ENDPOINT_NOT_REGISTERED,
                                            .channel = 0xA1B2C3D4,
                                            .public_key = {[0] = 0x11, [31] = 0x99}};
    uint8_t out[CONTROL_SIZE];
    memset(out, 0xff, sizeof out);
    CHECK(control_write(&message, out, sizeof out) == RECO_OK);
    CHECK(memcmp(out, example, sizeof example) == 0);
}

static void test_write_small_buffer(void) {
    const struct control_message message = {.kind = CONTROL_PING};
    uint8_t out[CONTROL_SIZE];
    memset(out, 0xff, sizeof out);
    CHECK(control_write(&message, out, sizeof out - 1) == RECO_ERR_BUFFER_TOO_SMALL);
    CHECK(out[0] == 0xff);
}

static void test_valid(void) {
    CHECK(parse(CONTROL_PING, 0, 0, NO_KEY) == RECO_OK);
    CHECK(parse(CONTROL_PONG, 0, 0, NO_KEY) == RECO_OK);
    CHECK(parse(CONTROL_OPEN, 0, 0, 0) == RECO_OK);
    CHECK(parse(CONTROL_OPENED, 0, 1, 0) == RECO_OK);
    CHECK(parse(CONTROL_CLOSE, 0, 1, 0) == RECO_OK);
    CHECK(parse(CONTROL_CLOSED, CONTROL_REASON_CLOSED_BY_PEER, 1, 0) == RECO_OK);
    CHECK(parse(CONTROL_CLOSED, CONTROL_REASON_ENDPOINT_FORGOTTEN, 1, 0) == RECO_OK);
    CHECK(parse(CONTROL_CLOSED, CONTROL_REASON_PAIR_NOT_ALLOWED, 0, 0) == RECO_OK);
    CHECK(parse(CONTROL_CLOSED, CONTROL_REASON_ENDPOINT_NOT_REGISTERED, 1, 0) == RECO_OK);
}

static void test_wrong_size(void) {
    const size_t sizes[] = {0, 1, CONTROL_SIZE - 1, CONTROL_SIZE + 1};
    for (size_t i = 0; i < sizeof sizes / sizeof sizes[0]; i++) {
        // Exactly as large as the length, so that AddressSanitizer sees every read behind it.
        uint8_t *data = calloc(1, sizes[i]);
        if (data == NULL && sizes[i] != 0) {
            abort();
        }
        if (sizes[i] != 0) {
            data[0] = CONTROL_PING;
        }
        struct control_message message;
        CHECK(control_parse(data, sizes[i], &message) == RECO_ERR_MALFORMED);
        free(data);
    }
}

static void test_wrong_kind_and_reserved(void) {
    CHECK(parse(0, 0, 0, NO_KEY) == RECO_ERR_MALFORMED);
    CHECK(parse(12, 0, 0, NO_KEY) == RECO_ERR_MALFORMED);
    CHECK(parse(CONTROL_ALLOW, 0, 0, 8) == RECO_OK);
    CHECK(parse(CONTROL_ALLOW, 0, 0, NO_KEY) == RECO_ERR_MALFORMED);
    CHECK(parse(CONTROL_REVOKE, 0, 5, 8) == RECO_ERR_MALFORMED);
    CHECK(parse(CONTROL_OFFER, 0, 0, NO_KEY) == RECO_OK);
    CHECK(parse(CONTROL_OFFER, 0, 0, 8) == RECO_ERR_MALFORMED);
    CHECK(parse(CONTROL_SLOT, 0, 5, NO_KEY) == RECO_OK);
    CHECK(parse(CONTROL_SLOT, 0, 0, NO_KEY) == RECO_ERR_MALFORMED);

    for (size_t offset = 2; offset <= 3; offset++) {
        uint8_t data[CONTROL_SIZE] = {[0] = CONTROL_PING};
        data[offset] = 1;
        struct control_message message;
        CHECK(control_parse(data, sizeof data, &message) == RECO_ERR_MALFORMED);
    }
}

static void test_unused_fields(void) {
    const uint8_t without_key[] = {CONTROL_PING, CONTROL_PONG};
    for (size_t i = 0; i < sizeof without_key; i++) {
        CHECK(parse(without_key[i], 1, 0, NO_KEY) == RECO_ERR_MALFORMED);
        CHECK(parse(without_key[i], 0, 1, NO_KEY) == RECO_ERR_MALFORMED);
        CHECK(parse(without_key[i], 0, 0, 0) == RECO_ERR_MALFORMED);
        CHECK(parse(without_key[i], 0, 0, CONTROL_KEY_SIZE - 1) == RECO_ERR_MALFORMED);
    }

    CHECK(parse(CONTROL_OPEN, 1, 0, 0) == RECO_ERR_MALFORMED);
    CHECK(parse(CONTROL_OPEN, 0, 1, 0) == RECO_ERR_MALFORMED);
    CHECK(parse(CONTROL_OPENED, 1, 1, 0) == RECO_ERR_MALFORMED);
}

static void test_wrong_values(void) {
    CHECK(parse(CONTROL_OPENED, 0, 0, 0) == RECO_ERR_MALFORMED);
    CHECK(parse(CONTROL_CLOSED, CONTROL_REASON_NONE, 0, 0) == RECO_ERR_MALFORMED);
    CHECK(parse(CONTROL_CLOSED, 5, 0, 0) == RECO_ERR_MALFORMED);
    CHECK(parse(CONTROL_CLOSE, 0, 0, 0) == RECO_ERR_MALFORMED);
    CHECK(parse(CONTROL_CLOSE, 1, 1, 0) == RECO_ERR_MALFORMED);
}

int main(void) {
    test_parse_example();
    test_write_example();
    test_write_small_buffer();
    test_valid();
    test_wrong_size();
    test_wrong_kind_and_reserved();
    test_unused_fields();
    test_wrong_values();
    return TEST_RESULT();
}
