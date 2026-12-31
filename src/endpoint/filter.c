#include "endpoint/filter.h"

#include <string.h>

#define IP_HEADER_SIZE 20
#define TCP_HEADER_SIZE 20
#define UDP_HEADER_SIZE 8
#define ICMP_HEADER_SIZE 8

#define PROTOCOL_ICMP 1
#define PROTOCOL_TCP 6
#define PROTOCOL_UDP 17

#define TCP_SYN 0x02u
#define TCP_RST 0x04u
#define TCP_ACK 0x10u

#define ICMP_ECHO_REPLY 0
#define ICMP_UNREACHABLE 3
#define ICMP_TIME_EXCEEDED 11
#define ICMP_PARAMETER 12

struct inner {
    uint8_t protocol;
    size_t offset;
    uint32_t source;
    uint32_t destination;
    const uint8_t *data;
    size_t len;
};

static uint16_t big_endian(const uint8_t *data) {
    return (uint16_t)((data[0] << 8) | data[1]);
}

static bool parse(const uint8_t *packet, size_t len, struct inner *out) {
    if (len < IP_HEADER_SIZE || packet[0] >> 4 != 4) {
        return false;
    }
    size_t header = (size_t)(packet[0] & 0x0fu) * 4;
    size_t total = big_endian(packet + 2);
    if (header < IP_HEADER_SIZE || header > total || total > len) {
        return false;
    }
    out->protocol = packet[9];
    out->offset = (size_t)(big_endian(packet + 6) & 0x1fffu) * 8;
    memcpy(&out->source, packet + 12, sizeof out->source);
    memcpy(&out->destination, packet + 16, sizeof out->destination);
    out->data = packet + header;
    out->len = total - header;
    return true;
}

static struct filter_flow *find(struct filter *filter, uint32_t remote, uint16_t remote_port,
                                uint16_t local_port, uint64_t now) {
    for (size_t i = 0; i < FILTER_FLOWS; i++) {
        struct filter_flow *flow = &filter->flows[i];
        if (flow->used && now - flow->seen_at < FILTER_UDP_MS && flow->remote == remote &&
            flow->remote_port == remote_port && flow->local_port == local_port) {
            return flow;
        }
    }
    return NULL;
}

void filter_outgoing(struct filter *filter, const uint8_t *packet, size_t len, uint64_t now) {
    struct inner inner;
    if (!parse(packet, len, &inner) || inner.protocol != PROTOCOL_UDP || inner.offset != 0 ||
        inner.len < UDP_HEADER_SIZE) {
        return;
    }
    uint16_t local_port = big_endian(inner.data);
    uint16_t remote_port = big_endian(inner.data + 2);
    struct filter_flow *flow = find(filter, inner.destination, remote_port, local_port, now);
    if (flow == NULL) {
        flow = &filter->flows[0];
        for (size_t i = 1; i < FILTER_FLOWS && flow->used; i++) {
            struct filter_flow *other = &filter->flows[i];
            if (!other->used || other->seen_at < flow->seen_at) {
                flow = other;
            }
        }
        *flow = (struct filter_flow){.used = true,
                                     .remote = inner.destination,
                                     .remote_port = remote_port,
                                     .local_port = local_port};
    }
    flow->seen_at = now;
}

static bool tcp_passes(const struct inner *inner) {
    if (inner->len < TCP_HEADER_SIZE) {
        return false;
    }
    uint8_t flags = inner->data[13];
    return (flags & TCP_ACK) != 0 || ((flags & TCP_RST) != 0 && (flags & TCP_SYN) == 0);
}

static bool udp_passes(struct filter *filter, const struct inner *inner, uint64_t now) {
    if (inner->len < UDP_HEADER_SIZE) {
        return false;
    }
    return find(filter, inner->source, big_endian(inner->data), big_endian(inner->data + 2), now) !=
           NULL;
}

static bool icmp_passes(const struct inner *inner) {
    if (inner->len < ICMP_HEADER_SIZE) {
        return false;
    }
    uint8_t type = inner->data[0];
    return type == ICMP_ECHO_REPLY || type == ICMP_UNREACHABLE || type == ICMP_TIME_EXCEEDED ||
           type == ICMP_PARAMETER;
}

bool filter_incoming(struct filter *filter, const uint8_t *packet, size_t len, uint64_t now) {
    struct inner inner;
    if (!parse(packet, len, &inner) ||
        (inner.protocol != PROTOCOL_TCP && inner.protocol != PROTOCOL_UDP &&
         inner.protocol != PROTOCOL_ICMP)) {
        return false;
    }
    if (inner.offset != 0) {
        return inner.protocol != PROTOCOL_TCP || inner.offset >= TCP_HEADER_SIZE;
    }
    if (inner.protocol == PROTOCOL_TCP) {
        return tcp_passes(&inner);
    }
    if (inner.protocol == PROTOCOL_UDP) {
        return udp_passes(filter, &inner, now);
    }
    return icmp_passes(&inner);
}

bool filter_to_ports(const uint8_t *packet, size_t len, const uint16_t *ports, size_t count) {
    struct inner inner;
    if (!parse(packet, len, &inner)) {
        return false;
    }
    if (inner.protocol == PROTOCOL_ICMP) {
        return true;
    }
    if (inner.protocol != PROTOCOL_TCP && inner.protocol != PROTOCOL_UDP) {
        return false;
    }
    // A later fragment is useless without the first one, but it must not rewrite its ports.
    if (inner.offset != 0) {
        return inner.protocol != PROTOCOL_TCP || inner.offset >= TCP_HEADER_SIZE;
    }
    if (inner.len < (inner.protocol == PROTOCOL_TCP ? TCP_HEADER_SIZE : UDP_HEADER_SIZE)) {
        return false;
    }
    uint16_t port = big_endian(inner.data + 2);
    for (size_t i = 0; i < count; i++) {
        if (ports[i] == port) {
            return true;
        }
    }
    return false;
}
