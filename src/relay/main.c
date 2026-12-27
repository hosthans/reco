#include "platform/clock.h"
#include "platform/keys.h"
#include "platform/log.h"
#include "platform/signals.h"
#include "platform/state.h"
#include "platform/udp.h"
#include "reco/reco.h"
#include "relay/relay.h"
#include "relay/store.h"

#include <errno.h>
#include <netinet/in.h>
#include <sodium.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

#define RELAY_PORT 51820

static void send_outputs(int udp, const struct relay_output *out, size_t count) {
    for (size_t i = 0; i < count; i++) {
        char text[LOG_ADDRESS_SIZE];
        log_address(&out[i].to, text);
        if (sendto(udp, out[i].data, out[i].len, 0, (const struct sockaddr *)&out[i].to,
                   sizeof out[i].to) < 0) {
            log_error("sendto %s: %s", text, strerror(errno));
            continue;
        }
        log_debug("out %zu bytes, type %u to %s", out[i].len, out[i].data[0], text);
    }
}

static void handle_packet(struct relay *relay, int udp, const uint8_t *data, size_t len,
                          const struct sockaddr_in *from) {
    char text[LOG_ADDRESS_SIZE];
    log_debug("in  %zu bytes, type %u from %s", len, len > 0 ? data[0] : 0u,
              log_address(from, text));

    struct relay_output out[RELAY_MAX_OUTPUTS];
    send_outputs(udp, out, relay_handle(relay, data, len, from, clock_now_ms(), out));
}

struct relay_files {
    char key[STATE_PATH_SIZE];
    char list[STATE_PATH_SIZE];
    char invite[STATE_PATH_SIZE];
};

static struct relay_files files;

static void load_invite(struct relay *relay) {
    struct code code;
    uint64_t until = 0;
    if (store_read_invite(files.invite, &code, &until) != 0) {
        return;
    }
    uint64_t wall = clock_wall_ms();
    if (until > wall && until - wall <= RELAY_INVITE_MS) {
        relay_invite(relay, &code, clock_now_ms() + (until - wall));
    }
    code_wipe(&code);
}

static void save_changes(struct relay *relay) {
    if (!relay->changed) {
        return;
    }
    int result = store_save(relay, files.list);
    if (result != 0) {
        log_error("%s: %s", files.list, strerror(-result));
        return;
    }
    relay->changed = false;
}

static void expire(struct relay *relay, int udp) {
    struct relay_output out[RELAY_MAX_CHANNELS];
    send_outputs(udp, out, relay_expire(relay, clock_now_ms(), out));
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
                log_error("recvfrom: %s", strerror(errno));
            }
            return;
        }
        if (n > 0 && buf[0] == PACKET_JOIN_START) {
            load_invite(relay);
        }
        handle_packet(relay, udp, buf, (size_t)n, &from);
        if (relay->join.exchange.answered) {
            state_delete(files.invite);
        }
        save_changes(relay);
    }
}

static int watch(int ep, int fd) {
    struct epoll_event event = {.events = EPOLLIN, .data.fd = fd};
    return epoll_ctl(ep, EPOLL_CTL_ADD, fd, &event);
}

static int relay_run(struct relay *relay) {
    int udp = udp_open(RELAY_PORT);
    if (udp < 0) {
        log_error("UDP socket: %s", strerror(-udp));
        return -1;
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

    log_info("relay listening on UDP port %d", RELAY_PORT);

    for (;;) {
        struct epoll_event ready;
        int count = epoll_wait(ep, &ready, 1, 1000);
        if (count < 0 && errno != EINTR) {
            log_error("epoll_wait: %s", strerror(errno));
            break;
        }
        expire(relay, udp);
        if (count != 1) {
            continue;
        }
        if (ready.data.fd == sig) {
            log_info("signal received, stopping");
            result = 0;
            break;
        }
        if (ready.data.fd == udp) {
            udp_receive(relay, udp);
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

static bool prepare_files(const char *dir) {
    char chosen[STATE_PATH_SIZE];
    int result = 0;
    if (dir == NULL) {
        result = state_default_dir("reco-relay", chosen, sizeof chosen);
        dir = chosen;
    }
    if (result == 0) {
        result = state_make_dir(dir);
    }
    if (result == 0) {
        result = state_path(dir, "relay.key", files.key, sizeof files.key);
    }
    if (result == 0) {
        result = state_path(dir, "relay.list", files.list, sizeof files.list);
    }
    if (result == 0) {
        result = state_path(dir, "invite", files.invite, sizeof files.invite);
    }
    if (result != 0) {
        log_error("state directory: %s", strerror(-result));
    }
    return result == 0;
}

static bool load(struct relay *relay) {
    int result = keys_load(files.key, relay->identity.secret_key);
    if (result == -ENOENT) {
        randombytes_buf(relay->identity.secret_key, sizeof relay->identity.secret_key);
        result = keys_create(files.key, relay->identity.secret_key);
    }
    if (result != 0) {
        log_error("%s: %s", files.key, strerror(-result));
        return false;
    }
    if (noise_public_key(relay->identity.secret_key, relay->identity.public_key) != RECO_OK) {
        log_error("%s: unusable key", files.key);
        return false;
    }
    result = store_load(relay, files.list);
    if (result != 0 && result != -ENOENT) {
        log_error("%s: %s", files.list, strerror(-result));
        return false;
    }
    return true;
}

static int invite(void) {
    struct code code = {.ticket = code_new_ticket()};
    code_new_secret(&code);
    char text[CODE_TEXT_SIZE];
    int result = store_write_invite(files.invite, &code, clock_wall_ms() + RELAY_INVITE_MS);
    if (result != 0 || !code_format(&code, text)) {
        log_error("%s: %s", files.invite, strerror(-result));
        return 1;
    }
    printf("Invite for one new host, valid for 10 minutes:\n\n    %s\n\n", text);
    printf("On the host: reco join <ip of this relay>:%d %s\n", RELAY_PORT, text);
    code_wipe(&code);
    sodium_memzero(text, sizeof text);
    return 0;
}

int main(int argc, char **argv) {
    bool inviting = argc > 1 && strcmp(argv[1], "invite") == 0;
    int first = inviting ? 2 : 1;
    const char *dir = NULL;
    if (argc == first + 2 && strcmp(argv[first], "--state") == 0) {
        dir = argv[first + 1];
    } else if (argc != first) {
        fputs("Usage: reco-relay [invite] [--state <directory>]\n", stderr);
        return 2;
    }
    reco_status status = reco_init();
    if (status != RECO_OK) {
        log_error("%s", reco_status_text(status));
        return 1;
    }
    if (!prepare_files(dir)) {
        return 1;
    }
    if (inviting) {
        return invite();
    }
    static struct relay relay;
    int result = 1;
    if (load(&relay)) {
        result = relay_run(&relay) < 0 ? 1 : 0;
    }
    sodium_memzero(&relay, sizeof relay);
    return result;
}
