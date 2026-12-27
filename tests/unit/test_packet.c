#include "core/wire/packet.h"
#include "test.h"

#include <stdlib.h>
#include <string.h>

static const uint8_t example[PACKET_HEADER_SIZE] = {0x06, 0x00, 0x34, 0x12, 0xd4,
                                                    0xc3, 0xb2, 0xa1, 0x05};

static reco_status parse(uint8_t type, uint8_t version, uint8_t channel, uint8_t counter,
                         size_t len) {
    uint8_t *packet = calloc(1, len);
    if (packet == NULL) {
        abort();
    }
    const uint8_t start[PACKET_HEADER_SIZE] = {
        [0] = type, [1] = version, [4] = channel, [8] = counter};
    memcpy(packet, start, len < sizeof start ? len : sizeof start);
    struct packet_header header;
    reco_status status = packet_parse(packet, len, &header);
    free(packet);
    return status;
}

static void test_example(void) {
    uint8_t packet[PACKET_DATA_MIN_SIZE] = {0};
    memcpy(packet, example, sizeof example);

    struct packet_header header = {0};
    CHECK(packet_parse(packet, sizeof packet, &header) == RECO_OK);
    CHECK(header.type == PACKET_DATA);
    CHECK(header.key_id == 0x1234);
    CHECK(header.channel == 0xA1B2C3D4);
    CHECK(header.counter == 5);
}

static void test_write(void) {
    const struct packet_header header = {
        .type = PACKET_DATA, .key_id = 0x1234, .channel = 0xA1B2C3D4, .counter = 5};
    uint8_t out[PACKET_HEADER_SIZE];
    memset(out, 0xff, sizeof out);
    CHECK(packet_write_header(&header, out, sizeof out) == RECO_OK);
    CHECK(memcmp(out, example, sizeof example) == 0);
    CHECK(packet_write_header(&header, out, sizeof out - 1) == RECO_ERR_BUFFER_TOO_SMALL);
}

static void test_valid(void) {
    CHECK(parse(PACKET_REGISTER_INIT, 0, 0, 0, 120) == RECO_OK);
    CHECK(parse(PACKET_REGISTER_REPLY, 0, 0, 0, 64) == RECO_OK);
    CHECK(parse(PACKET_CONTROL, 0, 0, 7, 72) == RECO_OK);
    CHECK(parse(PACKET_TUNNEL_INIT, 0, 1, 0, 120) == RECO_OK);
    CHECK(parse(PACKET_TUNNEL_REPLY, 0, 1, 0, 64) == RECO_OK);
    CHECK(parse(PACKET_DATA, 0, 1, 7, 32) == RECO_OK);
    CHECK(parse(PACKET_DATA, 0, 1, 7, 1452) == RECO_OK);
}

static void test_wrong_size(void) {
    CHECK(parse(PACKET_DATA, 0, 1, 0, 1) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_DATA, 0, 1, 0, 15) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_DATA, 0, 1, 0, 16) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_DATA, 0, 1, 0, 31) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_DATA, 0, 1, 0, 1453) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_REGISTER_INIT, 0, 0, 0, 119) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_REGISTER_INIT, 0, 0, 0, 121) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_REGISTER_REPLY, 0, 0, 0, 65) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_CONTROL, 0, 0, 0, 71) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_TUNNEL_INIT, 0, 1, 0, 64) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_TUNNEL_REPLY, 0, 1, 0, 120) == RECO_ERR_MALFORMED);
}

static void test_wrong_fields(void) {
    CHECK(parse(0, 0, 1, 0, 64) == RECO_ERR_MALFORMED);
    CHECK(parse(14, 0, 1, 0, 64) == RECO_ERR_MALFORMED);
    for (uint8_t type = PACKET_JOIN_START; type <= PACKET_PAIR_CONFIRM; type++) {
        size_t size = type == PACKET_JOIN_CONFIRM || type == PACKET_PAIR_CONFIRM
                          ? PACKET_CONFIRM_SIZE
                          : PACKET_EXCHANGE_SIZE;
        CHECK(parse(type, 0, 1, 0, size) == RECO_OK);
        CHECK(parse(type, 0, 0, 0, size) == RECO_ERR_MALFORMED);
        reco_status with_counter =
            type == PACKET_JOIN_START || type == PACKET_PAIR_START ? RECO_OK : RECO_ERR_MALFORMED;
        CHECK(parse(type, 0, 1, 1, size) == with_counter);
        CHECK(parse(type, 0, 1, 0, size - 1) == RECO_ERR_MALFORMED);
        CHECK(parse(type, 0, 1, 0, size + 1) == RECO_ERR_MALFORMED);
    }
    CHECK(parse(PACKET_DATA, 1, 1, 0, 64) == RECO_ERR_MALFORMED);

    CHECK(parse(PACKET_REGISTER_INIT, 0, 1, 0, 120) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_REGISTER_REPLY, 0, 1, 0, 64) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_CONTROL, 0, 1, 0, 72) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_TUNNEL_INIT, 0, 0, 0, 120) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_TUNNEL_REPLY, 0, 0, 0, 64) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_DATA, 0, 0, 0, 64) == RECO_ERR_MALFORMED);

    CHECK(parse(PACKET_REGISTER_INIT, 0, 0, 1, 120) == RECO_OK);
    CHECK(parse(PACKET_COOKIE, 0, 0, 1, 16) == RECO_OK);
    CHECK(parse(PACKET_COOKIE, 0, 0, 0, 16) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_COOKIE, 0, 0, 1, 17) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_REGISTER_REPLY, 0, 0, 1, 64) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_TUNNEL_INIT, 0, 1, 1, 120) == RECO_ERR_MALFORMED);
    CHECK(parse(PACKET_TUNNEL_REPLY, 0, 1, 1, 64) == RECO_ERR_MALFORMED);
}

int main(void) {
    test_example();
    test_write();
    test_valid();
    test_wrong_size();
    test_wrong_fields();
    return TEST_RESULT();
}
