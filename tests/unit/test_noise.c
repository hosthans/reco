#include "core/crypto/noise.h"
#include "reco/reco.h"
#include "test.h"

#include <sodium.h>
#include <string.h>

static const uint8_t prologue[9] = {0x4a, 0x6f, 0x68, 0x6e, 0x20, 0x47, 0x61, 0x6c, 0x74};
static const uint8_t init_static[32] = {
    0xe6, 0x1e, 0xf9, 0x91, 0x9c, 0xde, 0x45, 0xdd, 0x5f, 0x82, 0x16, 0x64, 0x04, 0xbd, 0x08, 0xe3,
    0x8b, 0xce, 0xb5, 0xdf, 0xdf, 0xde, 0xd0, 0xa3, 0x4c, 0x8d, 0xf7, 0xed, 0x54, 0x22, 0x14, 0xd1};
static const uint8_t init_ephemeral[32] = {
    0x89, 0x3e, 0x28, 0xb9, 0xdc, 0x6c, 0xa8, 0xd6, 0x11, 0xab, 0x66, 0x47, 0x54, 0xb8, 0xce, 0xb7,
    0xba, 0xc5, 0x11, 0x73, 0x49, 0xa4, 0x43, 0x9a, 0x6b, 0x05, 0x69, 0xda, 0x97, 0x7c, 0x46, 0x4a};
static const uint8_t init_remote_static[32] = {
    0x31, 0xe0, 0x30, 0x3f, 0xd6, 0x41, 0x8d, 0x2f, 0x8c, 0x0e, 0x78, 0xb9, 0x1f, 0x22, 0xe8, 0xca,
    0xed, 0x0f, 0xbe, 0x48, 0x65, 0x6d, 0xcf, 0x47, 0x67, 0xe4, 0x83, 0x4f, 0x70, 0x1b, 0x8f, 0x62};
static const uint8_t resp_static[32] = {
    0x4a, 0x3a, 0xcb, 0xfd, 0xb1, 0x63, 0xde, 0xc6, 0x51, 0xdf, 0xa3, 0x19, 0x4d, 0xec, 0xe6, 0x76,
    0xd4, 0x37, 0x02, 0x9c, 0x62, 0xa4, 0x08, 0xb4, 0xc5, 0xea, 0x91, 0x14, 0x24, 0x6e, 0x48, 0x93};
static const uint8_t resp_ephemeral[32] = {
    0xbb, 0xdb, 0x4c, 0xdb, 0xd3, 0x09, 0xf1, 0xa1, 0xf2, 0xe1, 0x45, 0x69, 0x67, 0xfe, 0x28, 0x8c,
    0xad, 0xd6, 0xf7, 0x12, 0xd6, 0x5d, 0xc7, 0xb7, 0x79, 0x3d, 0x5e, 0x63, 0xda, 0x6b, 0x37, 0x5b};
static const uint8_t payload_0[16] = {0x4c, 0x75, 0x64, 0x77, 0x69, 0x67, 0x20, 0x76,
                                      0x6f, 0x6e, 0x20, 0x4d, 0x69, 0x73, 0x65, 0x73};
static const uint8_t message_0[112] = {
    0xca, 0x35, 0xde, 0xf5, 0xae, 0x56, 0xce, 0xc3, 0x3d, 0xc2, 0x03, 0x67, 0x31, 0xab, 0x14, 0x89,
    0x6b, 0xc4, 0xc7, 0x5d, 0xbb, 0x07, 0xa6, 0x1f, 0x87, 0x9f, 0x8e, 0x3a, 0xfa, 0x4c, 0x79, 0x44,
    0xba, 0x83, 0xa4, 0x47, 0xb3, 0x8c, 0x83, 0xe3, 0x27, 0xad, 0x93, 0x69, 0x29, 0x81, 0x2f, 0x62,
    0x48, 0x84, 0x84, 0x7b, 0x78, 0x31, 0xe9, 0x5e, 0x19, 0x7b, 0x2f, 0x79, 0x70, 0x88, 0xef, 0xdd,
    0x2f, 0x88, 0xf1, 0xdb, 0x7e, 0x1f, 0xb0, 0xe9, 0x9c, 0x64, 0x41, 0x90, 0x97, 0xaf, 0x91, 0xce,
    0xe6, 0x4e, 0x47, 0x0f, 0x4b, 0x6f, 0xcd, 0x92, 0x98, 0xce, 0x0b, 0x56, 0xfe, 0x20, 0xf8, 0x6e,
    0x13, 0xbf, 0x70, 0x43, 0x9c, 0x53, 0x8e, 0x36, 0x02, 0xa7, 0x12, 0x7a, 0xf7, 0x1a, 0x29, 0xcc};
static const uint8_t payload_1[15] = {0x4d, 0x75, 0x72, 0x72, 0x61, 0x79, 0x20, 0x52,
                                      0x6f, 0x74, 0x68, 0x62, 0x61, 0x72, 0x64};
static const uint8_t message_1[63] = {
    0x95, 0xeb, 0xc6, 0x0d, 0x2b, 0x1f, 0xa6, 0x72, 0xc1, 0xf4, 0x6a, 0x8a, 0xa2, 0x65, 0xef, 0x51,
    0xbf, 0xe3, 0x8e, 0x7c, 0xcb, 0x39, 0xec, 0x5b, 0xe3, 0x40, 0x69, 0xf1, 0x44, 0x80, 0x88, 0x43,
    0x9f, 0x06, 0x9b, 0x26, 0x7a, 0x06, 0xb3, 0xde, 0x3e, 0xcb, 0x10, 0x43, 0xbc, 0xb0, 0x98, 0xe9,
    0xaf, 0x91, 0xd9, 0xc6, 0x47, 0x48, 0xd9, 0x98, 0xc7, 0xb4, 0x78, 0x90, 0x87, 0x15, 0x71};
static const uint8_t payload_2[11] = {0x46, 0x2e, 0x20, 0x41, 0x2e, 0x20,
                                      0x48, 0x61, 0x79, 0x65, 0x6b};
static const uint8_t message_2[27] = {0xcd, 0x54, 0x38, 0x30, 0x60, 0xe7, 0xa2, 0x84, 0x34,
                                      0xcc, 0xa2, 0x7f, 0xb1, 0xcc, 0x52, 0x4c, 0xfb, 0xab,
                                      0xeb, 0x18, 0x18, 0x15, 0x89, 0xdf, 0x21, 0x9d, 0x07};
static const uint8_t payload_3[11] = {0x43, 0x61, 0x72, 0x6c, 0x20, 0x4d,
                                      0x65, 0x6e, 0x67, 0x65, 0x72};
static const uint8_t message_3[27] = {0xa8, 0x56, 0xd3, 0xbf, 0x02, 0x46, 0xbf, 0xc4, 0x76,
                                      0xc6, 0x55, 0x00, 0x9c, 0xd1, 0xed, 0x67, 0x7b, 0x8d,
                                      0xcc, 0x5b, 0x34, 0x9a, 0xe8, 0xef, 0x2a, 0x05, 0xf2};

static struct noise_keypair keypair(const uint8_t *secret_key) {
    struct noise_keypair result;
    memcpy(result.secret_key, secret_key, NOISE_KEY_SIZE);
    CHECK(noise_public_key(secret_key, result.public_key) == RECO_OK);
    return result;
}

struct pair {
    struct noise_handshake initiator;
    struct noise_handshake responder;
};

static struct pair start_pair(void) {
    struct pair pair;
    struct noise_keypair initiator = keypair(init_static);
    struct noise_keypair responder = keypair(resp_static);
    CHECK(noise_start_initiator(&pair.initiator, &initiator, init_remote_static, prologue,
                                sizeof prologue) == RECO_OK);
    CHECK(noise_start_responder(&pair.responder, &responder, prologue, sizeof prologue) == RECO_OK);
    pair.initiator.local_ephemeral = keypair(init_ephemeral);
    pair.initiator.has_ephemeral = true;
    pair.responder.local_ephemeral = keypair(resp_ephemeral);
    pair.responder.has_ephemeral = true;
    return pair;
}

static void check_transport(const uint8_t *key, uint64_t counter, const uint8_t *payload,
                            size_t payload_len, const uint8_t *expected) {
    uint8_t out[128];
    uint8_t nonce[12] = {0};
    nonce[4] = (uint8_t)counter;
    crypto_aead_chacha20poly1305_ietf_encrypt(out, NULL, payload, payload_len, NULL, 0, NULL, nonce,
                                              key);
    CHECK(memcmp(out, expected, payload_len + NOISE_TAG_SIZE) == 0);
}

static void test_published_vector(void) {
    struct pair pair = start_pair();
    uint8_t out[256];
    uint8_t payload[64];

    CHECK(noise_write_init(&pair.initiator, payload_0, sizeof payload_0, out, sizeof out) ==
          RECO_OK);
    CHECK(sizeof message_0 == sizeof payload_0 + NOISE_INIT_OVERHEAD);
    CHECK(memcmp(out, message_0, sizeof message_0) == 0);
    CHECK(noise_read_init(&pair.responder, message_0, sizeof message_0, payload, sizeof payload) ==
          RECO_OK);
    CHECK(memcmp(payload, payload_0, sizeof payload_0) == 0);
    struct noise_keypair initiator = keypair(init_static);
    CHECK(memcmp(pair.responder.remote_static, initiator.public_key, NOISE_KEY_SIZE) == 0);

    CHECK(noise_write_reply(&pair.responder, payload_1, sizeof payload_1, out, sizeof out) ==
          RECO_OK);
    CHECK(memcmp(out, message_1, sizeof message_1) == 0);
    CHECK(noise_read_reply(&pair.initiator, message_1, sizeof message_1, payload, sizeof payload) ==
          RECO_OK);
    CHECK(memcmp(payload, payload_1, sizeof payload_1) == 0);

    struct noise_keys initiator_keys, responder_keys;
    CHECK(noise_split(&pair.initiator, &initiator_keys) == RECO_OK);
    CHECK(noise_split(&pair.responder, &responder_keys) == RECO_OK);
    CHECK(memcmp(initiator_keys.send, responder_keys.receive, NOISE_KEY_SIZE) == 0);
    CHECK(memcmp(initiator_keys.receive, responder_keys.send, NOISE_KEY_SIZE) == 0);
    check_transport(initiator_keys.send, 0, payload_2, sizeof payload_2, message_2);
    check_transport(responder_keys.send, 0, payload_3, sizeof payload_3, message_3);
    CHECK(noise_split(&pair.initiator, &initiator_keys) == RECO_ERR_INVALID_ARGUMENT);
}

static void test_changed_messages_are_rejected(void) {
    uint8_t changed[256];
    uint8_t payload[64];

    for (size_t i = 0; i < sizeof message_0; i++) {
        struct pair pair = start_pair();
        memcpy(changed, message_0, sizeof message_0);
        changed[i] ^= 1;
        reco_status status =
            noise_read_init(&pair.responder, changed, sizeof message_0, payload, sizeof payload);
        CHECK(status == RECO_ERR_MALFORMED);
        CHECK(noise_read_init(&pair.responder, message_0, sizeof message_0, payload,
                              sizeof payload) == RECO_OK);
    }

    struct pair pair = start_pair();
    uint8_t out[256];
    CHECK(noise_write_init(&pair.initiator, payload_0, sizeof payload_0, out, sizeof out) ==
          RECO_OK);
    for (size_t i = 0; i < sizeof message_1; i++) {
        memcpy(changed, message_1, sizeof message_1);
        changed[i] ^= 1;
        CHECK(noise_read_reply(&pair.initiator, changed, sizeof message_1, payload,
                               sizeof payload) == RECO_ERR_MALFORMED);
    }
    CHECK(noise_read_reply(&pair.initiator, message_1, sizeof message_1, payload, sizeof payload) ==
          RECO_OK);
}

static void test_wrong_prologue_and_key(void) {
    struct pair pair = start_pair();
    struct noise_keypair responder = keypair(resp_static);
    struct noise_keypair stranger = keypair(init_ephemeral);
    uint8_t payload[64];

    CHECK(noise_start_responder(&pair.responder, &responder, prologue, sizeof prologue - 1) ==
          RECO_OK);
    CHECK(noise_read_init(&pair.responder, message_0, sizeof message_0, payload, sizeof payload) ==
          RECO_ERR_MALFORMED);
    CHECK(noise_start_responder(&pair.responder, &stranger, prologue, sizeof prologue) == RECO_OK);
    CHECK(noise_read_init(&pair.responder, message_0, sizeof message_0, payload, sizeof payload) ==
          RECO_ERR_MALFORMED);
}

static void test_wrong_order_and_sizes(void) {
    struct pair pair = start_pair();
    uint8_t out[256];
    uint8_t payload[64];
    CHECK(noise_write_reply(&pair.responder, payload_1, 0, out, sizeof out) ==
          RECO_ERR_INVALID_ARGUMENT);
    CHECK(noise_read_reply(&pair.initiator, message_1, sizeof message_1, payload, sizeof payload) ==
          RECO_ERR_INVALID_ARGUMENT);
    CHECK(noise_write_init(&pair.initiator, payload_0, sizeof payload_0, out,
                           NOISE_INIT_OVERHEAD) == RECO_ERR_BUFFER_TOO_SMALL);
    CHECK(noise_read_init(&pair.responder, message_0, NOISE_INIT_OVERHEAD - 1, payload,
                          sizeof payload) == RECO_ERR_MALFORMED);
}

int main(void) {
    CHECK(reco_init() == RECO_OK);
    test_published_vector();
    test_changed_messages_are_rejected();
    test_wrong_prologue_and_key();
    test_wrong_order_and_sizes();
    return TEST_RESULT();
}
