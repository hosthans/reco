#ifndef RECO_ENDPOINT_FILTER_H
#define RECO_ENDPOINT_FILTER_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FILTER_FLOWS 256
#define FILTER_UDP_MS 300000

struct filter_flow {
    bool used;
    uint32_t remote;
    uint16_t remote_port;
    uint16_t local_port;
    uint64_t seen_at;
};

struct filter {
    struct filter_flow flows[FILTER_FLOWS];
};

void filter_outgoing(struct filter *filter, const uint8_t *packet, size_t len, uint64_t now);

bool filter_incoming(struct filter *filter, const uint8_t *packet, size_t len, uint64_t now);

// What the client may send where only these ports are shared: TCP and UDP to one of them, and ICMP.
bool filter_to_ports(const uint8_t *packet, size_t len, const uint16_t *ports, size_t count);

#endif
