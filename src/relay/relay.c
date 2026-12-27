#include "core/wire/bytes.h"
#include "core/wire/control.h"
#include "core/wire/packet.h"
#include "platform/log.h"
#include "reco/reco.h"
#include "relay/internal.h"
#include <netinet/in.h>
#include <sodium.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

bool relay_same_address(const struct sockaddr_in *a, const struct sockaddr_in *b) {
    if (a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port) {
        return true;
    }
    return false;
}

struct relay_member *relay_find_member(struct relay *relay, const uint8_t *public_key) {
    for (size_t i = 0; i < RELAY_MAX_MEMBERS; i++) {
        struct relay_member *member = &relay->members[i];
        if (member->used && memcmp(member->public_key, public_key, RELAY_KEY_SIZE) == 0) {
            return member;
        }
    }
    return NULL;
}

bool relay_add_member(struct relay *relay, const uint8_t *public_key, bool host) {
    struct relay_member *member = relay_find_member(relay, public_key);
    if (member != NULL) {
        member->host = member->host || host;
        return true;
    }
    for (size_t i = 0; i < RELAY_MAX_MEMBERS; i++) {
        member = &relay->members[i];
        if (!member->used) {
            *member = (struct relay_member){.used = true, .host = host};
            memcpy(member->public_key, public_key, RELAY_KEY_SIZE);
            return true;
        }
    }
    return false;
}

bool relay_pair_allowed(const struct relay *relay, const uint8_t *client, const uint8_t *host) {
    for (size_t i = 0; i < RELAY_MAX_PAIRS; i++) {
        const struct relay_pair *pair = &relay->pairs[i];
        if (pair->used && memcmp(pair->client, client, RELAY_KEY_SIZE) == 0 &&
            memcmp(pair->host, host, RELAY_KEY_SIZE) == 0) {
            return true;
        }
    }
    return false;
}

bool relay_allow_pair(struct relay *relay, const uint8_t *client, const uint8_t *host) {
    if (relay_pair_allowed(relay, client, host)) {
        return true;
    }
    for (size_t i = 0; i < RELAY_MAX_PAIRS; i++) {
        struct relay_pair *pair = &relay->pairs[i];
        if (!pair->used) {
            pair->used = true;
            memcpy(pair->client, client, RELAY_KEY_SIZE);
            memcpy(pair->host, host, RELAY_KEY_SIZE);
            return true;
        }
    }
    return false;
}

struct relay_endpoint *relay_find(struct relay *relay, const uint8_t *public_key) {
    for (size_t i = 0; i < RELAY_MAX_ENDPOINTS; i++) {
        struct relay_endpoint *endpoint = &relay->endpoints[i];
        if (endpoint->used && memcmp(endpoint->public_key, public_key, RELAY_KEY_SIZE) == 0) {
            return endpoint;
        }
    }
    return NULL;
}

struct relay_endpoint *relay_register(struct relay *relay, const uint8_t *public_key) {
    struct relay_endpoint *endpoint = relay_find(relay, public_key);
    if (endpoint != NULL) {
        return endpoint;
    }
    for (size_t i = 0; i < RELAY_MAX_ENDPOINTS; i++) {
        endpoint = &relay->endpoints[i];
        if (!endpoint->used) {
            memset(endpoint, 0, sizeof *endpoint);
            endpoint->used = true;
            memcpy(endpoint->public_key, public_key, RELAY_KEY_SIZE);
            return endpoint;
        }
    }
    return NULL;
}

struct relay_channel *relay_find_channel(struct relay *relay, uint32_t id) {
    for (size_t i = 0; i < RELAY_MAX_CHANNELS; i++) {
        struct relay_channel *channel = &relay->channels[i];
        if (channel->id == id && channel->used) {
            return channel;
        }
    }
    return NULL;
}

struct relay_channel *relay_open_channel(struct relay *relay, struct relay_endpoint *client,
                                         struct relay_endpoint *host) {
    struct relay_channel *unused = NULL;
    for (size_t i = 0; i < RELAY_MAX_CHANNELS; i++) {
        struct relay_channel *channel = &relay->channels[i];
        if (channel->used && channel->client == client && channel->host == host) {
            return channel; // the pair already has one
        }
        if (!channel->used && unused == NULL) {
            unused = channel;
        }
    }
    if (unused == NULL) {
        return NULL; // full table, no new channels
    }

    uint32_t id = 0;
    while (id == 0 || relay_find_channel(relay, id) != NULL) {
        randombytes_buf(&id, sizeof id);
    }

    unused->used = true;
    unused->id = id;
    unused->client = client;
    unused->host = host;
    unused->opened_at = 0;
    unused->bytes = 0;
    return unused;
}

bool relay_write_control(struct relay_output *out, struct relay_endpoint *to,
                         const struct control_message *message) {
    uint8_t plain[CONTROL_SIZE];
    if (!to->reachable || control_write(message, plain, sizeof plain) != RECO_OK ||
        session_seal(&to->current, plain, sizeof plain, out->data, sizeof out->data, &out->len) !=
            RECO_OK) {
        return false;
    }
    out->to = to->address;
    return true;
}

static size_t close_channel(struct relay *relay, struct relay_endpoint *sender,
                            const struct control_message *message, struct relay_output *out) {
    struct control_message closed = {.kind = CONTROL_CLOSED,
                                     .reason = CONTROL_REASON_CLOSED_BY_PEER,
                                     .channel = message->channel};
    memcpy(closed.public_key, message->public_key, RELAY_KEY_SIZE);

    struct relay_channel *channel = relay_find_channel(relay, message->channel);
    if (channel == NULL) {
        return relay_write_control(out, sender, &closed) ? 1 : 0;
    }

    struct relay_endpoint *other = NULL;
    if (channel->client == sender) {
        other = channel->host;
    } else if (channel->host == sender) {
        other = channel->client;
    }
    if (other == NULL || memcmp(other->public_key, message->public_key, RELAY_KEY_SIZE) != 0) {
        log_warn("close for channel %08x from an endpoint that is not part of it", channel->id);
        return 0;
    }

    channel->used = false;
    log_info("channel %08x closed", channel->id);
    if (!relay_write_control(&out[0], sender, &closed)) {
        return 0;
    }
    memcpy(closed.public_key, sender->public_key, RELAY_KEY_SIZE);
    return relay_write_control(&out[1], other, &closed) ? 2 : 1;
}

size_t relay_expire(struct relay *relay, uint64_t now, struct relay_output *out) {
    for (size_t i = 0; i < RELAY_MAX_ENDPOINTS; i++) {
        struct relay_endpoint *endpoint = &relay->endpoints[i];
        struct session *sessions[] = {&endpoint->current, &endpoint->next};
        for (size_t k = 0; k < 2; k++) {
            if (sessions[k]->active && now - sessions[k]->created_at >= RELAY_KEY_LIFETIME_MS) {
                session_wipe(sessions[k]);
                if (k == 0) {
                    endpoint->reachable = false;
                }
            }
        }
        if (endpoint->used && now - endpoint->last_seen >= RELAY_FORGET_MS) {
            session_wipe(&endpoint->current);
            session_wipe(&endpoint->next);
            endpoint->used = false;
            log_info("endpoint %02x%02x%02x%02x forgotten after silence", endpoint->public_key[0],
                     endpoint->public_key[1], endpoint->public_key[2], endpoint->public_key[3]);
        }
    }

    size_t count = 0;
    for (size_t i = 0; i < RELAY_MAX_CHANNELS; i++) {
        struct relay_channel *channel = &relay->channels[i];
        if (!channel->used || (channel->client->used && channel->host->used)) {
            continue;
        }
        channel->used = false;
        log_info("channel %08x closed, an endpoint is gone", channel->id);

        struct relay_endpoint *left = channel->client->used ? channel->client : channel->host;
        const struct relay_endpoint *gone =
            left == channel->client ? channel->host : channel->client;
        if (!left->used) {
            continue;
        }
        struct control_message closed = {.kind = CONTROL_CLOSED,
                                         .reason = CONTROL_REASON_ENDPOINT_FORGOTTEN,
                                         .channel = channel->id};
        memcpy(closed.public_key, gone->public_key, RELAY_KEY_SIZE);
        if (relay_write_control(&out[count], left, &closed)) {
            count++;
        }
    }
    return count;
}

void relay_new_window(struct relay *relay, uint64_t now) {
    if (now - relay->rate_window >= 1000) {
        relay->rate_window = now;
        relay->inits_total = 0;
        relay->free_inits = 0;
        memset(relay->sources, 0, sizeof relay->sources);
    }
}

bool relay_within_limit(struct relay *relay, const struct sockaddr_in *from, uint64_t now) {
    relay_new_window(relay, now);
    if (relay->inits_total >= RELAY_INITS_TOTAL) {
        return false;
    }
    for (size_t i = 0; i < RELAY_MAX_SOURCES; i++) {
        struct relay_source *source = &relay->sources[i];
        if (source->inits != 0 && source->address != from->sin_addr.s_addr) {
            continue;
        }
        if (source->inits >= RELAY_INITS_PER_SOURCE) {
            return false;
        }
        source->address = from->sin_addr.s_addr;
        source->inits++;
        relay->inits_total++;
        return true;
    }
    return false;
}

static size_t answer_register(struct relay *relay, struct noise_handshake *handshake,
                              const struct packet_header *header, const uint8_t *data,
                              const struct sockaddr_in *from, uint64_t now,
                              struct relay_output *out) {
    char text[LOG_ADDRESS_SIZE];
    log_address(from, text);
    uint8_t prologue[SESSION_PROLOGUE_SIZE];
    session_prologue(prologue, SESSION_LAYER_HOP, header->key_id, 0);
    uint8_t payload[SESSION_TIMESTAMP_SIZE];
    if (noise_start_responder(handshake, &relay->identity, prologue, sizeof prologue) != RECO_OK ||
        noise_read_init(handshake, data + PACKET_HEADER_SIZE, PACKET_INIT_SIZE - PACKET_HEADER_SIZE,
                        payload, sizeof payload) != RECO_OK) {
        log_debug("drop from %s: register init does not verify", text);
        return 0;
    }
    const uint8_t *public_key = handshake->remote_static;
    struct relay_member *member = relay_find_member(relay, public_key);
    if (member == NULL) {
        log_info("register from %s rejected: unknown key", text);
        return 0;
    }
    uint64_t timestamp = read_u64(payload);
    if (timestamp <= member->timestamp_seen) {
        log_info("register from %s rejected: repeated or old", text);
        return 0;
    }
    bool known = relay_find(relay, public_key) != NULL;
    struct relay_endpoint *endpoint = relay_register(relay, public_key);
    if (endpoint == NULL) {
        log_warn("register from %s rejected: endpoint table is full", text);
        return 0;
    }
    if (endpoint->current.active && endpoint->current.key_id == header->key_id) {
        return 0;
    }
    if (!known) {
        endpoint->last_seen = now;
    }

    struct packet_header reply = {.type = PACKET_REGISTER_REPLY, .key_id = header->key_id};
    struct noise_keys keys;
    memset(out->data, 0, PACKET_REPLY_SIZE);
    if (packet_write_header(&reply, out->data, sizeof out->data) != RECO_OK) {
        return 0;
    }
    log_info("endpoint %02x%02x%02x%02x handshake from %s", public_key[0], public_key[1],
             public_key[2], public_key[3], text);
    if (noise_write_reply(handshake, NULL, 0, out->data + PACKET_HEADER_SIZE,
                          PACKET_REPLY_SIZE - PACKET_HEADER_SIZE) != RECO_OK ||
        noise_split(handshake, &keys) != RECO_OK) {
        return 0;
    }
    member->timestamp_seen = timestamp;
    session_start(&endpoint->next, &keys, header->key_id, 0, now);
    endpoint->next.type = PACKET_CONTROL;
    sodium_memzero(&keys, sizeof keys);
    out->to = *from;
    out->len = PACKET_REPLY_SIZE;
    return 1;
}

static size_t handle_register(struct relay *relay, const struct packet_header *header,
                              const uint8_t *data, const struct sockaddr_in *from, uint64_t now,
                              struct relay_output *out) {
    struct noise_handshake handshake;
    size_t count = answer_register(relay, &handshake, header, data, from, now, out);
    noise_wipe(&handshake);
    return count;
}

static struct relay_endpoint *open_control(struct relay *relay, const struct packet_header *header,
                                           const uint8_t *data, size_t len,
                                           const struct sockaddr_in *from, uint64_t now,
                                           uint8_t *plain) {
    for (size_t i = 0; i < RELAY_MAX_ENDPOINTS; i++) {
        struct relay_endpoint *endpoint = &relay->endpoints[i];
        if (!endpoint->used) {
            continue;
        }
        struct session *sessions[] = {&endpoint->next, &endpoint->current};
        for (size_t j = 0; j < 2; j++) {
            struct session *session = sessions[j];
            size_t plain_len = 0;
            if (!session->active || session->key_id != header->key_id ||
                now - session->created_at >= RELAY_KEY_LIFETIME_MS ||
                session_open(session, data, len, plain, CONTROL_SIZE, &plain_len) != RECO_OK) {
                continue;
            }
            bool newest = header->counter == session->highest;
            if (session == &endpoint->next) {
                endpoint->current = endpoint->next;
                session_wipe(&endpoint->next);
                newest = true;
            }
            if (newest) {
                if (!endpoint->reachable || !relay_same_address(from, &endpoint->address)) {
                    char text[LOG_ADDRESS_SIZE];
                    log_info("endpoint %02x%02x%02x%02x is at %s", endpoint->public_key[0],
                             endpoint->public_key[1], endpoint->public_key[2],
                             endpoint->public_key[3], log_address(from, text));
                }
                endpoint->address = *from;
                endpoint->reachable = true;
                endpoint->last_seen = now;
            }
            return endpoint;
        }
    }
    return NULL;
}

static size_t open_for(struct relay *relay, struct relay_endpoint *sender,
                       const struct control_message *message, uint64_t now,
                       struct relay_output *out) {
    struct control_message closed = {.kind = CONTROL_CLOSED};
    memcpy(closed.public_key, message->public_key, RELAY_KEY_SIZE);

    if (!relay_pair_allowed(relay, sender->public_key, message->public_key)) {
        log_info("open rejected: the pair is not allowed");
        closed.reason = CONTROL_REASON_PAIR_NOT_ALLOWED;
        return relay_write_control(out, sender, &closed) ? 1 : 0;
    }
    struct relay_endpoint *host = relay_find(relay, message->public_key);
    if (host == NULL || !host->reachable || host == sender) {
        log_info("open: host is not registered");
        closed.reason = CONTROL_REASON_ENDPOINT_NOT_REGISTERED;
        return relay_write_control(out, sender, &closed) ? 1 : 0;
    }
    struct relay_channel *channel = relay_open_channel(relay, sender, host);
    if (channel == NULL) {
        log_warn("open rejected: channel table is full");
        return 0;
    }

    if (channel->opened_at == 0) {
        channel->opened_at = now;
    }
    struct control_message opened = {.kind = CONTROL_OPENED, .channel = channel->id};
    memcpy(opened.public_key, host->public_key, RELAY_KEY_SIZE);
    if (!relay_write_control(&out[0], sender, &opened)) {
        return 0;
    }
    memcpy(opened.public_key, sender->public_key, RELAY_KEY_SIZE);
    if (!relay_write_control(&out[1], host, &opened)) {
        return 1;
    }
    log_info("channel %08x ready", channel->id);
    return 2;
}

static size_t handle_control(struct relay *relay, const struct packet_header *header,
                             const uint8_t *data, size_t len, const struct sockaddr_in *from,
                             uint64_t now, struct relay_output *out) {
    uint8_t plain[CONTROL_SIZE];
    struct relay_endpoint *sender = open_control(relay, header, data, len, from, now, plain);
    if (sender == NULL) {
        log_debug("drop: control packet does not verify");
        return 0;
    }
    struct control_message message;
    if (control_parse(plain, sizeof plain, &message) != RECO_OK) {
        log_debug("drop: malformed control message");
        return 0;
    }
    if (!sender->reachable || !relay_same_address(from, &sender->address)) {
        return 0;
    }
    if (message.kind == CONTROL_PING) {
        struct control_message pong = {.kind = CONTROL_PONG};
        return relay_write_control(out, sender, &pong) ? 1 : 0;
    }
    if (message.kind == CONTROL_OPEN) {
        return open_for(relay, sender, &message, now, out);
    }
    if (message.kind == CONTROL_CLOSE) {
        return close_channel(relay, sender, &message, out);
    }
    if (message.kind == CONTROL_OFFER) {
        return relay_offer(relay, sender, now, out);
    }
    if (message.kind == CONTROL_ALLOW) {
        return relay_allow(relay, sender, &message, out);
    }
    if (message.kind == CONTROL_REVOKE) {
        return relay_revoke(relay, sender, &message, out);
    }
    log_debug("drop: unexpected control kind %u", message.kind);
    return 0;
}

size_t relay_handle(struct relay *relay, const uint8_t *data, size_t len,
                    const struct sockaddr_in *from, uint64_t now, struct relay_output *out) {
    struct packet_header header;
    char sender_text[LOG_ADDRESS_SIZE];
    log_address(from, sender_text);

    if (packet_parse(data, len, &header) != RECO_OK) {
        log_debug("drop from %s: malformed packet of %zu bytes", sender_text, len);
        return 0;
    }

    uint8_t without_cookie[PACKET_EXCHANGE_SIZE];
    if (header.type == PACKET_REGISTER_INIT || header.type == PACKET_JOIN_START ||
        header.type == PACKET_PAIR_START) {
        size_t replies = 0;
        if (!relay_admit(relay, &header, from, now, out, &replies)) {
            return replies;
        }
        memcpy(without_cookie, data, len);
        header.counter = 0;
        if (packet_write_header(&header, without_cookie, sizeof without_cookie) != RECO_OK) {
            return 0;
        }
        data = without_cookie;
    }

    if (header.type == PACKET_REGISTER_INIT) {
        return handle_register(relay, &header, data, from, now, out);
    }
    if (header.type == PACKET_CONTROL) {
        return handle_control(relay, &header, data, len, from, now, out);
    }

    if (header.type == PACKET_JOIN_START || header.type == PACKET_JOIN_CONFIRM) {
        return relay_handle_join(relay, &header, data, from, now, out);
    }
    if (header.type == PACKET_PAIR_START || header.type == PACKET_PAIR_REPLY ||
        header.type == PACKET_PAIR_CONFIRM) {
        return relay_handle_pair(relay, &header, data, len, from, now, out);
    }
    if (header.type != PACKET_TUNNEL_INIT && header.type != PACKET_TUNNEL_REPLY &&
        header.type != PACKET_DATA) {
        log_debug("drop from %s: unexpected type %u", sender_text, header.type);
        return 0;
    }

    struct relay_channel *channel = relay_find_channel(relay, header.channel);
    if (channel == NULL) {
        log_debug("drop from %s: unknown channel %08x", sender_text, header.channel);
        return 0;
    }

    struct relay_endpoint *target = NULL;
    if (relay_same_address(from, &channel->client->address)) {
        target = channel->host;
    } else if (relay_same_address(from, &channel->host->address)) {
        target = channel->client;
    } else {
        log_debug("drop from %s: not part of channel %08x", sender_text, channel->id);
        return 0;
    }

    channel->bytes += len;
    out->to = target->address;
    out->len = len;
    memcpy(out->data, data, len);
    return 1;
}
