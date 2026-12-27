#include "core/crypto/session.h"
#include "reco/reco.h"
#include "test.h"

#include <string.h>

#define MARKER "RECO-PLAINTEXT-MARKER"

static struct session sender, receiver;

static void start(void) {
    struct noise_keys a = {.send = {1}, .receive = {2}};
    struct noise_keys b = {.send = {2}, .receive = {1}};
    session_start(&sender, &a, 7, 9, 0);
    session_start(&receiver, &b, 7, 9, 0);
}

static size_t seal(uint64_t counter, uint8_t *packet) {
    size_t len = 0;
    sender.send_counter = counter;
    CHECK(session_seal(&sender, (const uint8_t *)MARKER, sizeof MARKER, packet, 128, &len) ==
          RECO_OK);
    return len;
}

static reco_status open_packet(const uint8_t *packet, size_t len) {
    uint8_t plain[128];
    size_t plain_len = 0;
    reco_status status = session_open(&receiver, packet, len, plain, sizeof plain, &plain_len);
    if (status == RECO_OK) {
        CHECK(plain_len == sizeof MARKER && memcmp(plain, MARKER, plain_len) == 0);
    }
    return status;
}

static reco_status deliver(uint64_t counter) {
    uint8_t packet[128];
    size_t len = seal(counter, packet);
    return open_packet(packet, len);
}

static void test_content_and_header_are_protected(void) {
    uint8_t packet[128];
    start();
    size_t len = seal(0, packet);
    CHECK(len == sizeof MARKER + PACKET_DATA_MIN_SIZE);
    for (size_t i = 0; i + sizeof MARKER - 1 <= len; i++) {
        CHECK(memcmp(packet + i, MARKER, sizeof MARKER - 1) != 0);
    }
    for (size_t i = 0; i < len; i++) {
        packet[i] ^= 1;
        CHECK(open_packet(packet, len) == RECO_ERR_MALFORMED);
        packet[i] ^= 1;
    }
    CHECK(open_packet(packet, len - 1) == RECO_ERR_MALFORMED);
    CHECK(open_packet(packet, len) == RECO_OK);
    CHECK(open_packet(packet, len) == RECO_ERR_MALFORMED);
}

static void test_replay_window(void) {
    start();
    CHECK(deliver(0) == RECO_OK);
    CHECK(deliver(0) == RECO_ERR_MALFORMED);
    CHECK(deliver(5000) == RECO_OK);
    CHECK(deliver(5000 - SESSION_WINDOW_SIZE + 1) == RECO_OK);
    CHECK(deliver(5000 - SESSION_WINDOW_SIZE + 1) == RECO_ERR_MALFORMED);
    CHECK(deliver(5000 - SESSION_WINDOW_SIZE) == RECO_ERR_MALFORMED);
    CHECK(deliver(4999) == RECO_OK);
    CHECK(deliver(5001) == RECO_OK);
    CHECK(deliver(4999) == RECO_ERR_MALFORMED);
    CHECK(deliver(5000 + SESSION_WINDOW_SIZE) == RECO_OK);
    CHECK(deliver(5001) == RECO_ERR_MALFORMED);
    CHECK(deliver(5002) == RECO_OK);
}

static void test_limits(void) {
    uint8_t packet[128];
    size_t len = 0;
    start();
    sender.send_counter = SESSION_MAX_COUNTER;
    CHECK(session_seal(&sender, NULL, 0, packet, sizeof packet, &len) == RECO_ERR_INVALID_ARGUMENT);
    session_wipe(&sender);
    CHECK(session_seal(&sender, NULL, 0, packet, sizeof packet, &len) == RECO_ERR_INVALID_ARGUMENT);
}

int main(void) {
    CHECK(reco_init() == RECO_OK);
    test_content_and_header_are_protected();
    test_replay_window();
    test_limits();
    return TEST_RESULT();
}
