#include "platform/udp.h"

#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

int udp_open(uint16_t port) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return -errno;
    }

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(port),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };

    if (fcntl(fd, F_SETFD, FD_CLOEXEC) < 0 || fcntl(fd, F_SETFL, O_NONBLOCK) < 0 ||
        bind(fd, (struct sockaddr *)&addr, sizeof addr) < 0) {
        int error = errno;
        close(fd);
        return -error;
    }
    return fd;
}

int udp_send(int fd, const uint8_t *data, size_t len, const struct sockaddr_in *to) {
    return sendto(fd, data, len, 0, (const struct sockaddr *)to, sizeof *to) < 0 ? -errno : 0;
}

ssize_t udp_receive_from(int fd, uint8_t *data, size_t cap, struct sockaddr_in *from) {
    socklen_t size = sizeof *from;
    ssize_t n = recvfrom(fd, data, cap, 0, (struct sockaddr *)from, &size);
    return n < 0 ? -errno : n;
}

void udp_close(int fd) {
    close(fd);
}
