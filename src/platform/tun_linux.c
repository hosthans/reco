#include "platform/tun.h"

#include <errno.h>

int tun_open(const char *name, struct in_addr address, uint8_t prefix, uint16_t mtu) {
    (void)name;
    (void)address;
    (void)prefix;
    (void)mtu;
    return -ENOSYS;
}
