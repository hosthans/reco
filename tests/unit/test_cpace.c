#include "core/crypto/code.h"
#include "core/crypto/cpace.h"
#include "test.h"

#include <string.h>

static const uint8_t password[] = {0x50, 0x61, 0x73, 0x73, 0x77, 0x6f, 0x72, 0x64};
static const uint8_t channel[] = {0x0b, 0x41, 0x5f, 0x69, 0x6e, 0x69, 0x74, 0x69,
                                  0x61, 0x74, 0x6f, 0x72, 0x0b, 0x42, 0x5f, 0x72,
                                  0x65, 0x73, 0x70, 0x6f, 0x6e, 0x64, 0x65, 0x72};
static const uint8_t session_id[] = {0x7e, 0x4b, 0x47, 0x91, 0xd6, 0xa8, 0xef, 0x01,
                                     0x9b, 0x93, 0x6c, 0x79, 0xfb, 0x7f, 0x2c, 0x57};
static const uint8_t scalar_a[] = {0xda, 0x3d, 0x23, 0x70, 0x0a, 0x9e, 0x56, 0x99, 0x25, 0x8a, 0xef,
                                   0x94, 0xdc, 0x06, 0x0d, 0xfd, 0xa5, 0xeb, 0xb6, 0x1f, 0x02, 0xa5,
                                   0xea, 0x77, 0xfa, 0xd5, 0x3f, 0x4f, 0xf0, 0x97, 0x6d, 0x08};
static const uint8_t scalar_b[] = {0xd2, 0x31, 0x6b, 0x45, 0x47, 0x18, 0xc3, 0x53, 0x62, 0xd8, 0x3d,
                                   0x69, 0xdf, 0x63, 0x20, 0xf3, 0x85, 0x78, 0xed, 0x59, 0x84, 0x65,
                                   0x14, 0x35, 0xe2, 0x94, 0x97, 0x62, 0xd9, 0x00, 0xb8, 0x0d};
static const uint8_t data_a[] = {0x41, 0x44, 0x61};
static const uint8_t data_b[] = {0x41, 0x44, 0x62};
static const uint8_t share_a[] = {0xd6, 0xba, 0xc4, 0x80, 0xf2, 0xc3, 0x86, 0xc3, 0x94, 0xef, 0xc7,
                                  0xc4, 0x7a, 0xdb, 0x99, 0x25, 0xdc, 0xd2, 0x63, 0x0b, 0x64, 0xf2,
                                  0x40, 0xc5, 0x0f, 0x8d, 0x0e, 0xec, 0x48, 0x2b, 0x91, 0x57};
static const uint8_t share_b[] = {0x3e, 0xa7, 0xe0, 0xb1, 0x95, 0x60, 0xd7, 0xc0, 0xb0, 0xf5, 0x73,
                                  0x4f, 0x63, 0xb9, 0x55, 0x28, 0x6d, 0xfa, 0x82, 0x32, 0xb5, 0xeb,
                                  0xe6, 0x33, 0x24, 0xe2, 0xd9, 0xe7, 0x43, 0x3f, 0x72, 0x58};
static const uint8_t key[] = {
    0xb6, 0x9e, 0xff, 0xbf, 0x61, 0xb5, 0x1d, 0x56, 0x40, 0x1c, 0x0f, 0x65, 0x60, 0x1a, 0xbe, 0x42,
    0x8d, 0xe8, 0x20, 0x6f, 0xea, 0xaf, 0x0e, 0x32, 0x19, 0x88, 0x96, 0xdc, 0xae, 0x7b, 0x35, 0xcd,
    0x2b, 0x38, 0x95, 0x0a, 0x39, 0xdf, 0xd5, 0xd4, 0xa7, 0x91, 0x64, 0x61, 0x4c, 0x29, 0x84, 0xf7,
    0xda, 0xa4, 0x60, 0xb5, 0x88, 0xc1, 0xe8, 0x0c, 0x3f, 0xa2, 0x06, 0x8a, 0xf7, 0x90, 0x04, 0x47};

#define BYTES(a) ((struct cpace_bytes){(a), sizeof(a)})

static struct cpace with_scalar(const uint8_t *scalar) {
    struct cpace cpace = {.has_scalar = true};
    memcpy(cpace.scalar, scalar, CPACE_SCALAR_SIZE);
    return cpace;
}

static void test_published_vector(void) {
    struct cpace a = with_scalar(scalar_a);
    struct cpace b = with_scalar(scalar_b);
    CHECK(cpace_start(&a, BYTES(password), BYTES(channel), session_id) == RECO_OK);
    CHECK(cpace_start(&b, BYTES(password), BYTES(channel), session_id) == RECO_OK);
    CHECK(memcmp(a.share, share_a, sizeof share_a) == 0);
    CHECK(memcmp(b.share, share_b, sizeof share_b) == 0);
    struct cpace_keys first, second;
    CHECK(cpace_finish(&a, true, share_b, BYTES(data_a), BYTES(data_b), &first) == RECO_OK);
    CHECK(cpace_finish(&b, false, share_a, BYTES(data_b), BYTES(data_a), &second) == RECO_OK);
    CHECK(memcmp(first.isk, key, sizeof key) == 0);
    CHECK(memcmp(second.isk, key, sizeof key) == 0);
    CHECK(memcmp(first.own_tag, second.peer_tag, CPACE_TAG_SIZE) == 0);
    CHECK(memcmp(first.peer_tag, second.own_tag, CPACE_TAG_SIZE) == 0);
    CHECK(memcmp(first.own_tag, first.peer_tag, CPACE_TAG_SIZE) != 0);
}

static void pair_up(const char *first_password, const char *second_password,
                    struct cpace_keys *first, struct cpace_keys *second) {
    struct cpace a = {0};
    struct cpace b = {0};
    struct cpace_bytes pa = {(const uint8_t *)first_password, strlen(first_password)};
    struct cpace_bytes pb = {(const uint8_t *)second_password, strlen(second_password)};
    CHECK(cpace_start(&a, pa, BYTES(channel), session_id) == RECO_OK);
    CHECK(cpace_start(&b, pb, BYTES(channel), session_id) == RECO_OK);
    uint8_t ya[CPACE_SHARE_SIZE], yb[CPACE_SHARE_SIZE];
    memcpy(ya, a.share, sizeof ya);
    memcpy(yb, b.share, sizeof yb);
    CHECK(cpace_finish(&a, true, yb, BYTES(data_a), BYTES(data_b), first) == RECO_OK);
    CHECK(cpace_finish(&b, false, ya, BYTES(data_b), BYTES(data_a), second) == RECO_OK);
}

static void test_wrong_password_gives_other_tags(void) {
    struct cpace_keys first, second;
    pair_up("K7QM4TXR", "K7QM4TXR", &first, &second);
    CHECK(memcmp(first.peer_tag, second.own_tag, CPACE_TAG_SIZE) == 0);
    pair_up("K7QM4TXR", "K7QM4TXS", &first, &second);
    CHECK(memcmp(first.peer_tag, second.own_tag, CPACE_TAG_SIZE) != 0);
    CHECK(memcmp(first.isk, second.isk, CPACE_KEY_SIZE) != 0);
}

static void test_bad_input(void) {
    struct cpace cpace = {0};
    struct cpace_keys keys;
    const uint8_t neutral[CPACE_SHARE_SIZE] = {0};
    uint8_t invalid[CPACE_SHARE_SIZE];
    memset(invalid, 0xff, sizeof invalid);
    CHECK(cpace_finish(&cpace, true, share_b, BYTES(data_a), BYTES(data_b), &keys) ==
          RECO_ERR_INVALID_ARGUMENT);
    CHECK(cpace_start(&cpace, BYTES(password), BYTES(channel), session_id) == RECO_OK);
    CHECK(cpace_start(&cpace, BYTES(password), BYTES(channel), session_id) ==
          RECO_ERR_INVALID_ARGUMENT);
    CHECK(cpace_finish(&cpace, true, neutral, BYTES(data_a), BYTES(data_b), &keys) ==
          RECO_ERR_MALFORMED);
    CHECK(cpace_finish(&cpace, true, invalid, BYTES(data_a), BYTES(data_b), &keys) ==
          RECO_ERR_MALFORMED);
    CHECK(cpace_finish(&cpace, true, share_b, BYTES(data_a), BYTES(data_b), &keys) == RECO_OK);
    CHECK(!cpace.started && !cpace.has_scalar);
}

static void test_code_text(void) {
    struct code code = {.ticket = code_new_ticket()};
    code_new_secret(&code);
    char text[CODE_TEXT_SIZE];
    struct code read;
    CHECK(code_format(&code, text));
    CHECK(strlen(text) == CODE_TEXT_SIZE - 1);
    CHECK(code_parse(text, &read));
    CHECK(read.ticket == code.ticket && strcmp(read.secret, code.secret) == 0);

    CHECK(code_parse("r8f2-k7qm-4txr", &read));
    CHECK(strcmp(read.secret, "K7QM4TXR") == 0);
    CHECK(code_format(&read, text) && strcmp(text, "R8F2-K7QM-4TXR") == 0);
    CHECK(code_parse("R8F2 oOiI lL00", &read));
    CHECK(strcmp(read.secret, "00111100") == 0);

    CHECK(!code_parse("", &read));
    CHECK(!code_parse("R8F2-K7QM-4TX", &read));
    CHECK(!code_parse("R8F2-K7QM-4TXRR", &read));
    CHECK(!code_parse("R8F2-K7QM-4TXU", &read));
    CHECK(!code_parse("0000-K7QM-4TXR", &read));
    CHECK(read.ticket == 0 && read.secret[0] == '\0');
}

int main(void) {
    CHECK(reco_init() == RECO_OK);
    test_published_vector();
    test_wrong_password_gives_other_tags();
    test_bad_input();
    test_code_text();
    return TEST_RESULT();
}
