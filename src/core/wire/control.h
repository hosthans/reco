#ifndef RECO_CORE_WIRE_CONTROL_H
#define RECO_CORE_WIRE_CONTROL_H

#include "reco/reco.h"

#include <stddef.h>
#include <stdint.h>

#define CONTROL_SIZE 40
#define CONTROL_KEY_SIZE 32

enum control_kind {
    CONTROL_PING = 1,
    CONTROL_PONG = 2,
    CONTROL_OPEN = 3,
    CONTROL_OPENED = 4,
    CONTROL_CLOSED = 5
};

enum control_reason {
    CONTROL_REASON_NONE = 0,
    CONTROL_REASON_PAIR_NOT_ALLOWED = 1,
    CONTROL_REASON_ENDPOINT_NOT_REGISTERED = 2
};

struct control_message {
    uint8_t kind;
    uint8_t reason;
    uint32_t channel;
    uint8_t public_key[CONTROL_KEY_SIZE];
};

reco_status control_parse(const uint8_t *data, size_t len, struct control_message *out);

reco_status control_write(const struct control_message *message, uint8_t *out, size_t cap);

#endif
