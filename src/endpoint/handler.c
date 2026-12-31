#include "endpoint/internal.h"

#include "core/wire/bytes.h"
#include "core/wire/control.h"
#include "platform/log.h"

#include <sodium.h>
#include <string.h>

uint64_t endpoint_retry_time(uint64_t now) {
    return now + ENDPOINT_RETRY_MS + randombytes_uniform(ENDPOINT_RETRY_JITTER_MS);
}

#define TEST_PAYLOAD_SIZE 64

static const uint8_t test_payload[TEST_PAYLOAD_SIZE] = "RECO-PLAINTEXT-MARKER test traffic";

static uint16_t new_key_id(uint16_t taken) {
    uint16_t key_id = taken;
    while (key_id == taken || key_id == 0) {
        key_id = (uint16_t)randombytes_uniform(UINT16_MAX);
    }
    return key_id;
}

void endpoint_fingerprint(const uint8_t *public_key, char *out) {
    sodium_bin2hex(out, ENDPOINT_FINGERPRINT_SIZE, public_key, ENDPOINT_FINGERPRINT_SIZE / 2);
}

static void set_connected(struct endpoint *endpoint, bool connected) {
    if (endpoint->connected != connected) {
        endpoint->connected = connected;
        if (connected) {
            char peer[ENDPOINT_FINGERPRINT_SIZE];
            endpoint_fingerprint(endpoint->peer, peer);
            log_info("connected to %s", peer);
            log_event("connected", peer);
        } else {
            log_info("disconnected");
            log_event("disconnected", "-");
        }
    }
}

static void drop_tunnel(struct endpoint *endpoint) {
    set_connected(endpoint, false);
    endpoint->inbound_len = 0;
    session_wipe(&endpoint->current);
    session_wipe(&endpoint->next);
    noise_wipe(&endpoint->handshake);
    endpoint->handshaking = false;
    endpoint->handshake_attempts = 0;
}

void endpoint_wipe(struct endpoint *endpoint) {
    drop_tunnel(endpoint);
    session_wipe(&endpoint->hop);
    noise_wipe(&endpoint->hop_handshake);
    sodium_memzero(&endpoint->identity, sizeof endpoint->identity);
    access_forget(&endpoint->access);
    sodium_memzero(endpoint->access.app_secret, sizeof endpoint->access.app_secret);
    exchange_wipe(&endpoint->pairing.exchange);
    code_wipe(&endpoint->pairing.code);
}

static bool start_packet(struct endpoint_output *out, const struct packet_header *header,
                         size_t len) {
    memset(out->data, 0, len);
    out->len = len;
    return packet_write_header(header, out->data, sizeof out->data) == RECO_OK;
}

static uint64_t next_timestamp(struct endpoint *endpoint, uint64_t now) {
    uint64_t timestamp = endpoint->wall_offset + now;
    if (timestamp <= endpoint->timestamp_sent) {
        timestamp = endpoint->timestamp_sent + 1;
    }
    endpoint->timestamp_sent = timestamp;
    return timestamp;
}

static size_t send_register(struct endpoint *endpoint, uint64_t now, struct endpoint_output *out) {
    endpoint->hop_handshaking = false;
    endpoint->hop_retry_at = endpoint_retry_time(now);
    endpoint->hop_key_id = new_key_id(endpoint->hop.key_id);

    uint8_t prologue[SESSION_PROLOGUE_SIZE];
    session_prologue(prologue, SESSION_LAYER_HOP, endpoint->hop_key_id, 0);
    uint8_t payload[SESSION_TIMESTAMP_SIZE];
    write_u64(payload, next_timestamp(endpoint, now));

    struct packet_header header = {
        .type = PACKET_REGISTER_INIT, .key_id = endpoint->hop_key_id, .counter = endpoint->cookie};
    if (!start_packet(out, &header, PACKET_INIT_SIZE) ||
        noise_start_initiator(&endpoint->hop_handshake, &endpoint->identity, endpoint->relay_key,
                              prologue, sizeof prologue) != RECO_OK ||
        noise_write_init(&endpoint->hop_handshake, payload, sizeof payload,
                         out->data + PACKET_HEADER_SIZE,
                         PACKET_INIT_SIZE - PACKET_HEADER_SIZE) != RECO_OK) {
        noise_wipe(&endpoint->hop_handshake);
        return 0;
    }
    endpoint->hop_handshaking = true;
    endpoint->asked_at = now;
    log_debug("sending register init");
    if (endpoint->state == ENDPOINT_REGISTERING) {
        endpoint->register_attempts++;
        if (endpoint->register_attempts == 1) {
            log_info("connecting to the relay");
            log_event("relay-state", "connecting");
        } else if (endpoint->pairing.confirm_pending) {
            if (endpoint->register_attempts == 2) {
                log_info("waiting for the host to allow this computer");
            }
        } else if (endpoint->register_attempts == ENDPOINT_QUIET_ATTEMPTS) {
            log_warn("the relay does not answer: is it running, are name and port right, and is "
                     "this computer still in reco-relay list? Trying again in the background");
            log_event("relay-state", "offline");
        }
    }
    return 1;
}

size_t endpoint_send_control(struct endpoint *endpoint, const struct control_message *message,
                             struct endpoint_output *out) {
    uint8_t plain[CONTROL_SIZE];
    if (control_write(message, plain, sizeof plain) != RECO_OK ||
        session_seal(&endpoint->hop, plain, sizeof plain, out->data, sizeof out->data, &out->len) !=
            RECO_OK) {
        return 0;
    }
    return 1;
}

static void measure_relay(struct endpoint *endpoint, uint64_t now) {
    if (endpoint->asked_at != 0) {
        uint64_t took = now - endpoint->asked_at;
        endpoint->relay_ms = took != 0 ? took : 1;
        endpoint->asked_at = 0;
    }
}

static size_t send_ping(struct endpoint *endpoint, uint64_t now, struct endpoint_output *out) {
    endpoint->asked_at = now;
    struct control_message ping = {.kind = CONTROL_PING};
    return endpoint_send_control(endpoint, &ping, out);
}

static size_t send_open(struct endpoint *endpoint, struct endpoint_output *out) {
    struct control_message open = {.kind = CONTROL_OPEN};
    memcpy(open.public_key, endpoint->peer, CONTROL_KEY_SIZE);
    log_debug("sending open");
    if (endpoint->open_attempts++ == 0) {
        log_info("asking the relay for the host");
    }
    return endpoint_send_control(endpoint, &open, out);
}

static size_t send_close(struct endpoint *endpoint, struct endpoint_output *out) {
    struct control_message message = {.kind = CONTROL_CLOSE, .channel = endpoint->closing_channel};
    memcpy(message.public_key, endpoint->peer, CONTROL_KEY_SIZE);
    log_debug("sending close for channel %08x", endpoint->closing_channel);
    return endpoint_send_control(endpoint, &message, out);
}

static size_t send_sealed(struct session *session, const uint8_t *plain, size_t len,
                          struct endpoint_output *out) {
    if (session_seal(session, plain, len, out->data, sizeof out->data, &out->len) != RECO_OK) {
        return 0;
    }
    return 1;
}

static size_t send_data(struct endpoint *endpoint, uint64_t now, struct endpoint_output *out) {
    endpoint->sent_at = now;
    if (endpoint->tunnel) {
        return send_sealed(&endpoint->current, test_payload, 0, out);
    }
    endpoint->answer_at = now + ENDPOINT_ANSWER_MS;
    return send_sealed(&endpoint->current, test_payload, sizeof test_payload, out);
}

static size_t send_hello(struct endpoint *endpoint, uint64_t now, struct endpoint_output *out) {
    struct access_message hello;
    access_hello(&endpoint->access, endpoint->channel, &hello);
    endpoint->hello_at = endpoint_retry_time(now);
    size_t count = send_sealed(&endpoint->current, hello.data, hello.len, out);
    sodium_memzero(&hello, sizeof hello);
    return count;
}

static size_t refuse_channel(struct endpoint *endpoint, struct endpoint_output *out) {
    struct control_message message = {.kind = CONTROL_CLOSE, .channel = endpoint->channel};
    memcpy(message.public_key, endpoint->peer, CONTROL_KEY_SIZE);
    log_info("closing channel %08x without access", endpoint->channel);
    return endpoint_send_control(endpoint, &message, out);
}

static size_t start_handshake(struct endpoint *endpoint, uint64_t now,
                              struct endpoint_output *out) {
    endpoint->handshaking = false;
    endpoint->handshake_at = endpoint_retry_time(now);
    endpoint->handshake_attempts++;
    endpoint->handshake_key_id = new_key_id(endpoint->current.key_id);

    uint8_t prologue[SESSION_PROLOGUE_SIZE];
    session_prologue(prologue, SESSION_LAYER_TUNNEL, endpoint->handshake_key_id, endpoint->channel);

    uint8_t payload[SESSION_TIMESTAMP_SIZE];
    write_u64(payload, next_timestamp(endpoint, now));

    struct packet_header header = {.type = PACKET_TUNNEL_INIT,
                                   .key_id = endpoint->handshake_key_id,
                                   .channel = endpoint->channel};
    if (!start_packet(out, &header, PACKET_INIT_SIZE) ||
        noise_start_initiator(&endpoint->handshake, &endpoint->identity, endpoint->peer, prologue,
                              sizeof prologue) != RECO_OK ||
        noise_write_init(&endpoint->handshake, payload, sizeof payload,
                         out->data + PACKET_HEADER_SIZE,
                         PACKET_INIT_SIZE - PACKET_HEADER_SIZE) != RECO_OK) {
        noise_wipe(&endpoint->handshake);
        return 0;
    }
    endpoint->handshaking = true;
    log_debug("sending tunnel init");
    return 1;
}

static size_t answer_tunnel_init(struct endpoint *endpoint, struct noise_handshake *handshake,
                                 const struct packet_header *header, const uint8_t *data,
                                 uint64_t now, struct endpoint_output *out) {
    uint8_t prologue[SESSION_PROLOGUE_SIZE];
    session_prologue(prologue, SESSION_LAYER_TUNNEL, header->key_id, header->channel);
    uint8_t payload[SESSION_TIMESTAMP_SIZE];
    if (noise_start_responder(handshake, &endpoint->identity, prologue, sizeof prologue) !=
            RECO_OK ||
        noise_read_init(handshake, data + PACKET_HEADER_SIZE, PACKET_INIT_SIZE - PACKET_HEADER_SIZE,
                        payload, sizeof payload) != RECO_OK) {
        log_warn("tunnel init does not verify, ignored");
        return 0;
    }
    if (sodium_memcmp(handshake->remote_static, endpoint->peer, NOISE_KEY_SIZE) != 0) {
        log_warn("tunnel init from a key we do not accept, ignored");
        return 0;
    }
    uint64_t timestamp = read_u64(payload);
    if (timestamp <= endpoint->timestamp_seen) {
        log_warn("repeated or old tunnel init, ignored");
        return 0;
    }

    struct packet_header reply = {
        .type = PACKET_TUNNEL_REPLY, .key_id = header->key_id, .channel = header->channel};
    struct noise_keys keys;
    if (!start_packet(out, &reply, PACKET_REPLY_SIZE) ||
        noise_write_reply(handshake, NULL, 0, out->data + PACKET_HEADER_SIZE,
                          PACKET_REPLY_SIZE - PACKET_HEADER_SIZE) != RECO_OK ||
        noise_split(handshake, &keys) != RECO_OK) {
        return 0;
    }
    endpoint->timestamp_seen = timestamp;
    session_start(&endpoint->next, &keys, header->key_id, header->channel, now);
    sodium_memzero(&keys, sizeof keys);
    return 1;
}

static size_t handle_tunnel_init(struct endpoint *endpoint, const struct packet_header *header,
                                 const uint8_t *data, uint64_t now, struct endpoint_output *out) {
    if (endpoint->client || endpoint->state != ENDPOINT_CONNECTED ||
        header->channel != endpoint->channel ||
        (endpoint->current.active && header->key_id == endpoint->current.key_id)) {
        log_debug("drop: tunnel init does not fit");
        return 0;
    }
    struct noise_handshake handshake;
    size_t count = answer_tunnel_init(endpoint, &handshake, header, data, now, out);
    noise_wipe(&handshake);
    return count;
}

static size_t handle_tunnel_reply(struct endpoint *endpoint, const struct packet_header *header,
                                  const uint8_t *data, uint64_t now, struct endpoint_output *out) {
    if (!endpoint->client || !endpoint->handshaking || endpoint->state != ENDPOINT_CONNECTED ||
        header->channel != endpoint->channel || header->key_id != endpoint->handshake_key_id) {
        log_debug("drop: tunnel reply does not fit");
        return 0;
    }
    struct noise_keys keys;
    if (noise_read_reply(&endpoint->handshake, data + PACKET_HEADER_SIZE,
                         PACKET_REPLY_SIZE - PACKET_HEADER_SIZE, NULL, 0) != RECO_OK ||
        noise_split(&endpoint->handshake, &keys) != RECO_OK) {
        log_warn("tunnel reply does not verify, ignored");
        return 0;
    }
    session_start(&endpoint->current, &keys, header->key_id, header->channel, now);
    sodium_memzero(&keys, sizeof keys);
    endpoint->handshaking = false;
    endpoint->handshake_attempts = 0;
    log_info("tunnel encrypted, the other side has the expected key");
    access_new_keys(&endpoint->access);
    return send_hello(endpoint, now, out);
}

size_t endpoint_close(struct endpoint *endpoint, uint64_t now, struct endpoint_output *out) {
    if (endpoint->state == ENDPOINT_CLOSING || endpoint->state == ENDPOINT_CLOSED) {
        return 0;
    }
    if (endpoint->channel == 0 || endpoint->state == ENDPOINT_PAIRING) {
        drop_tunnel(endpoint);
        endpoint->state = ENDPOINT_CLOSED;
        return 0;
    }
    drop_tunnel(endpoint);
    access_forget(&endpoint->access);
    endpoint->state = ENDPOINT_CLOSING;
    endpoint->closing_channel = endpoint->channel;
    endpoint->channel = 0;
    endpoint->close_attempts = 1;
    endpoint->retry_at = now + ENDPOINT_CLOSE_RETRY_MS;
    return send_close(endpoint, out);
}

static size_t handle_register_reply(struct endpoint *endpoint, const struct packet_header *header,
                                    const uint8_t *data, uint64_t now,
                                    struct endpoint_output *out) {
    if (!endpoint->hop_handshaking || header->key_id != endpoint->hop_key_id) {
        log_debug("drop: register reply does not fit");
        return 0;
    }
    struct noise_keys keys;
    if (noise_read_reply(&endpoint->hop_handshake, data + PACKET_HEADER_SIZE,
                         PACKET_REPLY_SIZE - PACKET_HEADER_SIZE, NULL, 0) != RECO_OK ||
        noise_split(&endpoint->hop_handshake, &keys) != RECO_OK) {
        log_warn("register reply does not verify, check the public key of the relay");
        log_event("problem", "relay-key");
        return 0;
    }
    session_start(&endpoint->hop, &keys, header->key_id, 0, now);
    endpoint->hop.type = PACKET_CONTROL;
    sodium_memzero(&keys, sizeof keys);
    endpoint->hop_handshaking = false;
    measure_relay(endpoint, now);

    bool first = endpoint->state == ENDPOINT_REGISTERING;
    if (first) {
        endpoint->state = endpoint->channel != 0 ? ENDPOINT_CONNECTED : ENDPOINT_REGISTERED;
        endpoint->missed_pings = 0;
        endpoint->ping_at = now + ENDPOINT_PING_MS;
        endpoint->register_attempts = 0;
        log_info("registered at the relay");
        log_event("relay-state", "online");
        if (endpoint->pairing.confirm_pending) {
            endpoint->pairing.confirm_pending = false;
            endpoint->pairing.attempts = 0;
            exchange_wipe(&endpoint->pairing.exchange);
            endpoint->changed = true;
        }
        if (endpoint->client && !endpoint->pairing.unpairing) {
            endpoint->open_at = endpoint_retry_time(now);
            return send_open(endpoint, out);
        }
    }
    return send_ping(endpoint, now, out);
}

static size_t handle_cookie(struct endpoint *endpoint, const struct packet_header *header,
                            uint64_t now, struct endpoint_output *out) {
    if (header->counter == endpoint->cookie) {
        return 0;
    }
    if (endpoint->hop_handshaking && header->channel == 0 &&
        header->key_id == endpoint->hop_key_id) {
        endpoint->cookie = header->counter;
        return send_register(endpoint, now, out);
    }
    if (endpoint->state == ENDPOINT_PAIRING && endpoint->pairing.exchange.started &&
        header->channel == endpoint->pairing.code.ticket) {
        endpoint->cookie = header->counter;
        return pairing_send_start(endpoint, out);
    }
    log_debug("drop: cookie for nothing we sent");
    return 0;
}

static const char *closed_text(uint8_t reason) {
    switch (reason) {
    case CONTROL_REASON_PAIR_NOT_ALLOWED:
        return "the relay does not allow this connection, was it removed there?";
    case CONTROL_REASON_ENDPOINT_NOT_REGISTERED:
        return "the other computer is not online, waiting for it";
    case CONTROL_REASON_CLOSED_BY_PEER:
        return "the other computer closed the connection";
    case CONTROL_REASON_ENDPOINT_FORGOTTEN:
        return "the other computer is gone";
    default:
        return "the connection was closed";
    }
}

static void report_closed(const struct endpoint *endpoint, uint8_t reason) {
    if (reason == CONTROL_REASON_PAIR_NOT_ALLOWED) {
        log_event("problem", "not-allowed");
    } else if (reason == CONTROL_REASON_ENDPOINT_NOT_REGISTERED && endpoint->client) {
        log_event("problem", "host-offline");
    } else if (reason == CONTROL_REASON_CLOSED_BY_PEER && endpoint->client &&
               endpoint->access.token_channel != 0) {
        log_event("problem", "closed-by-host");
    }
}

static size_t handle_closed(struct endpoint *endpoint, const struct control_message *message,
                            uint64_t now) {
    if (endpoint->channel != 0 && message->channel != 0 && message->channel != endpoint->channel) {
        log_debug("drop: closed for an old channel %08x", message->channel);
        return 0;
    }
    if (message->reason != endpoint->closed_reason) {
        endpoint->closed_reason = message->reason;
        log_info("%s", closed_text(message->reason));
        report_closed(endpoint, message->reason);
    }
    if (endpoint->client && message->reason == CONTROL_REASON_CLOSED_BY_PEER &&
        endpoint->access.token_channel == 0) {
        log_warn("the host closed the connection without accepting a code");
        log_event("problem", "code-refused");
        endpoint->failed = true;
    }
    endpoint->channel = 0;
    drop_tunnel(endpoint);
    access_forget(&endpoint->access);
    endpoint->state = ENDPOINT_REGISTERED;
    endpoint->open_at = endpoint_retry_time(now);
    if (message->reason == CONTROL_REASON_CLOSED_BY_PEER && endpoint->client) {
        endpoint->state = ENDPOINT_CLOSED;
    }
    return 0;
}

static size_t handle_control(struct endpoint *endpoint, const uint8_t *data, size_t len,
                             uint64_t now, struct endpoint_output *out) {
    uint8_t plain[CONTROL_SIZE];
    size_t plain_len = 0;
    if (session_open(&endpoint->hop, data, len, plain, sizeof plain, &plain_len) != RECO_OK) {
        log_debug("drop: control message does not verify or was seen before");
        return 0;
    }
    struct control_message message;
    if (control_parse(plain, plain_len, &message) != RECO_OK) {
        log_debug("drop: malformed control message");
        return 0;
    }
    if (endpoint->state == ENDPOINT_REGISTERING || endpoint->state == ENDPOINT_CLOSED) {
        log_debug("drop: control message in the wrong state");
        return 0;
    }

    if (message.kind == CONTROL_PONG) {
        endpoint->missed_pings = 0;
        endpoint->ping_at = now + ENDPOINT_PING_MS;
        measure_relay(endpoint, now);
        return 0;
    }
    if (message.kind == CONTROL_SLOT || message.kind == CONTROL_ALLOWED) {
        return pairing_handle_control(endpoint, &message, now);
    }
    if (message.kind != CONTROL_OPENED && message.kind != CONTROL_CLOSED) {
        log_debug("drop: unexpected control kind %u", message.kind);
        return 0;
    }
    if (sodium_memcmp(message.public_key, endpoint->peer, CONTROL_KEY_SIZE) != 0) {
        log_warn("control message about a key we do not accept, ignored");
        return 0;
    }

    if (endpoint->state == ENDPOINT_CLOSING) {
        if (message.kind == CONTROL_CLOSED && message.channel == endpoint->closing_channel) {
            endpoint->state = ENDPOINT_CLOSED;
            log_info("channel %08x closed", message.channel);
        }
        return 0;
    }
    if (endpoint->pairing.unpairing) {
        if (message.kind == CONTROL_CLOSED && message.reason == CONTROL_REASON_PAIR_NOT_ALLOWED) {
            log_info("the relay removed the pair");
            endpoint->state = ENDPOINT_CLOSED;
        }
        return 0;
    }
    if (message.kind == CONTROL_CLOSED) {
        return handle_closed(endpoint, &message, now);
    }

    if (message.channel == endpoint->channel) {
        return 0;
    }
    drop_tunnel(endpoint);
    endpoint->channel = message.channel;
    endpoint->state = ENDPOINT_CONNECTED;
    endpoint->open_attempts = 0;
    endpoint->closed_reason = CONTROL_REASON_NONE;
    log_info("channel %08x opened", endpoint->channel);
    return endpoint->client ? start_handshake(endpoint, now, out) : 0;
}

// The most precise shared network that holds the address.
static const struct route *route_to(const struct endpoint *endpoint, const uint8_t *address) {
    uint32_t wanted;
    memcpy(&wanted, address, sizeof wanted);
    const struct route *found = NULL;
    for (size_t i = 0; i < endpoint->route_count; i++) {
        const struct route *route = &endpoint->routes[i];
        uint32_t mask = htonl(UINT32_MAX << (32 - route->prefix));
        if ((wanted & mask) == (route->network.s_addr & mask) &&
            (found == NULL || route->prefix > found->prefix)) {
            found = route;
        }
    }
    return found;
}

// The client has one address. The host has its own and, for the client, those of the shared
// networks. Everything else is dropped on both sides. The host also checks the shared ports.
static bool passes(const struct endpoint *endpoint, const uint8_t *packet, size_t len,
                   bool outgoing) {
    if (len < 20 || len > SESSION_MAX_PLAIN_SIZE || packet[0] >> 4 != 4) {
        return false;
    }
    bool from_client = outgoing == endpoint->client;
    const uint8_t *client = packet + (from_client ? 12 : 16);
    const uint8_t *host = packet + (from_client ? 16 : 12);
    const struct in_addr *client_address =
        endpoint->client ? &endpoint->own_address : &endpoint->peer_address;
    const struct in_addr *host_address =
        endpoint->client ? &endpoint->peer_address : &endpoint->own_address;
    bool own = memcmp(host, &host_address->s_addr, 4) == 0;
    const struct route *route = route_to(endpoint, host);
    if (memcmp(client, &client_address->s_addr, 4) != 0 || (!own && route == NULL)) {
        return false;
    }
    // Only an entry for exactly the address of the host limits the host itself.
    if (own && route != NULL && route->prefix != 32) {
        route = NULL;
    }
    return endpoint->client || !from_client || route == NULL || route->port_count == 0 ||
           filter_to_ports(packet, len, route->ports, route->port_count);
}

static void deliver(struct endpoint *endpoint, const uint8_t *plain, size_t len, uint64_t now) {
    if (len == 0) {
        return;
    }
    if (!passes(endpoint, plain, len, false)) {
        log_debug("drop: inner packet with foreign addresses");
        return;
    }
    if (endpoint->client && !filter_incoming(&endpoint->filter, plain, len, now)) {
        log_debug("drop: the other side may not open connections to us");
        return;
    }
    memcpy(endpoint->inbound, plain, len);
    endpoint->inbound_len = len;
}

size_t endpoint_send_packet(struct endpoint *endpoint, const uint8_t *packet, size_t len,
                            uint64_t now, struct endpoint_output *out) {
    if (!endpoint->tunnel || endpoint->state != ENDPOINT_CONNECTED || !endpoint->current.active ||
        !endpoint->access.verified || !passes(endpoint, packet, len, true)) {
        return 0;
    }
    if (endpoint->client) {
        filter_outgoing(&endpoint->filter, packet, len, now);
    }
    endpoint->sent_at = now;
    return send_sealed(&endpoint->current, packet, len, out);
}

size_t endpoint_approve(struct endpoint *endpoint, bool yes, uint64_t now,
                        struct endpoint_output *out) {
    return pairing_approve(endpoint, yes, now, out);
}

static size_t host_data(struct endpoint *endpoint, const uint8_t *plain, size_t len, uint64_t now,
                        struct endpoint_output *out) {
    if (len == 0 || plain[0] != 0) {
        if (!endpoint->access.verified) {
            log_debug("drop: data before the code");
            return 0;
        }
        if (endpoint->tunnel) {
            deliver(endpoint, plain, len, now);
            return 0;
        }
        return send_sealed(&endpoint->current, plain, len, out);
    }
    struct access_message reply;
    enum access_result result =
        access_host(&endpoint->access, endpoint->channel, now, plain, len, &reply);
    if (result == ACCESS_REFUSE) {
        return refuse_channel(endpoint, out);
    }
    if (result != ACCESS_REPLY) {
        return 0;
    }
    size_t count = send_sealed(&endpoint->current, reply.data, reply.len, out);
    sodium_memzero(&reply, sizeof reply);
    if (endpoint->access.verified) {
        endpoint->sent_at = now;
        set_connected(endpoint, true);
    }
    return count;
}

static size_t client_data(struct endpoint *endpoint, const uint8_t *plain, size_t len, uint64_t now,
                          struct endpoint_output *out) {
    if (len != 0 && plain[0] == 0) {
        enum access_result result = access_client(&endpoint->access, endpoint->channel, plain, len);
        if (result == ACCESS_PROMPT) {
            log_info("enter the code that the host shows");
            log_event("code-needed", "-");
        }
        if (result == ACCESS_GRANTED) {
            set_connected(endpoint, true);
        }
        return result == ACCESS_GRANTED ? send_data(endpoint, now, out) : 0;
    }
    if (!endpoint->access.verified) {
        return 0;
    }
    if (endpoint->tunnel) {
        deliver(endpoint, plain, len, now);
        return 0;
    }
    if (len != sizeof test_payload || memcmp(plain, test_payload, len) != 0) {
        log_warn("answer has the wrong content");
        return 0;
    }
    endpoint->answers++;
    if (endpoint->goal != 0 && endpoint->answers >= endpoint->goal) {
        log_info("%u answers received", endpoint->answers);
        return endpoint_close(endpoint, now, out);
    }
    return send_data(endpoint, now, out);
}

static size_t handle_data(struct endpoint *endpoint, const struct packet_header *header,
                          const uint8_t *data, size_t len, uint64_t now,
                          struct endpoint_output *out) {
    if (endpoint->state != ENDPOINT_CONNECTED || header->channel != endpoint->channel) {
        log_debug("drop: data for channel %08x", header->channel);
        return 0;
    }
    uint8_t plain[PACKET_DATA_MAX_SIZE];
    size_t plain_len = 0;
    if (!endpoint->client && endpoint->next.active && header->key_id == endpoint->next.key_id) {
        if (session_open(&endpoint->next, data, len, plain, sizeof plain, &plain_len) != RECO_OK) {
            log_debug("drop: data does not verify");
            return 0;
        }
        endpoint->current = endpoint->next;
        session_wipe(&endpoint->next);
        access_new_keys(&endpoint->access);
        log_info("tunnel encrypted, the other side has the expected key");
    } else if (session_open(&endpoint->current, data, len, plain, sizeof plain, &plain_len) !=
               RECO_OK) {
        log_debug("drop: data does not verify or was seen before");
        return 0;
    }
    endpoint->received_at = now;
    if (endpoint->client) {
        return client_data(endpoint, plain, plain_len, now, out);
    }
    return host_data(endpoint, plain, plain_len, now, out);
}

size_t endpoint_enter_code(struct endpoint *endpoint, const char *digits, uint64_t now,
                           struct endpoint_output *out) {
    struct access_message message;
    if (!endpoint->client || endpoint->state != ENDPOINT_CONNECTED || !endpoint->current.active ||
        !access_enter(&endpoint->access, digits, &message)) {
        return 0;
    }
    endpoint->hello_at = endpoint_retry_time(now);
    size_t count = send_sealed(&endpoint->current, message.data, message.len, out);
    sodium_memzero(&message, sizeof message);
    return count;
}

static void expire_sessions(struct endpoint *endpoint, uint64_t now) {
    if (endpoint->hop.active && now - endpoint->hop.created_at >= ENDPOINT_KEY_LIFETIME_MS) {
        log_info("keys for the relay expired");
        session_wipe(&endpoint->hop);
        if (endpoint->state == ENDPOINT_REGISTERED || endpoint->state == ENDPOINT_CONNECTED) {
            endpoint->state = ENDPOINT_REGISTERING;
            endpoint->retry_at = now;
        }
    }
    struct session *sessions[] = {&endpoint->current, &endpoint->next};
    for (size_t i = 0; i < 2; i++) {
        if (sessions[i]->active && now - sessions[i]->created_at >= ENDPOINT_KEY_LIFETIME_MS) {
            log_info("tunnel keys expired");
            session_wipe(sessions[i]);
        }
    }
}

size_t endpoint_handle(struct endpoint *endpoint, const uint8_t *data, size_t len,
                       const struct sockaddr_in *from, uint64_t now, struct endpoint_output *out) {
    if (from->sin_addr.s_addr != endpoint->relay.sin_addr.s_addr ||
        from->sin_port != endpoint->relay.sin_port) {
        log_debug("drop: packet is not from the relay");
        return 0;
    }

    expire_sessions(endpoint, now);

    struct packet_header header;
    if (packet_parse(data, len, &header) != RECO_OK) {
        log_debug("drop: malformed packet of %zu bytes", len);
        return 0;
    }

    if (header.type == PACKET_DATA) {
        return handle_data(endpoint, &header, data, len, now, out);
    }
    if (header.type == PACKET_TUNNEL_INIT) {
        return handle_tunnel_init(endpoint, &header, data, now, out);
    }
    if (header.type == PACKET_TUNNEL_REPLY) {
        return handle_tunnel_reply(endpoint, &header, data, now, out);
    }
    if (header.type == PACKET_REGISTER_REPLY) {
        return handle_register_reply(endpoint, &header, data, now, out);
    }
    if (header.type == PACKET_CONTROL) {
        return handle_control(endpoint, data, len, now, out);
    }
    if (header.type == PACKET_COOKIE) {
        return handle_cookie(endpoint, &header, now, out);
    }
    if (header.type >= PACKET_JOIN_START) {
        return pairing_handle_packet(endpoint, &header, data, now, out);
    }
    log_debug("drop: type %u does not fit", header.type);
    return 0;
}

static bool waiting_for_channel(const struct endpoint *endpoint) {
    return endpoint->client && endpoint->state == ENDPOINT_REGISTERED &&
           !endpoint->pairing.unpairing;
}

static bool waiting_for_answer(const struct endpoint *endpoint) {
    return !endpoint->tunnel && endpoint->client && endpoint->state == ENDPOINT_CONNECTED &&
           endpoint->current.active && endpoint->access.verified;
}

static bool carries_traffic(const struct endpoint *endpoint) {
    return endpoint->tunnel && endpoint->state == ENDPOINT_CONNECTED && endpoint->current.active &&
           endpoint->access.verified;
}

static bool waiting_for_access(const struct endpoint *endpoint) {
    return endpoint->client && endpoint->state == ENDPOINT_CONNECTED && endpoint->current.active &&
           !endpoint->access.verified && !endpoint->access.code_needed;
}

static bool needs_handshake(const struct endpoint *endpoint) {
    return endpoint->client && endpoint->state == ENDPOINT_CONNECTED && !endpoint->handshaking;
}

size_t endpoint_tick(struct endpoint *endpoint, uint64_t now, struct endpoint_output *out) {
    expire_sessions(endpoint, now);
    size_t pairing = pairing_tick(endpoint, now, out);
    if (pairing != 0) {
        return pairing;
    }
    switch (endpoint->state) {
    case ENDPOINT_PAIRING:
        return 0;
    case ENDPOINT_REGISTERING:
        if (now < endpoint->retry_at) {
            return 0;
        }
        endpoint->retry_at = endpoint_retry_time(now);
        return send_register(endpoint, now, out);
    case ENDPOINT_CLOSING:
        if (now < endpoint->retry_at) {
            return 0;
        }
        if (endpoint->close_attempts >= ENDPOINT_MAX_CLOSE_ATTEMPTS) {
            log_warn("no confirmation for close, giving up");
            endpoint->state = ENDPOINT_CLOSED;
            return 0;
        }
        endpoint->close_attempts++;
        endpoint->retry_at = now + ENDPOINT_CLOSE_RETRY_MS;
        return send_close(endpoint, out);
    case ENDPOINT_CLOSED:
        return 0;
    case ENDPOINT_REGISTERED:
    case ENDPOINT_CONNECTED:
        break;
    }

    if (!endpoint->client && endpoint->state == ENDPOINT_CONNECTED &&
        access_expired(&endpoint->access, endpoint->channel, now)) {
        return refuse_channel(endpoint, out);
    }
    if (waiting_for_access(endpoint) && now >= endpoint->hello_at) {
        return send_hello(endpoint, now, out);
    }
    if (waiting_for_answer(endpoint) && now >= endpoint->answer_at) {
        log_warn("no answer through channel %08x", endpoint->channel);
        endpoint->failed = true;
        return endpoint_close(endpoint, now, out);
    }
    if (carries_traffic(endpoint) && endpoint->client && !endpoint->handshaking &&
        now - endpoint->received_at >= ENDPOINT_SILENCE_MS) {
        log_warn("nothing received, new handshake");
        endpoint->received_at = now;
        endpoint->handshake_attempts = 0;
        return start_handshake(endpoint, now, out);
    }
    if (carries_traffic(endpoint) && now - endpoint->sent_at >= ENDPOINT_KEEPALIVE_MS) {
        return send_data(endpoint, now, out);
    }
    if (now >= endpoint->ping_at) {
        if (endpoint->missed_pings >= ENDPOINT_MAX_MISSED_PINGS) {
            log_warn("relay does not answer, registering again");
            endpoint->state = ENDPOINT_REGISTERING;
            if (endpoint->client) {
                endpoint->channel = 0;
                drop_tunnel(endpoint);
            }
            session_wipe(&endpoint->hop);
            endpoint->retry_at = endpoint_retry_time(now);
            return send_register(endpoint, now, out);
        }
        endpoint->missed_pings++;
        endpoint->ping_at = endpoint_retry_time(now);
        return send_ping(endpoint, now, out);
    }
    if (now - endpoint->hop.created_at >= ENDPOINT_REKEY_MS && now >= endpoint->hop_retry_at) {
        return send_register(endpoint, now, out);
    }
    if (waiting_for_channel(endpoint) && now >= endpoint->open_at) {
        endpoint->open_at = endpoint_retry_time(now);
        return send_open(endpoint, out);
    }
    if (endpoint->client && endpoint->state == ENDPOINT_CONNECTED && endpoint->handshaking &&
        now >= endpoint->handshake_at) {
        if (!endpoint->current.active && endpoint->handshake_attempts >= ENDPOINT_MAX_HANDSHAKES) {
            log_warn("the host does not answer the tunnel handshake, check both public keys");
            log_event("problem", "host-silent");
            endpoint->failed = true;
            return endpoint_close(endpoint, now, out);
        }
        return start_handshake(endpoint, now, out);
    }
    if (needs_handshake(endpoint) &&
        (!endpoint->current.active || now - endpoint->current.created_at >= ENDPOINT_REKEY_MS)) {
        endpoint->handshake_attempts = 0;
        return start_handshake(endpoint, now, out);
    }
    return 0;
}

static uint64_t earlier(uint64_t a, uint64_t b) {
    return a < b ? a : b;
}

static uint64_t next_expiry(const struct endpoint *endpoint) {
    uint64_t next = ENDPOINT_NEVER;
    if (endpoint->hop.active) {
        next = earlier(next, endpoint->hop.created_at + ENDPOINT_KEY_LIFETIME_MS);
    }
    if (endpoint->current.active) {
        next = earlier(next, endpoint->current.created_at + ENDPOINT_KEY_LIFETIME_MS);
    }
    if (endpoint->next.active) {
        next = earlier(next, endpoint->next.created_at + ENDPOINT_KEY_LIFETIME_MS);
    }
    return next;
}

uint64_t endpoint_next_tick(const struct endpoint *endpoint) {
    if (endpoint->state == ENDPOINT_CLOSED) {
        return ENDPOINT_NEVER;
    }
    if (endpoint->state == ENDPOINT_PAIRING) {
        return pairing_next_tick(endpoint);
    }
    if (endpoint->state == ENDPOINT_REGISTERING || endpoint->state == ENDPOINT_CLOSING) {
        return earlier(endpoint->retry_at, next_expiry(endpoint));
    }
    uint64_t next = earlier(endpoint->ping_at, next_expiry(endpoint));
    next = earlier(next, pairing_next_tick(endpoint));
    uint64_t rekey_at = endpoint->hop.created_at + ENDPOINT_REKEY_MS;
    next = earlier(next, rekey_at > endpoint->hop_retry_at ? rekey_at : endpoint->hop_retry_at);
    if (waiting_for_channel(endpoint)) {
        next = earlier(next, endpoint->open_at);
    }
    if (waiting_for_answer(endpoint)) {
        next = earlier(next, endpoint->answer_at);
    }
    if (waiting_for_access(endpoint)) {
        next = earlier(next, endpoint->hello_at);
    }
    if (carries_traffic(endpoint)) {
        next = earlier(next, endpoint->sent_at + ENDPOINT_KEEPALIVE_MS);
        if (endpoint->client && !endpoint->handshaking) {
            next = earlier(next, endpoint->received_at + ENDPOINT_SILENCE_MS);
        }
    }
    if (!endpoint->client && endpoint->state == ENDPOINT_CONNECTED && endpoint->channel != 0 &&
        endpoint->access.code_channel == endpoint->channel) {
        next = earlier(next, endpoint->access.code_until);
    }
    if (endpoint->client && endpoint->state == ENDPOINT_CONNECTED) {
        if (endpoint->handshaking) {
            next = earlier(next, endpoint->handshake_at);
        } else if (endpoint->current.active) {
            next = earlier(next, endpoint->current.created_at + ENDPOINT_REKEY_MS);
        } else {
            next = 0;
        }
    }
    return next;
}
