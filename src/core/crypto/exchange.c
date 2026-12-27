#include "core/crypto/exchange.h"

#include "core/wire/bytes.h"

#include <sodium.h>
#include <string.h>

#define CI_SIZE 10
#define SID_AT PACKET_HEADER_SIZE
#define START_SHARE_AT (SID_AT + CPACE_SID_SIZE)
#define START_KEY_AT (START_SHARE_AT + CPACE_SHARE_SIZE)
#define REPLY_SHARE_AT PACKET_HEADER_SIZE
#define REPLY_KEYS_AT (REPLY_SHARE_AT + CPACE_SHARE_SIZE)
#define REPLY_KEYS_SIZE (2 * EXCHANGE_KEY_SIZE)
#define REPLY_TAG_AT (REPLY_KEYS_AT + REPLY_KEYS_SIZE)
#define CONFIRM_TAG_AT PACKET_HEADER_SIZE

_Static_assert(REPLY_TAG_AT + CPACE_TAG_SIZE == PACKET_EXCHANGE_SIZE, "reply layout");
_Static_assert(CONFIRM_TAG_AT + CPACE_TAG_SIZE == PACKET_CONFIRM_SIZE, "confirm layout");

static uint8_t start_type(uint8_t purpose) {
    return purpose == EXCHANGE_JOIN ? PACKET_JOIN_START : PACKET_PAIR_START;
}

static void write_header(uint8_t *out, uint8_t type, uint32_t ticket) {
    struct packet_header header = {.type = type, .channel = ticket};
    (void)packet_write_header(&header, out, PACKET_HEADER_SIZE);
}

static reco_status start_cpace(struct exchange *exchange, const struct code *code,
                               const uint8_t *sid) {
    uint8_t channel[CI_SIZE] = {'r', 'e', 'c', 'o', PACKET_VERSION, exchange->purpose};
    write_u32(channel + 6, code->ticket);
    struct cpace_bytes password = {(const uint8_t *)code->secret, CODE_SECRET_SIZE};
    struct cpace_bytes context = {channel, sizeof channel};
    return cpace_start(&exchange->cpace, password, context, sid);
}

reco_status exchange_start(struct exchange *exchange, uint8_t purpose, const struct code *code,
                           const uint8_t *own_key) {
    if (exchange->started || exchange->answered ||
        (purpose != EXCHANGE_JOIN && purpose != EXCHANGE_PAIR)) {
        return RECO_ERR_INVALID_ARGUMENT;
    }
    exchange->purpose = purpose;
    uint8_t sid[CPACE_SID_SIZE];
    randombytes_buf(sid, sizeof sid);
    reco_status status = start_cpace(exchange, code, sid);
    if (status != RECO_OK) {
        return status;
    }
    memset(exchange->start, 0, sizeof exchange->start);
    write_header(exchange->start, start_type(purpose), code->ticket);
    memcpy(exchange->start + SID_AT, sid, sizeof sid);
    memcpy(exchange->start + START_SHARE_AT, exchange->cpace.share, CPACE_SHARE_SIZE);
    memcpy(exchange->start + START_KEY_AT, own_key, EXCHANGE_KEY_SIZE);
    exchange->started = true;
    return RECO_OK;
}

reco_status exchange_answer(struct exchange *exchange, uint8_t purpose, const struct code *code,
                            const uint8_t *own_key, const uint8_t *relay_key,
                            const uint8_t *start) {
    struct packet_header header;
    if (exchange->started || exchange->answered ||
        (purpose != EXCHANGE_JOIN && purpose != EXCHANGE_PAIR)) {
        return RECO_ERR_INVALID_ARGUMENT;
    }
    if (packet_parse(start, PACKET_EXCHANGE_SIZE, &header) != RECO_OK ||
        header.type != start_type(purpose) || header.channel != code->ticket) {
        return RECO_ERR_MALFORMED;
    }
    exchange->purpose = purpose;
    reco_status status = start_cpace(exchange, code, start + SID_AT);
    if (status != RECO_OK) {
        return status;
    }

    memset(exchange->reply, 0, sizeof exchange->reply);
    write_header(exchange->reply, (uint8_t)(start_type(purpose) + 1), code->ticket);
    memcpy(exchange->reply + REPLY_SHARE_AT, exchange->cpace.share, CPACE_SHARE_SIZE);
    memcpy(exchange->reply + REPLY_KEYS_AT, own_key, EXCHANGE_KEY_SIZE);
    memcpy(exchange->reply + REPLY_KEYS_AT + EXCHANGE_KEY_SIZE, relay_key, EXCHANGE_KEY_SIZE);

    struct cpace_bytes own = {exchange->reply + REPLY_KEYS_AT, REPLY_KEYS_SIZE};
    struct cpace_bytes peer = {start + START_KEY_AT, EXCHANGE_KEY_SIZE};
    struct cpace_keys keys;
    status = cpace_finish(&exchange->cpace, false, start + START_SHARE_AT, own, peer, &keys);
    if (status != RECO_OK) {
        cpace_wipe(&exchange->cpace);
        return status;
    }
    memcpy(exchange->reply + REPLY_TAG_AT, keys.own_tag, CPACE_TAG_SIZE);
    memcpy(exchange->expected, keys.peer_tag, CPACE_TAG_SIZE);
    memcpy(exchange->start, start, PACKET_EXCHANGE_SIZE);
    memcpy(exchange->peer, start + START_KEY_AT, EXCHANGE_KEY_SIZE);
    sodium_memzero(&keys, sizeof keys);
    exchange->answered = true;
    return RECO_OK;
}

reco_status exchange_accept_reply(struct exchange *exchange, const uint8_t *reply) {
    struct packet_header header;
    struct packet_header sent;
    if (!exchange->started || exchange->done || exchange->failed) {
        return RECO_ERR_INVALID_ARGUMENT;
    }
    if (packet_parse(reply, PACKET_EXCHANGE_SIZE, &header) != RECO_OK ||
        packet_parse(exchange->start, PACKET_EXCHANGE_SIZE, &sent) != RECO_OK ||
        header.type != start_type(exchange->purpose) + 1 || header.channel != sent.channel) {
        return RECO_ERR_MALFORMED;
    }

    struct cpace_bytes own = {exchange->start + START_KEY_AT, EXCHANGE_KEY_SIZE};
    struct cpace_bytes peer = {reply + REPLY_KEYS_AT, REPLY_KEYS_SIZE};
    struct cpace_keys keys;
    reco_status status =
        cpace_finish(&exchange->cpace, true, reply + REPLY_SHARE_AT, own, peer, &keys);
    cpace_wipe(&exchange->cpace);
    if (status != RECO_OK ||
        sodium_memcmp(keys.peer_tag, reply + REPLY_TAG_AT, CPACE_TAG_SIZE) != 0) {
        sodium_memzero(&keys, sizeof keys);
        exchange->failed = true;
        return RECO_ERR_MALFORMED;
    }
    memset(exchange->confirm, 0, sizeof exchange->confirm);
    write_header(exchange->confirm, (uint8_t)(start_type(exchange->purpose) + 2), sent.channel);
    memcpy(exchange->confirm + CONFIRM_TAG_AT, keys.own_tag, CPACE_TAG_SIZE);
    memcpy(exchange->peer, reply + REPLY_KEYS_AT, EXCHANGE_KEY_SIZE);
    memcpy(exchange->relay, reply + REPLY_KEYS_AT + EXCHANGE_KEY_SIZE, EXCHANGE_KEY_SIZE);
    sodium_memzero(&keys, sizeof keys);
    exchange->done = true;
    return RECO_OK;
}

reco_status exchange_accept_confirm(struct exchange *exchange, const uint8_t *confirm) {
    struct packet_header header;
    if (!exchange->answered || exchange->done) {
        return RECO_ERR_INVALID_ARGUMENT;
    }
    if (packet_parse(confirm, PACKET_CONFIRM_SIZE, &header) != RECO_OK ||
        header.type != start_type(exchange->purpose) + 2 ||
        sodium_memcmp(exchange->expected, confirm + CONFIRM_TAG_AT, CPACE_TAG_SIZE) != 0) {
        return RECO_ERR_MALFORMED;
    }
    sodium_memzero(exchange->expected, sizeof exchange->expected);
    exchange->done = true;
    return RECO_OK;
}

void exchange_wipe(struct exchange *exchange) {
    sodium_memzero(exchange, sizeof *exchange);
}
