#include "platform/udp.h"

#include <errno.h>
#include <mswsock.h>
#include <winsock2.h>

#ifndef SIO_UDP_CONNRESET
#define SIO_UDP_CONNRESET _WSAIOW(IOC_VENDOR, 12)
#endif

static int last_error(void) {
    return WSAGetLastError() == WSAEWOULDBLOCK ? -EAGAIN : -EIO;
}

int udp_open(uint16_t port) {
    SOCKET fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd == INVALID_SOCKET) {
        return -EIO;
    }
    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(port),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    u_long nonblocking = 1;
    BOOL report = FALSE;
    DWORD size = 0;
    WSAIoctl(fd, SIO_UDP_CONNRESET, &report, sizeof report, NULL, 0, &size, NULL, NULL);
    if (ioctlsocket(fd, FIONBIO, &nonblocking) != 0 ||
        bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
        int error = WSAGetLastError() == WSAEADDRINUSE ? -EADDRINUSE : -EIO;
        closesocket(fd);
        return error;
    }
    return (int)fd;
}

int udp_send(int fd, const uint8_t *data, size_t len, const struct sockaddr_in *to) {
    int sent = sendto((SOCKET)fd, (const char *)data, (int)len, 0, (const struct sockaddr *)to,
                      sizeof *to);
    return sent < 0 ? last_error() : 0;
}

ssize_t udp_receive_from(int fd, uint8_t *data, size_t cap, struct sockaddr_in *from) {
    int size = sizeof *from;
    int n = recvfrom((SOCKET)fd, (char *)data, (int)cap, 0, (struct sockaddr *)from, &size);
    return n < 0 ? last_error() : n;
}

void udp_close(int fd) {
    closesocket((SOCKET)fd);
}
