#include "endpoint/tunnel.h"

#include "platform/log.h"
#include "platform/signals.h"
#include "platform/udp.h"

#include "core/wire/packet.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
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
                log_error("recvfrom: %s", strerror(errno));
            }
            return count;
        }
        char text[LOG_ADDRESS_SIZE];
        log_debug("in  %zd bytes, type %u from %s", n, n > 0 ? buf[0] : 0u,
                  log_address(&from, text));
        if (n == PACKET_REPLY_SIZE && buf[0] == PACKET_REGISTER_REPLY) {
            log_info("registered at the relay");
        }
        if (answer) {
            if (sendto(udp, buf, (size_t)n, 0, (struct sockaddr *)&from, from_len) < 0) {
                log_error("sendto %s: %s", log_address(&from, text), strerror(errno));
            } else {
                log_debug("out %zd bytes (echo) to %s", n, log_address(&from, text));
            }
        }
        count++;
    }
}

static int watch(int ep, int fd) {
    struct epoll_event event = {.events = EPOLLIN, .data.fd = fd};
    return epoll_ctl(ep, EPOLL_CTL_ADD, fd, &event);
}

static void send_register(int udp, const struct tunnel_config *config) {
    uint8_t packet[PACKET_INIT_SIZE] = {0};
    struct packet_header header = {.type = PACKET_REGISTER_INIT, .key_id = config->key};
    if (packet_write_header(&header, packet, sizeof(packet)) != RECO_OK) {
        log_error("could not build the register init");
        return;
    }
    memset(packet + PACKET_HEADER_SIZE + 32, config->key, 32);
    if (sendto(udp, packet, sizeof(packet), 0, (const struct sockaddr *)&config->relay,
               sizeof(config->relay)) < 0) {
        log_error("sendto relay: %s", strerror(errno));
        return;
    }
    char text[LOG_ADDRESS_SIZE];
    log_info("register init sent to %s", log_address(&config->relay, text));
}

static void send_hello(int udp, const struct tunnel_config *config) {
    if (config->connect != 0) {
        if (sendto(udp, "hello", 5, 0, (const struct sockaddr *)&config->relay,
                   sizeof config->relay) < 0) {
            log_error("sendto relay: %s", strerror(errno));
        } else {
            log_debug("out 5 bytes (hello) to relay");
        }
    }
}

int tunnel_run(const struct tunnel_config *config) {
    int udp = udp_open(config->listen_port);
    if (udp < 0) {
        log_error("UDP socket: %s", strerror(-udp));
        return udp;
    }

    int result = -1;
    int ep = -1;
    int sig = signal_open();
    if (sig < 0) {
        log_error("signalfd: %s", strerror(errno));
        goto cleanup;
    }

    ep = epoll_create1(EPOLL_CLOEXEC);
    if (ep < 0 || watch(ep, udp) < 0 || watch(ep, sig) < 0) {
        log_error("epoll: %s", strerror(errno));
        goto cleanup;
    }

    log_info("%s started", config->connect != 0 ? "client" : "host");
    send_register(udp, config);

    int total = 0;
    int timeout = config->connect != 0 ? 1000 : -1;

    for (;;) {
        struct epoll_event ready;
        int count = epoll_wait(ep, &ready, 1, timeout);
        if (count < 0 && errno != EINTR) {
            log_error("epoll_wait: %s", strerror(errno));
            break;
        }
        if (count == 0) {
            log_warn("no answer, got %d of %d", total, PING_COUNT);
            break;
        }
        if (count != 1) {
            continue;
        }
        if (ready.data.fd == sig) {
            log_info("signal received, stopping");
            result = 0;
            break;
        }
        if (ready.data.fd == udp) {
            total += udp_receive(udp, config->connect == 0);
            if (config->connect != 0) {
                if (total < PING_COUNT) {
                    send_hello(udp, config);
                } else {
                    log_info("%d answers received", total);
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
