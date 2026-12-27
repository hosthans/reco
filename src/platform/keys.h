#ifndef RECO_PLATFORM_KEYS_H
#define RECO_PLATFORM_KEYS_H

#include <stdint.h>

#define KEYS_SECRET_SIZE 32

int keys_create(const char *path, uint8_t *secret_key);

int keys_load(const char *path, uint8_t *secret_key);

#endif
