#include "relay/internal.h"

#include "platform/log.h"

#include <sodium.h>
#include <string.h>

void relay_invite(struct relay *relay, const struct code *code, uint64_t until) {
    struct relay_join *join = &relay->join;
    if (join->code.ticket == code->ticket &&
        sodium_memcmp(join->code.secret, code->secret, CODE_SECRET_SIZE) == 0) {
        return;
    }
    sodium_memzero(join, sizeof *join);
    join->code = *code;
    join->until = until;
    join->active = true;
}

static size_t send_packet(struct relay_output *out, const struct sockaddr_in *to,
                          const uint8_t *data, size_t len) {
    out->to = *to;
    out->len = len;
    memcpy(out->data, data, len);
    return 1;
}

size_t relay_handle_join(struct relay *relay, const struct packet_header *header,
                         const uint8_t *data, const struct sockaddr_in *from, uint64_t now,
                         struct relay_output *out) {
    struct relay_join *join = &relay->join;
    if (!join->active || header->channel != join->code.ticket || now >= join->until) {
        log_debug("drop: join without an open invite");
        return 0;
    }

    if (header->type == PACKET_JOIN_START) {
        if (join->exchange.answered) {
            if (memcmp(data, join->exchange.start, PACKET_EXCHANGE_SIZE) != 0) {
                log_warn("join: the code was already used");
                return 0;
            }
        } else if (exchange_answer(&join->exchange, EXCHANGE_JOIN, &join->code,
                                   relay->identity.public_key, relay->identity.public_key,
                                   data) != RECO_OK) {
            exchange_wipe(&join->exchange);
            return 0;
        } else {
            relay->invite_used = true;
        }
        return send_packet(out, from, join->exchange.reply, PACKET_EXCHANGE_SIZE);
    }

    if (header->type != PACKET_JOIN_CONFIRM || !join->exchange.answered ||
        exchange_accept_confirm(&join->exchange, data) != RECO_OK) {
        return 0;
    }
    if (!relay_add_member(relay, join->exchange.peer, true)) {
        log_warn("join: the list of keys is full");
        return 0;
    }
    struct relay_member *joined = relay_find_member(relay, join->exchange.peer);
    if (joined != NULL && join->name[0] != '\0') {
        snprintf(joined->name, sizeof joined->name, "%s", join->name);
    }
    relay->changed = true;
    join->active = false;
    sodium_memzero(join->code.secret, sizeof join->code.secret);
    log_info("host %02x%02x%02x%02x joined", join->exchange.peer[0], join->exchange.peer[1],
             join->exchange.peer[2], join->exchange.peer[3]);
    return 0;
}

static struct relay_offer *find_offer(struct relay *relay, uint32_t ticket, uint64_t now) {
    for (size_t i = 0; i < RELAY_MAX_OFFERS; i++) {
        struct relay_offer *offer = &relay->offers[i];
        if (offer->used && offer->ticket == ticket && now < offer->until) {
            return offer;
        }
    }
    return NULL;
}

static void drop_offers(struct relay *relay, const uint8_t *host) {
    for (size_t i = 0; i < RELAY_MAX_OFFERS; i++) {
        struct relay_offer *offer = &relay->offers[i];
        if (offer->used && memcmp(offer->host, host, RELAY_KEY_SIZE) == 0) {
            offer->used = false;
        }
    }
}

size_t relay_handle_pair(struct relay *relay, const struct packet_header *header,
                         const uint8_t *data, size_t len, const struct sockaddr_in *from,
                         uint64_t now, struct relay_output *out) {
    struct relay_offer *offer = find_offer(relay, header->channel, now);
    if (offer == NULL) {
        log_debug("drop: pair packet without an offer");
        return 0;
    }
    struct relay_endpoint *host = relay_find(relay, offer->host);
    if (host == NULL || !host->reachable) {
        return 0;
    }

    if (header->type == PACKET_PAIR_START) {
        if (!offer->taken) {
            offer->taken = true;
            offer->client = *from;
            memcpy(offer->start, data, sizeof offer->start);
        } else if (!relay_same_address(from, &offer->client) ||
                   memcmp(data, offer->start, sizeof offer->start) != 0) {
            log_info("pair: the code was already used");
            return 0;
        }
        return send_packet(out, &host->address, data, len);
    }
    if (!offer->taken) {
        return 0;
    }
    if (header->type == PACKET_PAIR_REPLY && relay_same_address(from, &host->address)) {
        return send_packet(out, &offer->client, data, len);
    }
    if (header->type == PACKET_PAIR_CONFIRM && relay_same_address(from, &offer->client)) {
        return send_packet(out, &host->address, data, len);
    }
    return 0;
}

static bool is_host(struct relay *relay, const uint8_t *public_key) {
    const struct relay_member *member = relay_find_member(relay, public_key);
    return member != NULL && member->host;
}

size_t relay_offer(struct relay *relay, struct relay_endpoint *sender, uint64_t now,
                   struct relay_output *out) {
    if (!is_host(relay, sender->public_key)) {
        log_info("offer rejected: not a host");
        return 0;
    }
    struct relay_offer *offer = NULL;
    for (size_t i = 0; i < RELAY_MAX_OFFERS; i++) {
        struct relay_offer *candidate = &relay->offers[i];
        bool own =
            candidate->used && memcmp(candidate->host, sender->public_key, RELAY_KEY_SIZE) == 0;
        if (own) {
            offer = candidate;
            break;
        }
        if (offer == NULL && (!candidate->used || now >= candidate->until)) {
            offer = candidate;
        }
    }
    if (offer == NULL) {
        log_warn("offer rejected: too many open offers");
        return 0;
    }

    bool repeated = offer->used && !offer->taken && now < offer->until &&
                    memcmp(offer->host, sender->public_key, RELAY_KEY_SIZE) == 0;
    if (!repeated) {
        uint32_t ticket = code_new_ticket();
        while (find_offer(relay, ticket, now) != NULL) {
            ticket = code_new_ticket();
        }
        *offer =
            (struct relay_offer){.used = true, .ticket = ticket, .until = now + RELAY_OFFER_MS};
        memcpy(offer->host, sender->public_key, RELAY_KEY_SIZE);
    }
    struct control_message slot = {.kind = CONTROL_SLOT, .channel = offer->ticket};
    return relay_write_control(out, sender, &slot) ? 1 : 0;
}

static bool has_room_for_pair(const struct relay *relay, const uint8_t *host) {
    size_t used = 0;
    size_t own = 0;
    for (size_t i = 0; i < RELAY_MAX_PAIRS; i++) {
        const struct relay_pair *pair = &relay->pairs[i];
        if (pair->used) {
            used++;
            own += memcmp(pair->host, host, RELAY_KEY_SIZE) == 0 ? 1u : 0u;
        }
    }
    return used < RELAY_MAX_PAIRS && own < RELAY_MAX_PAIRS_PER_HOST;
}

size_t relay_allow(struct relay *relay, struct relay_endpoint *sender,
                   const struct control_message *message, struct relay_output *out) {
    if (!is_host(relay, sender->public_key) ||
        memcmp(message->public_key, sender->public_key, RELAY_KEY_SIZE) == 0) {
        log_info("allow rejected");
        return 0;
    }
    if (!relay_pair_allowed(relay, message->public_key, sender->public_key) &&
        !has_room_for_pair(relay, sender->public_key)) {
        log_warn("allow rejected: no room for another client of this host");
        return 0;
    }
    const struct relay_member *member = relay_find_member(relay, message->public_key);
    if ((member == NULL && !relay_add_member(relay, message->public_key, false)) ||
        !relay_allow_pair(relay, message->public_key, sender->public_key)) {
        log_warn("allow rejected: the lists are full");
        return 0;
    }
    relay->changed = true;
    drop_offers(relay, sender->public_key);
    log_info("pair allowed");
    struct control_message allowed = {.kind = CONTROL_ALLOWED};
    memcpy(allowed.public_key, message->public_key, RELAY_KEY_SIZE);
    return relay_write_control(out, sender, &allowed) ? 1 : 0;
}

static bool between(const uint8_t *first, const uint8_t *second, const uint8_t *a,
                    const uint8_t *b) {
    return (memcmp(first, a, RELAY_KEY_SIZE) == 0 && memcmp(second, b, RELAY_KEY_SIZE) == 0) ||
           (memcmp(first, b, RELAY_KEY_SIZE) == 0 && memcmp(second, a, RELAY_KEY_SIZE) == 0);
}

static void forget_client(struct relay *relay, const uint8_t *public_key) {
    struct relay_member *member = relay_find_member(relay, public_key);
    if (member == NULL || member->host) {
        return;
    }
    for (size_t i = 0; i < RELAY_MAX_PAIRS; i++) {
        if (relay->pairs[i].used &&
            memcmp(relay->pairs[i].client, public_key, RELAY_KEY_SIZE) == 0) {
            return;
        }
    }
    member->used = false;
    struct relay_endpoint *endpoint = relay_find(relay, public_key);
    if (endpoint != NULL) {
        session_wipe(&endpoint->current);
        session_wipe(&endpoint->next);
        endpoint->used = false;
    }
}

size_t relay_revoke(struct relay *relay, struct relay_endpoint *sender,
                    const struct control_message *message, struct relay_output *out) {
    bool removed = false;
    for (size_t i = 0; i < RELAY_MAX_PAIRS; i++) {
        struct relay_pair *pair = &relay->pairs[i];
        if (pair->used &&
            between(pair->client, pair->host, sender->public_key, message->public_key)) {
            pair->used = false;
            removed = true;
        }
    }
    struct control_message closed = {.kind = CONTROL_CLOSED,
                                     .reason = CONTROL_REASON_PAIR_NOT_ALLOWED};
    size_t count = 0;
    struct relay_endpoint *other = relay_find(relay, message->public_key);
    if (removed) {
        for (size_t i = 0; i < RELAY_MAX_CHANNELS; i++) {
            struct relay_channel *channel = &relay->channels[i];
            if (channel->used && between(channel->client->public_key, channel->host->public_key,
                                         sender->public_key, message->public_key)) {
                channel->used = false;
                closed.channel = channel->id;
            }
        }
        if (other != NULL) {
            memcpy(closed.public_key, sender->public_key, RELAY_KEY_SIZE);
            count += relay_write_control(out, other, &closed) ? 1u : 0u;
        }
        relay->changed = true;
        log_info("pair revoked");
    }
    memcpy(closed.public_key, message->public_key, RELAY_KEY_SIZE);
    count += relay_write_control(&out[count], sender, &closed) ? 1u : 0u;
    if (removed) {
        forget_client(relay, message->public_key);
        forget_client(relay, sender->public_key);
    }
    return count;
}
