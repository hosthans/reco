#include "endpoint/internal.h"

#include "core/wire/bytes.h"
#include "platform/log.h"

#include <sodium.h>
#include <string.h>

static size_t copy_out(struct endpoint_output *out, const uint8_t *data, size_t len) {
    out->len = len;
    memcpy(out->data, data, len);
    return 1;
}

void endpoint_start_join(struct endpoint *endpoint, const struct code *code) {
    endpoint->pairing.purpose = EXCHANGE_JOIN;
    endpoint->pairing.code = *code;
    endpoint->state = ENDPOINT_PAIRING;
}

void endpoint_start_pair(struct endpoint *endpoint, const struct code *code) {
    endpoint->pairing.purpose = EXCHANGE_PAIR;
    endpoint->pairing.code = *code;
    endpoint->state = ENDPOINT_PAIRING;
}

void endpoint_start_offer(struct endpoint *endpoint) {
    endpoint->pairing.offering = true;
}

void endpoint_start_unpair(struct endpoint *endpoint) {
    endpoint->pairing.unpairing = true;
}

size_t pairing_send_start(struct endpoint *endpoint, struct endpoint_output *out) {
    copy_out(out, endpoint->pairing.exchange.start, PACKET_EXCHANGE_SIZE);
    write_u64(out->data + 8, endpoint->cookie);
    return 1;
}

static size_t give_up(struct endpoint *endpoint, const char *reason) {
    log_warn("%s", reason);
    endpoint->failed = true;
    endpoint->state = ENDPOINT_CLOSED;
    return 0;
}

static size_t reject_code(struct endpoint *endpoint, uint32_t ticket, struct endpoint_output *out) {
    give_up(endpoint, "wrong code, ask for a new one");
    if (endpoint->pairing.purpose != EXCHANGE_PAIR) {
        return 0;
    }
    struct packet_header header = {.type = PACKET_PAIR_CONFIRM, .channel = ticket};
    memset(out->data, 0, PACKET_CONFIRM_SIZE);
    out->len = PACKET_CONFIRM_SIZE;
    return packet_write_header(&header, out->data, sizeof out->data) == RECO_OK ? 1 : 0;
}

static size_t handle_reply(struct endpoint *endpoint, const struct packet_header *header,
                           const uint8_t *data, uint64_t now, struct endpoint_output *out) {
    struct pairing *pairing = &endpoint->pairing;
    uint8_t expected = pairing->purpose == EXCHANGE_JOIN ? PACKET_JOIN_REPLY : PACKET_PAIR_REPLY;
    if (endpoint->state != ENDPOINT_PAIRING || header->type != expected ||
        header->channel != pairing->code.ticket) {
        log_debug("drop: reply to a pairing that does not run");
        return 0;
    }
    if (exchange_accept_reply(&pairing->exchange, data) != RECO_OK) {
        return reject_code(endpoint, header->channel, out);
    }
    memcpy(endpoint->relay_key, pairing->exchange.relay, NOISE_KEY_SIZE);
    if (pairing->purpose == EXCHANGE_PAIR) {
        memcpy(endpoint->peer, pairing->exchange.peer, NOISE_KEY_SIZE);
    }
    code_wipe(&pairing->code);
    pairing->confirm_pending = true;
    pairing->confirm_sent = true;
    pairing->attempts = 0;
    endpoint->state = ENDPOINT_REGISTERING;
    endpoint->retry_at = now;
    log_info("the code is right, registering");
    return copy_out(out, pairing->exchange.confirm, PACKET_CONFIRM_SIZE);
}

static size_t handle_start(struct endpoint *endpoint, const struct packet_header *header,
                           const uint8_t *data, struct endpoint_output *out) {
    struct pairing *pairing = &endpoint->pairing;
    if (!pairing->offering || header->channel != pairing->code.ticket) {
        log_debug("drop: pair start without an offer");
        return 0;
    }
    if (pairing->exchange.answered) {
        if (memcmp(data, pairing->exchange.start, PACKET_EXCHANGE_SIZE) != 0) {
            return 0;
        }
    } else if (exchange_answer(&pairing->exchange, EXCHANGE_PAIR, &pairing->code,
                               endpoint->identity.public_key, endpoint->relay_key,
                               data) != RECO_OK) {
        exchange_wipe(&pairing->exchange);
        return 0;
    }
    return copy_out(out, pairing->exchange.reply, PACKET_EXCHANGE_SIZE);
}

static size_t send_allow(struct endpoint *endpoint, uint64_t now, struct endpoint_output *out) {
    struct control_message allow = {.kind = CONTROL_ALLOW};
    memcpy(allow.public_key, endpoint->peer, CONTROL_KEY_SIZE);
    endpoint->pairing.retry_at = endpoint_retry_time(now);
    return endpoint_send_control(endpoint, &allow, out);
}

static size_t handle_confirm(struct endpoint *endpoint, const struct packet_header *header,
                             const uint8_t *data, uint64_t now, struct endpoint_output *out) {
    struct pairing *pairing = &endpoint->pairing;
    if (!pairing->offering || header->channel != pairing->code.ticket ||
        !pairing->exchange.answered) {
        return 0;
    }
    if (exchange_accept_confirm(&pairing->exchange, data) != RECO_OK) {
        log_warn("pairing failed, the other side had a wrong code");
        log_event("problem", "wrong-code");
        exchange_wipe(&pairing->exchange);
        code_wipe(&pairing->code);
        pairing->failures++;
        pairing->retry_at = now;
        return 0;
    }
    memcpy(pairing->candidate, pairing->exchange.peer, NOISE_KEY_SIZE);
    exchange_wipe(&pairing->exchange);
    code_wipe(&pairing->code);
    pairing->approval_pending = true;
    pairing->approval_until = now + ENDPOINT_APPROVAL_MS;
    if (!pairing->ask) {
        return pairing_approve(endpoint, true, now, out);
    }
    char fingerprint[ENDPOINT_FINGERPRINT_SIZE];
    endpoint_fingerprint(pairing->candidate, fingerprint);
    log_info("client %s wants to pair, allow it? [y/N]", fingerprint);
    log_event("approve", fingerprint);
    return 0;
}

size_t pairing_approve(struct endpoint *endpoint, bool yes, uint64_t now,
                       struct endpoint_output *out) {
    struct pairing *pairing = &endpoint->pairing;
    if (!pairing->approval_pending) {
        return 0;
    }
    pairing->approval_pending = false;
    if (!yes || now >= pairing->approval_until) {
        log_warn("the client was not allowed");
        log_event("rejected", "-");
        sodium_memzero(pairing->candidate, sizeof pairing->candidate);
        pairing->failures++;
        pairing->retry_at = now;
        return 0;
    }
    memcpy(endpoint->peer, pairing->candidate, NOISE_KEY_SIZE);
    pairing->offering = false;
    pairing->allow_pending = true;
    endpoint->access.paired_until = now + ENDPOINT_PAIRED_MS;
    char fingerprint[ENDPOINT_FINGERPRINT_SIZE];
    endpoint_fingerprint(endpoint->peer, fingerprint);
    log_info("paired with %s", fingerprint);
    log_event("paired", fingerprint);
    return send_allow(endpoint, now, out);
}

size_t pairing_handle_packet(struct endpoint *endpoint, const struct packet_header *header,
                             const uint8_t *data, uint64_t now, struct endpoint_output *out) {
    if (header->type == PACKET_PAIR_START) {
        return handle_start(endpoint, header, data, out);
    }
    if (header->type == PACKET_PAIR_CONFIRM) {
        return handle_confirm(endpoint, header, data, now, out);
    }
    return handle_reply(endpoint, header, data, now, out);
}

size_t pairing_handle_control(struct endpoint *endpoint, const struct control_message *message,
                              uint64_t now) {
    struct pairing *pairing = &endpoint->pairing;
    if (message->kind == CONTROL_SLOT) {
        if (!pairing->offering || pairing->approval_pending || pairing->code.ticket != 0) {
            return 0;
        }
        exchange_wipe(&pairing->exchange);
        pairing->code.ticket = message->channel;
        code_new_secret(&pairing->code);
        pairing->until = now + ENDPOINT_OFFER_MS;
        char text[CODE_TEXT_SIZE];
        if (code_format(&pairing->code, text)) {
            log_info("pair code, valid for 5 minutes: %s", text);
            log_event("pair-code", text);
        }
        sodium_memzero(text, sizeof text);
        return 0;
    }
    if (message->kind == CONTROL_ALLOWED && pairing->allow_pending &&
        sodium_memcmp(message->public_key, endpoint->peer, CONTROL_KEY_SIZE) == 0) {
        pairing->allow_pending = false;
        endpoint->changed = true;
        log_info("the relay allows the new pair");
    }
    return 0;
}

static size_t tick_pairing(struct endpoint *endpoint, uint64_t now, struct endpoint_output *out) {
    struct pairing *pairing = &endpoint->pairing;
    if (now < endpoint->retry_at) {
        return 0;
    }
    if (pairing->attempts >= ENDPOINT_MAX_PAIR_ATTEMPTS) {
        return give_up(endpoint, "no answer, check the address of the relay and the code");
    }
    if (!pairing->exchange.started &&
        exchange_start(&pairing->exchange, pairing->purpose, &pairing->code,
                       endpoint->identity.public_key) != RECO_OK) {
        return give_up(endpoint, "cannot start pairing");
    }
    pairing->attempts++;
    endpoint->retry_at = endpoint_retry_time(now);
    return pairing_send_start(endpoint, out);
}

size_t pairing_tick(struct endpoint *endpoint, uint64_t now, struct endpoint_output *out) {
    struct pairing *pairing = &endpoint->pairing;
    if (pairing->approval_pending && now >= pairing->approval_until) {
        return pairing_approve(endpoint, false, now, out);
    }
    if (endpoint->state == ENDPOINT_PAIRING) {
        return tick_pairing(endpoint, now, out);
    }
    if (endpoint->state == ENDPOINT_REGISTERING) {
        if (!pairing->confirm_pending || now < endpoint->retry_at) {
            return 0;
        }
        if (pairing->confirm_sent) {
            pairing->confirm_sent = false;
            return 0;
        }
        if (pairing->attempts >= ENDPOINT_MAX_PAIR_ATTEMPTS) {
            return give_up(endpoint, "the other side did not admit us");
        }
        pairing->attempts++;
        pairing->confirm_sent = true;
        return copy_out(out, pairing->exchange.confirm, PACKET_CONFIRM_SIZE);
    }
    if (endpoint->state != ENDPOINT_REGISTERED && endpoint->state != ENDPOINT_CONNECTED) {
        return 0;
    }

    if (pairing->unpairing && now >= pairing->retry_at) {
        if (pairing->attempts >= ENDPOINT_MAX_HANDSHAKES) {
            return give_up(endpoint, "the relay did not confirm the removal");
        }
        pairing->attempts++;
        pairing->retry_at = endpoint_retry_time(now);
        struct control_message revoke = {.kind = CONTROL_REVOKE};
        memcpy(revoke.public_key, endpoint->peer, CONTROL_KEY_SIZE);
        return endpoint_send_control(endpoint, &revoke, out);
    }
    if (pairing->allow_pending && now >= pairing->retry_at) {
        return send_allow(endpoint, now, out);
    }
    if (!pairing->offering || pairing->approval_pending) {
        return 0;
    }
    if (pairing->code.ticket != 0 && now >= pairing->until) {
        log_info("the pair code expired");
        log_event("problem", "code-expired");
        exchange_wipe(&pairing->exchange);
        code_wipe(&pairing->code);
        pairing->failures++;
        pairing->retry_at = now;
    }
    if (pairing->code.ticket != 0 || now < pairing->retry_at) {
        return 0;
    }
    if (pairing->failures >= ENDPOINT_MAX_PAIR_FAILURES) {
        return give_up(endpoint, "too many failed pairings, start again");
    }
    pairing->retry_at = endpoint_retry_time(now);
    struct control_message offer = {.kind = CONTROL_OFFER};
    return endpoint_send_control(endpoint, &offer, out);
}

uint64_t pairing_next_tick(const struct endpoint *endpoint) {
    const struct pairing *pairing = &endpoint->pairing;
    if (endpoint->state == ENDPOINT_PAIRING) {
        return endpoint->retry_at;
    }
    if (endpoint->state != ENDPOINT_REGISTERED && endpoint->state != ENDPOINT_CONNECTED) {
        return ENDPOINT_NEVER;
    }
    if (pairing->unpairing || pairing->allow_pending) {
        return pairing->retry_at;
    }
    if (pairing->approval_pending) {
        return pairing->approval_until;
    }
    if (!pairing->offering) {
        return ENDPOINT_NEVER;
    }
    return pairing->code.ticket != 0 ? pairing->until : pairing->retry_at;
}
