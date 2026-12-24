#include "tun.h"

#include <errno.h>

int tun_open(const struct tunnel_config *config) {
    /*
     * TODO step 2
     *   open()   "/dev/net/tun", O_RDWR | O_NONBLOCK | O_CLOEXEC
     *   ioctl()  TUNSETIFF with IFF_TUN | IFF_NO_PI and the device name
     *   ioctl()  on any AF_INET socket: SIOCSIFADDR, SIOCSIFNETMASK, SIOCSIFMTU,
     *            then SIOCGIFFLAGS and SIOCSIFFLAGS to add IFF_UP
     * Read: man 7 netdevice, https://docs.kernel.org/networking/tuntap.html
     */
    (void)config;
    return -ENOSYS;
}
