#include "endpoint/tunnel.h"

#include "platform/udp.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

static void udp_receive(int udp, bool answer) {
    unsigned char buf[2048];
    for (;;) {
        struct sockaddr_in from;
        socklen_t from_len = sizeof from;
        ssize_t n = recvfrom(udp, buf, sizeof buf, 0, (struct sockaddr *)&from, &from_len);
        if (n < 0) {
            if (errno != EAGAIN) {
                perror("recvfrom");
            }
            return;
        }
        printf("received %zd bytes\n", n);
        if (answer) {
            sendto(udp, buf, (size_t)n, 0, (struct sockaddr *)&from, from_len);
        }
    }
}

int tunnel_run(const struct tunnel_config *config) {
    int udp = udp_open(config->listen_port);
    if (udp < 0) {
        fprintf(stderr, "reco: UDP socket: %s\n", strerror(-udp));
        return udp;
    }

    int ep = epoll_create1(EPOLL_CLOEXEC);
    struct epoll_event event = {.events = EPOLLIN, .data.fd = udp};
    if (ep < 0 || epoll_ctl(ep, EPOLL_CTL_ADD, udp, &event) < 0) {
        perror("epoll");
        if (ep >= 0) {
            close(ep);
        }
        close(udp);
        return -1;
    }

    if (config->has_peer) {
        sendto(udp, "hello", 5, 0, (const struct sockaddr *)&config->peer, sizeof config->peer);
    }

    for (;;) {
        struct epoll_event ready;
        int count = epoll_wait(ep, &ready, 1, -1);
        if (count < 0 && errno != EINTR) {
            perror("epoll_wait");
            break;
        }
        if (count == 1 && ready.data.fd == udp) {
            udp_receive(udp, !config->has_peer);
        }
    }

    close(ep);
    close(udp);
    return -1;
}
