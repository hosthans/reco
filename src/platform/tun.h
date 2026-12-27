#ifndef RECO_PLATFORM_TUN_H
#define RECO_PLATFORM_TUN_H

#include <netinet/in.h>
#include <stdint.h>

int tun_open(const char *name, struct in_addr address, uint8_t prefix, uint16_t mtu);

#endif
