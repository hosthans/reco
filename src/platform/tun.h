#ifndef RECO_PLATFORM_TUN_H
#define RECO_PLATFORM_TUN_H

#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

// Eight shared networks, and the ports of the host itself.
#define TUN_MAX_ROUTES 9
#define ROUTE_MAX_PORTS 8

struct route {
    struct in_addr network;
    uint8_t prefix;
    // Ports the client may reach there, none stands for all of them.
    uint16_t ports[ROUTE_MAX_PORTS];
    uint8_t port_count;
};

// Sends the traffic for a network into the device. Call it before the privileges are dropped.
int tun_add_route(const char *name, const struct route *route);

int tun_open(char *name, struct in_addr address, struct in_addr peer, uint8_t prefix, uint16_t mtu);

ssize_t tun_read(int fd, uint8_t *packet, size_t cap);

ssize_t tun_write(int fd, const uint8_t *packet, size_t len);

void tun_close(int fd);

int tun_lower_privileges(void);

int tun_drop_privileges(void);

#endif
