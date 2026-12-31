#ifndef RECO_ENDPOINT_HANDLER_H
#define RECO_ENDPOINT_HANDLER_H

#include "core/crypto/code.h"
#include "core/crypto/exchange.h"
#include "core/crypto/noise.h"
#include "core/crypto/session.h"
#include "core/wire/packet.h"
#include "endpoint/access.h"
#include "endpoint/filter.h"
#include "platform/tun.h"

#include <netinet/in.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ENDPOINT_PING_MS 25000
#define ENDPOINT_RETRY_MS 5000
#define ENDPOINT_RETRY_JITTER_MS 1000
#define ENDPOINT_CLOSE_RETRY_MS 1000
#define ENDPOINT_ANSWER_MS 5000
#define ENDPOINT_MAX_MISSED_PINGS 3
#define ENDPOINT_QUIET_ATTEMPTS 3
#define ENDPOINT_MAX_CLOSE_ATTEMPTS 4
#define ENDPOINT_NEVER UINT64_MAX
#define ENDPOINT_REKEY_MS 120000
#define ENDPOINT_KEY_LIFETIME_MS 180000
#define ENDPOINT_MAX_HANDSHAKES 3
#define ENDPOINT_OFFER_MS 300000
#define ENDPOINT_PAIRED_MS 60000
#define ENDPOINT_MAX_PAIR_ATTEMPTS 12
#define ENDPOINT_MAX_PAIR_FAILURES 3
#define ENDPOINT_APPROVAL_MS 45000
#define ENDPOINT_KEEPALIVE_MS 10000
#define ENDPOINT_SILENCE_MS 25000
#define ENDPOINT_FINGERPRINT_SIZE 17

enum endpoint_state {
    ENDPOINT_REGISTERING,
    ENDPOINT_REGISTERED,
    ENDPOINT_CONNECTED,
    ENDPOINT_CLOSING,
    ENDPOINT_CLOSED,
    ENDPOINT_PAIRING
};

struct pairing {
    uint8_t purpose;
    bool offering;
    bool unpairing;
    bool allow_pending;
    bool confirm_pending;
    bool confirm_sent;
    struct code code;
    struct exchange exchange;
    unsigned attempts;
    unsigned failures;
    uint64_t retry_at;
    uint64_t until;
    bool ask;
    bool approval_pending;
    uint8_t candidate[NOISE_KEY_SIZE];
    uint64_t approval_until;
};

struct endpoint {
    struct sockaddr_in relay;
    struct noise_keypair identity;
    uint8_t relay_key[NOISE_KEY_SIZE];
    uint8_t peer[NOISE_KEY_SIZE];
    bool client;
    unsigned goal;
    uint64_t wall_offset;

    struct session hop;
    struct noise_handshake hop_handshake;
    bool hop_handshaking;
    uint16_t hop_key_id;
    uint64_t hop_retry_at;
    uint64_t cookie;
    struct session current;
    struct session next;
    struct noise_handshake handshake;
    bool handshaking;
    uint16_t handshake_key_id;
    unsigned handshake_attempts;
    uint64_t handshake_at;
    uint64_t timestamp_sent;
    uint64_t timestamp_seen;

    enum endpoint_state state;
    bool failed;
    uint32_t channel;
    uint32_t closing_channel;
    uint64_t counter;
    unsigned answers;
    unsigned missed_pings;
    unsigned close_attempts;
    uint64_t retry_at;
    uint64_t ping_at;
    uint64_t open_at;
    uint64_t answer_at;
    struct access access;
    uint64_t hello_at;
    struct pairing pairing;
    bool changed;

    bool tunnel;
    struct in_addr own_address;
    struct in_addr peer_address;
    // Networks behind the host that the client may reach.
    struct route routes[TUN_MAX_ROUTES];
    size_t route_count;
    struct filter filter;
    bool connected;
    unsigned register_attempts;
    unsigned open_attempts;
    uint8_t closed_reason;
    uint64_t sent_at;
    uint64_t received_at;
    // When the last request left, and the round trip to the relay that its answer showed.
    uint64_t asked_at;
    uint64_t relay_ms;
    uint8_t inbound[SESSION_MAX_PLAIN_SIZE];
    size_t inbound_len;
};

struct endpoint_output {
    size_t len;
    uint8_t data[PACKET_DATA_MAX_SIZE];
};

size_t endpoint_handle(struct endpoint *endpoint, const uint8_t *data, size_t len,
                       const struct sockaddr_in *from, uint64_t now, struct endpoint_output *out);

size_t endpoint_tick(struct endpoint *endpoint, uint64_t now, struct endpoint_output *out);

uint64_t endpoint_next_tick(const struct endpoint *endpoint);

size_t endpoint_close(struct endpoint *endpoint, uint64_t now, struct endpoint_output *out);

size_t endpoint_enter_code(struct endpoint *endpoint, const char *digits, uint64_t now,
                           struct endpoint_output *out);

size_t endpoint_send_packet(struct endpoint *endpoint, const uint8_t *packet, size_t len,
                            uint64_t now, struct endpoint_output *out);

size_t endpoint_approve(struct endpoint *endpoint, bool yes, uint64_t now,
                        struct endpoint_output *out);

void endpoint_fingerprint(const uint8_t *public_key, char *out);

void endpoint_start_join(struct endpoint *endpoint, const struct code *code);

void endpoint_start_pair(struct endpoint *endpoint, const struct code *code);

void endpoint_start_offer(struct endpoint *endpoint);

void endpoint_start_unpair(struct endpoint *endpoint);

void endpoint_wipe(struct endpoint *endpoint);

#endif
