#include "platform/tun.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <net/if.h>
#include <net/if_dl.h>
#include <net/if_utun.h>
#include <net/route.h>
#include <netinet/in_var.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/kern_control.h>
#include <sys/socket.h>
#include <sys/sys_domain.h>
#include <sys/uio.h>
#include <unistd.h>

#define FAMILY_SIZE sizeof(uint32_t)

static void raise_privileges(void) {
    int ignored = seteuid(0);
    (void)ignored;
}

void tun_close(int fd) {
    close(fd);
}

int tun_lower_privileges(void) {
    return getuid() != 0 && seteuid(getuid()) < 0 ? -errno : 0;
}

static struct sockaddr_in ipv4(struct in_addr address) {
    return (struct sockaddr_in){
        .sin_len = sizeof(struct sockaddr_in), .sin_family = AF_INET, .sin_addr = address};
}

static int configure(const char *name, struct in_addr address, struct in_addr peer, uint8_t prefix,
                     uint16_t mtu) {
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (sock < 0) {
        return -errno;
    }
    struct in_addr mask = {.s_addr = htonl(prefix == 0 ? 0 : UINT32_MAX << (32 - prefix))};
    struct in_aliasreq alias = {0};
    strlcpy(alias.ifra_name, name, sizeof alias.ifra_name);
    alias.ifra_addr = ipv4(address);
    alias.ifra_broadaddr = ipv4(peer);
    alias.ifra_mask = ipv4(mask);
    struct ifreq request = {0};
    strlcpy(request.ifr_name, name, sizeof request.ifr_name);

    int result = ioctl(sock, SIOCAIFADDR, &alias) < 0 ? -errno : 0;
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
    unsigned int index = if_nametoindex(name);
    if (index == 0 || route->prefix == 0 || route->prefix > 32) {
        return -EINVAL;
    }
    struct {
        struct rt_msghdr header;
        struct sockaddr_in network;
        struct sockaddr_dl device;
        struct sockaddr_in mask;
    } message = {
        .header = {.rtm_msglen = sizeof message,
                   .rtm_version = RTM_VERSION,
                   .rtm_type = RTM_ADD,
                   .rtm_flags = RTF_UP | RTF_STATIC,
                   .rtm_addrs = RTA_DST | RTA_GATEWAY | RTA_NETMASK,
                   .rtm_seq = 1},
        .network = ipv4(route->network),
        .device = {.sdl_len = sizeof(struct sockaddr_dl),
                   .sdl_family = AF_LINK,
                   .sdl_index = (unsigned short)index},
        .mask = ipv4((struct in_addr){.s_addr = htonl(UINT32_MAX << (32 - route->prefix))}),
    };

    raise_privileges();
    int result = 0;
    int sock = socket(PF_ROUTE, SOCK_RAW, AF_INET);
    if (sock < 0 || write(sock, &message, sizeof message) < 0) {
        result = -errno;
    }
    if (sock >= 0) {
        close(sock);
    }
    int lowered = tun_lower_privileges();
    return result != 0 ? result : lowered;
}

static uint32_t unit_of(const char *name) {
    if (strncmp(name, "utun", 4) != 0 || name[4] < '0' || name[4] > '9') {
        return 0;
    }
    char *end;
    unsigned long number = strtoul(name + 4, &end, 10);
    return *end == '\0' && number < UINT16_MAX ? (uint32_t)number + 1 : 0;
}

static int create(int fd, char *name) {
    struct ctl_info info = {0};
    strlcpy(info.ctl_name, UTUN_CONTROL_NAME, sizeof info.ctl_name);
    if (ioctl(fd, CTLIOCGINFO, &info) < 0) {
        return -errno;
    }
    struct sockaddr_ctl address = {.sc_len = sizeof address,
                                   .sc_family = AF_SYSTEM,
                                   .ss_sysaddr = AF_SYS_CONTROL,
                                   .sc_id = info.ctl_id,
                                   .sc_unit = unit_of(name)};
    if (connect(fd, (const struct sockaddr *)&address, sizeof address) < 0) {
        return -errno;
    }
    socklen_t size = IF_NAMESIZE;
    if (getsockopt(fd, SYSPROTO_CONTROL, UTUN_OPT_IFNAME, name, &size) < 0 ||
        fcntl(fd, F_SETFD, FD_CLOEXEC) < 0 || fcntl(fd, F_SETFL, O_NONBLOCK) < 0) {
        return -errno;
    }
    return 0;
}

int tun_open(char *name, struct in_addr address, struct in_addr peer, uint8_t prefix,
             uint16_t mtu) {
    if (prefix > 32) {
        return -EINVAL;
    }
    raise_privileges();
    int fd = socket(PF_SYSTEM, SOCK_DGRAM, SYSPROTO_CONTROL);
    int result = fd < 0 ? -errno : create(fd, name);
    if (result == 0) {
        result = configure(name, address, peer, prefix, mtu);
    }
    int lowered = tun_lower_privileges();
    if (result == 0) {
        result = lowered;
    }
    if (result != 0) {
        if (fd >= 0) {
            close(fd);
        }
        return result;
    }
    return fd;
}

ssize_t tun_read(int fd, uint8_t *packet, size_t cap) {
    uint32_t family;
    struct iovec parts[] = {{.iov_base = &family, .iov_len = FAMILY_SIZE},
                            {.iov_base = packet, .iov_len = cap}};
    ssize_t n = readv(fd, parts, 2);
    return n < (ssize_t)FAMILY_SIZE ? -1 : n - (ssize_t)FAMILY_SIZE;
}

ssize_t tun_write(int fd, const uint8_t *packet, size_t len) {
    uint32_t family = htonl(len > 0 && packet[0] >> 4 == 6 ? AF_INET6 : AF_INET);
    struct iovec parts[] = {{.iov_base = &family, .iov_len = FAMILY_SIZE},
                            {.iov_base = (void *)(uintptr_t)packet, .iov_len = len}};
    ssize_t n = writev(fd, parts, 2);
    return n < (ssize_t)FAMILY_SIZE ? -1 : n - (ssize_t)FAMILY_SIZE;
}

static bool id_from_environment(const char *variable, uint32_t *id) {
    const char *text = getenv(variable);
    if (text == NULL || *text < '0' || *text > '9') {
        return false;
    }
    char *end;
    unsigned long value = strtoul(text, &end, 10);
    *id = (uint32_t)value;
    return *end == '\0' && value != 0 && value < UINT32_MAX;
}

int tun_drop_privileges(void) {
    uid_t user = getuid();
    gid_t group = getgid();
    bool sudo = user == 0 && id_from_environment("SUDO_UID", &user) &&
                id_from_environment("SUDO_GID", &group);
    if (user == 0) {
        return 0;
    }
    raise_privileges();
    if (sudo && setgroups(1, &group) < 0) {
        return -errno;
    }
    if (setgid(group) < 0 || setuid(user) < 0) {
        return -errno;
    }
    return seteuid(0) == 0 ? -EPERM : 0;
}
