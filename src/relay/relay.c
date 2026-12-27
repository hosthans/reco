#include "relay.h"
#include "core/wire/control.h"
#include "core/wire/packet.h"
#include "platform/log.h"
#include "reco/reco.h"
#include <netinet/in.h>
#include <sodium.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

static bool same_address(const struct sockaddr_in *a, const struct sockaddr_in *b) {
    if (a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port) {
        return true;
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

struct relay_endpoint *relay_register(struct relay *relay, const uint8_t *public_key,
                                      const struct sockaddr_in *address, uint16_t key_id) {
    struct relay_endpoint *endpoint = relay_find(relay, public_key);

    // unknown key: take the first free entry
    for (size_t i = 0; endpoint == NULL && i < RELAY_MAX_ENDPOINTS; i++) {
        if (!relay->endpoints[i].used) {
            endpoint = &relay->endpoints[i];
        }
    }
    if (endpoint == NULL) {
        return NULL; // full table no new creation possible
    }

    endpoint->used = true;
    memcpy(endpoint->public_key, public_key, RELAY_KEY_SIZE);
    endpoint->address = *address;
    endpoint->key_id = key_id;
    return endpoint;
}

struct relay_endpoint *relay_find_address(struct relay *relay, const struct sockaddr_in *address,
                                          uint16_t key_id) {
    for (size_t i = 0; i < RELAY_MAX_ENDPOINTS; i++) {
        struct relay_endpoint *endpoint = &relay->endpoints[i];
        if (endpoint->used && endpoint->key_id == key_id &&
            same_address(address, &endpoint->address))
            return endpoint;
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
    return unused;
}

static bool write_control(struct relay_output *out, const struct relay_endpoint *to,
                          const struct control_message *message) {
    struct packet_header header = {.type = PACKET_CONTROL, .key_id = to->key_id};

    memset(out->data, 0, PACKET_CONTROL_SIZE);
    if (packet_write_header(&header, out->data, sizeof out->data) != RECO_OK ||
        control_write(message, out->data + PACKET_HEADER_SIZE, CONTROL_SIZE) != RECO_OK) {
        return false;
    }
    out->to = to->address;
    out->len = PACKET_CONTROL_SIZE;
    return true;
}

size_t relay_handle(struct relay *relay, const uint8_t *data, size_t len,
                    const struct sockaddr_in *from, struct relay_output *out) {
    struct packet_header header;
    char sender_text[LOG_ADDRESS_SIZE];
    log_address(from, sender_text);

    if (packet_parse(data, len, &header) != RECO_OK) {
        log_debug("drop from %s: malformed packet of %zu bytes", sender_text, len);
        return 0;
    }

    // registration
    if (header.type == PACKET_REGISTER_INIT) {
        const uint8_t *public_key = data + PACKET_HEADER_SIZE + 32;
        bool known = relay_find(relay, public_key) != NULL;
        if (relay_register(relay, public_key, from, header.key_id) == NULL) {
            log_warn("register from %s rejected: endpoint table is full", sender_text);
            return 0;
        }
        // only the start of the public key, to tell endpoints apart
        log_info("endpoint %02x%02x%02x%02x %s at %s", public_key[0], public_key[1], public_key[2],
                 public_key[3], known ? "registered again" : "registered", sender_text);

        struct packet_header reply = {.type = PACKET_REGISTER_REPLY, .key_id = header.key_id};
        memset(out->data, 0, PACKET_REPLY_SIZE);
        if (packet_write_header(&reply, out->data, sizeof(out->data)) != RECO_OK) {
            return 0;
        }
        out->to = *from;
        out->len = PACKET_REPLY_SIZE;
        return 1;
    }

    if (header.type == PACKET_CONTROL) {
        struct relay_endpoint *sender = relay_find_address(relay, from, header.key_id);
        if (sender == NULL) {
            log_debug("drop from %s: control packet from unregistered endpoint", sender_text);
            return 0;
        }

        struct control_message message;
        if (control_parse(data + PACKET_HEADER_SIZE, CONTROL_SIZE, &message) != RECO_OK) {
            log_debug("drop from %s: malformed control message", sender_text);
            return 0;
        }

        if (message.kind == CONTROL_PING) {
            log_debug("ping from %s", sender_text);
            struct control_message pong = {.kind = CONTROL_PONG};
            return write_control(out, sender, &pong) ? 1 : 0;
        }

        if (message.kind == CONTROL_OPEN) {
            struct relay_endpoint *host = relay_find(relay, message.public_key);
            if (host == NULL) {
                log_info("open from %s: host is not registered", sender_text);
                struct control_message closed = {.kind = CONTROL_CLOSED,
                                                 .reason = CONTROL_REASON_ENDPOINT_NOT_REGISTERED};
                memcpy(closed.public_key, message.public_key, RELAY_KEY_SIZE);
                return write_control(out, sender, &closed) ? 1 : 0;
            }

            struct relay_channel *channel = relay_open_channel(relay, sender, host);
            if (channel == NULL) {
                log_warn("open from %s rejected: channel table is full", sender_text);
                return 0;
            }

            struct control_message opened = {.kind = CONTROL_OPENED, .channel = channel->id};

            // to the client: key of the host
            memcpy(opened.public_key, host->public_key, RELAY_KEY_SIZE);
            if (!write_control(&out[0], sender, &opened)) {
                return 0;
            }

            // to the host: key of the client
            memcpy(opened.public_key, sender->public_key, RELAY_KEY_SIZE);
            if (!write_control(&out[1], host, &opened)) {
                return 0;
            }
            char host_text[LOG_ADDRESS_SIZE];
            log_info("channel %08x ready: client %s, host %s", channel->id, sender_text,
                     log_address(&host->address, host_text));
            return 2;
        }

        log_debug("drop from %s: unexpected control kind %u", sender_text, message.kind);
        return 0;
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
    if (same_address(from, &channel->client->address)) {
        target = channel->host;
    } else if (same_address(from, &channel->host->address)) {
        target = channel->client;
    } else {
        log_debug("drop from %s: not part of channel %08x", sender_text, channel->id);
        return 0;
    }

    out->to = target->address;
    out->len = len;
    memcpy(out->data, data, len);
    return 1;
}
