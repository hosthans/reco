#ifndef RECO_TEST_SEEDED_H
#define RECO_TEST_SEEDED_H

#include "core/wire/bytes.h"

#include <sodium.h>
#include <stdbool.h>
#include <string.h>

static uint8_t seed_of_random[randombytes_SEEDBYTES];
static uint64_t random_calls;

static inline void deterministic_buf(void *const buf, const size_t size) {
    uint8_t seed[randombytes_SEEDBYTES];
    memcpy(seed, seed_of_random, sizeof seed);
    write_u64(seed + 8, random_calls++);
    randombytes_buf_deterministic(buf, size, seed);
}

static inline uint32_t deterministic_random(void) {
    uint8_t bytes[4];
    deterministic_buf(bytes, sizeof bytes);
    return read_u32(bytes);
}

static inline const char *deterministic_name(void) {
    return "seeded";
}

static struct randombytes_implementation seeded = {
    .implementation_name = deterministic_name,
    .random = deterministic_random,
    .buf = deterministic_buf,
};

static inline void reseed(uint32_t seed) {
    write_u32(seed_of_random, seed);
    random_calls = 0;
}

static inline bool seeded_install(void) {
    reseed(0);
    return randombytes_set_implementation(&seeded) == 0;
}

#endif
