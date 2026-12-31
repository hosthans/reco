#include "core/crypto/totp.h"

#include <sodium.h>
#include <string.h>

// SHA-1 is used only inside HMAC, as authenticator apps demand. libsodium does not have it.
#define SHA1_SIZE 20
#define BLOCK_SIZE 64

static uint32_t rotate(uint32_t value, unsigned bits) {
    return (value << bits) | (value >> (32 - bits));
}

static void sha1_block(uint32_t state[5], const uint8_t *block) {
    uint32_t w[80];
    for (size_t i = 0; i < 16; i++) {
        w[i] = (uint32_t)block[4 * i] << 24 | (uint32_t)block[4 * i + 1] << 16 |
               (uint32_t)block[4 * i + 2] << 8 | block[4 * i + 3];
    }
    for (size_t i = 16; i < 80; i++) {
        w[i] = rotate(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }
    uint32_t a = state[0];
    uint32_t b = state[1];
    uint32_t c = state[2];
    uint32_t d = state[3];
    uint32_t e = state[4];
    for (size_t i = 0; i < 80; i++) {
        uint32_t f = b ^ c ^ d;
        uint32_t k = i < 40 ? 0x6ed9eba1u : 0xca62c1d6u;
        if (i < 20) {
            f = (b & c) | (~b & d);
            k = 0x5a827999u;
        } else if (i >= 40 && i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8f1bbcdcu;
        }
        uint32_t next = rotate(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rotate(b, 30);
        b = a;
        a = next;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    sodium_memzero(w, sizeof w);
}

// For messages of one block and less than 56 bytes, after a key block.
static void sha1_after(const uint8_t *key_block, const uint8_t *data, size_t len, uint8_t *out) {
    uint32_t state[5] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u, 0xc3d2e1f0u};
    sha1_block(state, key_block);
    uint8_t last[BLOCK_SIZE] = {0};
    memcpy(last, data, len);
    last[len] = 0x80;
    size_t bits = (BLOCK_SIZE + len) * 8;
    last[BLOCK_SIZE - 2] = (uint8_t)(bits >> 8);
    last[BLOCK_SIZE - 1] = (uint8_t)bits;
    sha1_block(state, last);
    for (size_t i = 0; i < SHA1_SIZE; i++) {
        out[i] = (uint8_t)(state[i / 4] >> (24 - 8 * (i % 4)));
    }
    sodium_memzero(state, sizeof state);
}

void totp_code(const uint8_t *secret, uint64_t step, char *out) {
    uint8_t inner_key[BLOCK_SIZE];
    uint8_t outer_key[BLOCK_SIZE];
    for (size_t i = 0; i < BLOCK_SIZE; i++) {
        uint8_t byte = i < TOTP_SECRET_SIZE ? secret[i] : 0;
        inner_key[i] = byte ^ 0x36;
        outer_key[i] = byte ^ 0x5c;
    }
    uint8_t counter[8];
    for (size_t i = 0; i < sizeof counter; i++) {
        counter[i] = (uint8_t)(step >> (56 - 8 * i));
    }
    uint8_t inner[SHA1_SIZE];
    uint8_t mac[SHA1_SIZE];
    sha1_after(inner_key, counter, sizeof counter, inner);
    sha1_after(outer_key, inner, sizeof inner, mac);

    size_t at = mac[SHA1_SIZE - 1] & 15u;
    uint32_t value = (uint32_t)(mac[at] & 0x7f) << 24 | (uint32_t)mac[at + 1] << 16 |
                     (uint32_t)mac[at + 2] << 8 | mac[at + 3];
    for (size_t i = TOTP_DIGITS; i > 0; i--) {
        out[i - 1] = (char)('0' + value % 10);
        value /= 10;
    }
    out[TOTP_DIGITS] = '\0';
    sodium_memzero(inner_key, sizeof inner_key);
    sodium_memzero(outer_key, sizeof outer_key);
    sodium_memzero(mac, sizeof mac);
}

bool totp_check(const uint8_t *secret, uint64_t seconds, const uint8_t *digits, uint64_t *last) {
    uint64_t now = seconds / TOTP_STEP_SECONDS;
    uint64_t found = 0;
    for (uint64_t step = now > 0 ? now - 1 : 0; step <= now + 1; step++) {
        char code[TOTP_DIGITS + 1];
        totp_code(secret, step, code);
        if (sodium_memcmp(code, digits, TOTP_DIGITS) == 0 && step > *last) {
            found = step;
        }
        sodium_memzero(code, sizeof code);
    }
    if (found == 0) {
        return false;
    }
    *last = found;
    return true;
}

void totp_text(const uint8_t *secret, char *out) {
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
    uint32_t bits = 0;
    unsigned count = 0;
    size_t len = 0;
    for (size_t i = 0; i < TOTP_SECRET_SIZE; i++) {
        bits = (bits << 8 | secret[i]) & 0xfffu;
        count += 8;
        while (count >= 5) {
            count -= 5;
            out[len++] = alphabet[bits >> count & 31u];
        }
    }
    out[len] = '\0';
}
