#include "endpoint/tunnel.h"

#include "platform/udp.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <unistd.h>

#define PING_COUNT 10000

static int udp_receive(int udp, bool answer) {
    int count = 0;
    unsigned char buf[2048];
    for (;;) {
        struct sockaddr_in from;
        socklen_t from_len = sizeof from;
        ssize_t n = recvfrom(udp, buf, sizeof buf, 0, (struct sockaddr *)&from, &from_len);
        if (n < 0) {
            if (errno != EAGAIN) {
                perror("recvfrom");
            }
            return count;
        }
        if (answer) {
            sendto(udp, buf, (size_t)n, 0, (struct sockaddr *)&from, from_len);
        }
        count++;
    }
}

// Turns SIGINT and SIGTERM into a file descriptor that epoll can watch.
static int signal_open(void) {
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    if (sigprocmask(SIG_BLOCK, &mask, NULL) < 0) {
        return -1;
    }
    return signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
}

static int watch(int ep, int fd) {
    struct epoll_event event = {.events = EPOLLIN, .data.fd = fd};
    return epoll_ctl(ep, EPOLL_CTL_ADD, fd, &event);
}

static void send_hello(int udp, const struct tunnel_config *config) {
    if (config->has_peer) {
        sendto(udp, "hello", 5, 0, (const struct sockaddr *)&config->peer, sizeof config->peer);
    }
}

int tunnel_run(const struct tunnel_config *config) {
    int udp = udp_open(config->listen_port);
    if (udp < 0) {
        fprintf(stderr, "reco: UDP socket: %s\n", strerror(-udp));
        return udp;
    }

    int result = -1;
    int ep = -1;
    int sig = signal_open();
    if (sig < 0) {
        perror("signalfd");
        goto cleanup;
    }

    ep = epoll_create1(EPOLL_CLOEXEC);
    if (ep < 0 || watch(ep, udp) < 0 || watch(ep, sig) < 0) {
        perror("epoll");
        goto cleanup;
    }

    send_hello(udp, config);

    int total = 0;
    int timeout = config->has_peer ? 1000 : -1;

    for (;;) {
        struct epoll_event ready;
        int count = epoll_wait(ep, &ready, 1, timeout);
        if (count < 0 && errno != EINTR) {
            perror("epoll_wait");
            break;
        }
        if (count == 0) {
            fprintf(stderr, "reco: no answer, got %d of %d\n", total, PING_COUNT);
            break;
        }
        if (count != 1) {
            continue;
        }
        if (ready.data.fd == sig) {
            result = 0;
            break;
        }
        if (ready.data.fd == udp) {
            total += udp_receive(udp, !config->has_peer);
            if (config->has_peer) {
                if (total < PING_COUNT) {
                    send_hello(udp, config);
                } else {
                    printf("%d answers received\n", total);
                    result = 0;
                    break;
                }
            }
        }
    }

cleanup:
    if (ep >= 0) {
        close(ep);
    }
    if (sig >= 0) {
        close(sig);
    }
    close(udp);
    return result;
}
