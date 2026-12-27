#include "core/wire/control.h"

#include "core/wire/bytes.h"
#include "reco/reco.h"
#include <stdbool.h>
#include <string.h>

static bool key_is_zero(const uint8_t *key) {
    for (int i = 0; i < CONTROL_KEY_SIZE; i++) {
        if (key[i] != 0) {
            return false;
        }
    }
    return true;
}

reco_status control_parse(const uint8_t *data, size_t len, struct control_message *out) {
    if (len != CONTROL_SIZE || *(data + 2) != 0 || *(data + 3) != 0) {
        return RECO_ERR_MALFORMED;
    }

    struct control_message message = {
        .kind = *data, .reason = *(data + 1), .channel = read_u32(data + 4)};

    memcpy(message.public_key, data + 8, CONTROL_KEY_SIZE);

    // check over bytes based on key
    switch (message.kind) {
    case CONTROL_PING:
    case CONTROL_PONG:
        if (message.reason != 0 || message.channel != 0 || !key_is_zero(message.public_key)) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case CONTROL_OPEN:
        if (message.reason != 0 || message.channel != 0) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case CONTROL_OPENED:
        if (message.reason != 0 || message.channel == 0) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case CONTROL_CLOSED:
        if (message.reason < CONTROL_REASON_PAIR_NOT_ALLOWED ||
            message.reason > CONTROL_REASON_ENDPOINT_FORGOTTEN) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case CONTROL_CLOSE:
        if (message.reason != 0 || message.channel == 0) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case CONTROL_ALLOW:
    case CONTROL_ALLOWED:
    case CONTROL_REVOKE:
        if (message.reason != 0 || message.channel != 0 || key_is_zero(message.public_key)) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case CONTROL_OFFER:
        if (message.reason != 0 || message.channel != 0 || !key_is_zero(message.public_key)) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case CONTROL_SLOT:
        if (message.reason != 0 || message.channel == 0 || !key_is_zero(message.public_key)) {
            return RECO_ERR_MALFORMED;
        }
        break;
    default:
        return RECO_ERR_MALFORMED;
    }
    *out = message;
    return RECO_OK;
}

reco_status control_write(const struct control_message *message, uint8_t *out, size_t cap) {
    if (cap < CONTROL_SIZE) {
        return RECO_ERR_BUFFER_TOO_SMALL;
    }

    out[0] = message->kind;
    out[1] = message->reason;
    out[2] = 0;
    out[3] = 0;
    write_u32(out + 4, message->channel);

    // public key out + 8
    memcpy(out + 8, message->public_key, CONTROL_KEY_SIZE);

    return RECO_OK;
}
