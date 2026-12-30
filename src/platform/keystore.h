#ifndef RECO_PLATFORM_KEYSTORE_H
#define RECO_PLATFORM_KEYSTORE_H

#include <stddef.h>
#include <stdint.h>

#define KEYSTORE_KEY_SIZE 32
#define KEYSTORE_REF_SIZE 1024

struct keystore {
    int (*wrap)(const uint8_t *key, char *ref, size_t cap);
    int (*unwrap)(const char *ref, uint8_t *key);
};

extern const struct keystore keystore_system;

#endif
