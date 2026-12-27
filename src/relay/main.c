#include "platform/signals.h"
#include "platform/udp.h"
#include "reco/reco.h"
#include "relay/relay.h"

#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

#define RELAY_PORT 51820

static void handle_packet(struct relay *relay, int udp, const uint8_t *data, size_t len,
                          const struct sockaddr_in *from) {
    struct relay_output out[RELAY_MAX_OUTPUTS];
    size_t count = relay_handle(relay, data, len, from, out);
    for (size_t i = 0; i < count; i++) {
        if (sendto(udp, out[i].data, out[i].len, 0, (const struct sockaddr *)&out[i].to,
                   sizeof out[i].to) < 0) {
            perror("sendto");
        }
    }
}

static void udp_receive(struct relay *relay, int udp) {
    // Larger than PACKET_DATA_MAX_SIZE, so that packet_parse sees and rejects longer packets.
    uint8_t buf[2048];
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
        handle_packet(relay, udp, buf, (size_t)n, &from);
    }
}

static int watch(int ep, int fd) {
    struct epoll_event event = {.events = EPOLLIN, .data.fd = fd};
    return epoll_ctl(ep, EPOLL_CTL_ADD, fd, &event);
}

static int relay_run(void) {
    int udp = udp_open(RELAY_PORT);
    if (udp < 0) {
        fprintf(stderr, "reco-relay: UDP socket: %s\n", strerror(-udp));
        return -1;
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

    struct relay relay = {0};

    for (;;) {
        struct epoll_event ready;
        int count = epoll_wait(ep, &ready, 1, -1);
        if (count < 0 && errno != EINTR) {
            perror("epoll_wait");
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
            udp_receive(&relay, udp);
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

int main(void) {
    reco_status status = reco_init();
    if (status != RECO_OK) {
        fprintf(stderr, "reco-relay: %s\n", reco_status_text(status));
        return 1;
    }
    return relay_run() < 0 ? 1 : 0;
}
