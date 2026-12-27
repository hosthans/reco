#ifndef RECO_CORE_CRYPTO_EXCHANGE_H
#define RECO_CORE_CRYPTO_EXCHANGE_H

#include "core/crypto/code.h"
#include "core/crypto/cpace.h"
#include "core/wire/packet.h"
#include "reco/reco.h"

#include <stdbool.h>
#include <stdint.h>

#define EXCHANGE_KEY_SIZE 32

enum exchange_purpose { EXCHANGE_JOIN = 1, EXCHANGE_PAIR = 2 };

struct exchange {
    uint8_t purpose;
    bool started;
    bool answered;
    bool done;
    bool failed;
    struct cpace cpace;
    uint8_t start[PACKET_EXCHANGE_SIZE];
    uint8_t reply[PACKET_EXCHANGE_SIZE];
    uint8_t confirm[PACKET_CONFIRM_SIZE];
    uint8_t expected[CPACE_TAG_SIZE];
    uint8_t peer[EXCHANGE_KEY_SIZE];
    uint8_t relay[EXCHANGE_KEY_SIZE];
};

reco_status exchange_start(struct exchange *exchange, uint8_t purpose, const struct code *code,
                           const uint8_t *own_key);

reco_status exchange_answer(struct exchange *exchange, uint8_t purpose, const struct code *code,
                            const uint8_t *own_key, const uint8_t *relay_key, const uint8_t *start);

reco_status exchange_accept_reply(struct exchange *exchange, const uint8_t *reply);

reco_status exchange_accept_confirm(struct exchange *exchange, const uint8_t *confirm);

void exchange_wipe(struct exchange *exchange);

#endif
