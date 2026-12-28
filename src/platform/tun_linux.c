#include "platform/tun.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/capability.h>
#include <linux/if_tun.h>
#include <net/if.h>
#include <net/route.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

static int set_address(int sock, struct ifreq *request, unsigned long what,
                       struct in_addr address) {
    struct sockaddr_in value = {.sin_family = AF_INET, .sin_addr = address};
    memcpy(&request->ifr_addr, &value, sizeof value);
    return ioctl(sock, what, request) < 0 ? -errno : 0;
}

static int configure(const char *name, struct in_addr address, uint8_t prefix, uint16_t mtu) {
    int sock = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (sock < 0) {
        return -errno;
    }
    struct ifreq request = {0};
    memcpy(request.ifr_name, name, strlen(name));
    struct in_addr mask = {.s_addr = htonl(prefix == 0 ? 0 : UINT32_MAX << (32 - prefix))};
    int result = set_address(sock, &request, SIOCSIFADDR, address);
    if (result == 0) {
        result = set_address(sock, &request, SIOCSIFNETMASK, mask);
    }
    if (result == 0) {
        request.ifr_mtu = mtu;
        result = ioctl(sock, SIOCSIFMTU, &request) < 0 ? -errno : 0;
    }
    if (result == 0 && ioctl(sock, SIOCGIFFLAGS, &request) < 0) {
        result = -errno;
    }
    if (result == 0) {
        request.ifr_flags = (short)(request.ifr_flags | IFF_UP);
        result = ioctl(sock, SIOCSIFFLAGS, &request) < 0 ? -errno : 0;
    }
    close(sock);
    return result;
}

int tun_add_route(const char *name, const struct route *route) {
    char device[IFNAMSIZ] = {0};
    if (strlen(name) >= sizeof device || route->prefix == 0 || route->prefix > 32) {
        return -EINVAL;
    }
    memcpy(device, name, strlen(name));
    struct rtentry entry = {.rt_flags = RTF_UP, .rt_dev = device};
    struct sockaddr_in network = {.sin_family = AF_INET, .sin_addr = route->network};
    struct sockaddr_in mask = {.sin_family = AF_INET,
                               .sin_addr.s_addr = htonl(UINT32_MAX << (32 - route->prefix))};
    memcpy(&entry.rt_dst, &network, sizeof network);
    memcpy(&entry.rt_genmask, &mask, sizeof mask);
    int sock = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (sock < 0) {
        return -errno;
    }
    int result = ioctl(sock, SIOCADDRT, &entry) < 0 ? -errno : 0;
    close(sock);
    return result;
}

int tun_open(char *name, struct in_addr address, struct in_addr peer, uint8_t prefix,
             uint16_t mtu) {
    (void)peer;
    if (strlen(name) >= IFNAMSIZ || prefix > 32) {
        return -EINVAL;
    }
    int fd = open("/dev/net/tun", O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return -errno;
    }
    struct ifreq request = {.ifr_flags = IFF_TUN | IFF_NO_PI};
    memcpy(request.ifr_name, name, strlen(name));
    int result = ioctl(fd, TUNSETIFF, &request) < 0 ? -errno : 0;
    if (result == 0) {
        result = configure(name, address, prefix, mtu);
    }
    if (result != 0) {
        close(fd);
        return result;
    }
    return fd;
}

ssize_t tun_read(int fd, uint8_t *packet, size_t cap) {
    return read(fd, packet, cap);
}

ssize_t tun_write(int fd, const uint8_t *packet, size_t len) {
    return write(fd, packet, len);
}

void tun_close(int fd) {
    close(fd);
}

int tun_lower_privileges(void) {
    return 0;
}

int tun_drop_privileges(void) {
    struct __user_cap_header_struct header = {.version = _LINUX_CAPABILITY_VERSION_3};
    struct __user_cap_data_struct none[_LINUX_CAPABILITY_U32S_3] = {0};
    if (syscall(SYS_capset, &header, none) < 0 || prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) < 0) {
        return -errno;
    }
    return 0;
}
