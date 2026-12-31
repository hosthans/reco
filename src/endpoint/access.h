#ifndef RECO_ENDPOINT_ACCESS_H
#define RECO_ENDPOINT_ACCESS_H

#include "core/crypto/totp.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ACCESS_CODE_DIGITS 6
#define ACCESS_TOKEN_SIZE 32
#define ACCESS_MESSAGE_SIZE (2 + ACCESS_TOKEN_SIZE)
#define ACCESS_CODE_LIFETIME_MS 300000
#define ACCESS_ATTEMPTS 3
#define ACCESS_MAX_FAILURES 10
#define ACCESS_LOCK_MS 3600000
#define ACCESS_MAX_LOCK_DOUBLINGS 8

enum access_kind {
    ACCESS_CODE = 1,
    ACCESS_ACCEPTED = 2,
    ACCESS_WRONG = 3,
    ACCESS_CONTINUE = 4,
    ACCESS_NEEDED = 5
};

enum access_result { ACCESS_IGNORE, ACCESS_REPLY, ACCESS_REFUSE, ACCESS_GRANTED, ACCESS_PROMPT };

struct access {
    bool verified;
    bool code_needed;
    uint8_t token[ACCESS_TOKEN_SIZE];
    uint32_t token_channel;
    char code[ACCESS_CODE_DIGITS + 1];
    uint32_t code_channel;
    uint64_t code_until;
    unsigned attempts;
    unsigned failures;
    uint32_t refused_channel;
    uint64_t paired_until;
    // With an authenticator app its codes pass too. wall_ms is the time of day.
    bool app;
    uint8_t app_secret[TOTP_SECRET_SIZE];
    uint64_t app_step;
    uint64_t wall_ms;
    uint64_t locked_until;
    unsigned locks;
};

struct access_message {
    size_t len;
    uint8_t data[ACCESS_MESSAGE_SIZE];
};

void access_new_keys(struct access *access);

void access_forget(struct access *access);

void access_hello(const struct access *access, uint32_t channel, struct access_message *out);

bool access_enter(struct access *access, const char *digits, struct access_message *out);

enum access_result access_client(struct access *access, uint32_t channel, const uint8_t *data,
                                 size_t len);

enum access_result access_host(struct access *access, uint32_t channel, uint64_t now,
                               const uint8_t *data, size_t len, struct access_message *out);

bool access_expired(struct access *access, uint32_t channel, uint64_t now);

#endif
