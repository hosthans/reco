#ifndef RECO_PLATFORM_TUN_H
#define RECO_PLATFORM_TUN_H

#include <netinet/in.h>
#include <stdint.h>

#define TUN_MAX_ROUTES 8

struct route {
    struct in_addr network;
    uint8_t prefix;
};

// Sends the traffic for a network into the device. Call it before the privileges are dropped.
int tun_add_route(const char *name, const struct route *route);

int tun_open(const char *name, struct in_addr address, uint8_t prefix, uint16_t mtu);

int tun_drop_privileges(void);

#endif
