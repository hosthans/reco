#include "endpoint/tunnel.h"

#include "endpoint/handler.h"
#include "platform/clock.h"
#include "platform/keys.h"
#include "platform/log.h"
#include "platform/signals.h"
#include "platform/state.h"
#include "platform/udp.h"

#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <sodium.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <unistd.h>

#define PING_COUNT 10000

static void send_to_relay(int udp, const struct endpoint *endpoint,
                          const struct endpoint_output *out) {
    char text[LOG_ADDRESS_SIZE];
    log_address(&endpoint->relay, text);
    if (sendto(udp, out->data, out->len, 0, (const struct sockaddr *)&endpoint->relay,
               sizeof endpoint->relay) < 0) {
        log_error("sendto %s: %s", text, strerror(errno));
        return;
    }
    log_debug("out %zu bytes, type %u to %s", out->len, out->data[0], text);
}

static void udp_receive(int udp, struct endpoint *endpoint) {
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
        char text[LOG_ADDRESS_SIZE];
        log_debug("in  %zd bytes, type %u from %s", n, n > 0 ? buf[0] : 0u,
                  log_address(&from, text));

        struct endpoint_output out;
        if (endpoint_handle(endpoint, buf, (size_t)n, &from, clock_now_ms(), &out) == 1) {
            send_to_relay(udp, endpoint, &out);
        }
    }
}

static int watch(int ep, int fd) {
    struct epoll_event event = {.events = EPOLLIN, .data.fd = fd};
    return epoll_ctl(ep, EPOLL_CTL_ADD, fd, &event);
}

static int wait_time(const struct endpoint *endpoint) {
    uint64_t next = endpoint_next_tick(endpoint);
    uint64_t now = clock_now_ms();
    if (next == ENDPOINT_NEVER) {
        return -1;
    }
    if (next <= now) {
        return 0;
    }
    return next - now > INT_MAX ? INT_MAX : (int)(next - now);
}

struct line {
    char text[32];
    size_t len;
    bool too_long;
};

static void enter_line(int udp, struct endpoint *endpoint, struct line *line) {
    char digits[sizeof line->text];
    size_t count = 0;
    for (size_t i = 0; i < line->len; i++) {
        if (line->text[i] != ' ') {
            digits[count++] = line->text[i];
        }
    }
    digits[count] = '\0';
    struct endpoint_output out;
    if (!line->too_long && endpoint_enter_code(endpoint, digits, clock_now_ms(), &out) == 1) {
        send_to_relay(udp, endpoint, &out);
    } else if (endpoint->access.code_needed) {
        log_warn("the code has %d digits", ACCESS_CODE_DIGITS);
    }
    sodium_memzero(digits, sizeof digits);
}

static bool read_code(int udp, struct endpoint *endpoint, struct line *line) {
    char buf[64];
    ssize_t n = read(STDIN_FILENO, buf, sizeof buf);
    if (n <= 0) {
        return n < 0 && (errno == EAGAIN || errno == EINTR);
    }
    for (ssize_t i = 0; i < n; i++) {
        if (buf[i] == '\n') {
            enter_line(udp, endpoint, line);
            line->len = 0;
            line->too_long = false;
        } else if (line->len < sizeof line->text - 1) {
            line->text[line->len++] = buf[i];
        } else {
            line->too_long = true;
        }
    }
    return true;
}

struct state_files {
    char key[STATE_PATH_SIZE];
    char relay[STATE_PATH_SIZE];
    char peer[STATE_PATH_SIZE];
};

#define ENTRY_SIZE 128
#define HEX_SIZE (2 * NOISE_KEY_SIZE)

static bool parse_key(const char *text, uint8_t *key) {
    size_t len = 0;
    const char *end = NULL;
    return sodium_hex2bin(key, NOISE_KEY_SIZE, text, HEX_SIZE, NULL, &len, &end) == 0 &&
           len == NOISE_KEY_SIZE && end == text + HEX_SIZE && strcmp(end, "\n") == 0;
}

static int prepare_files(const char *dir, struct state_files *files) {
    char chosen[STATE_PATH_SIZE];
    int result = 0;
    if (dir == NULL) {
        result = state_default_dir("reco", chosen, sizeof chosen);
        dir = chosen;
    }
    if (result == 0) {
        result = state_make_dir(dir);
    }
    if (result == 0) {
        result = state_path(dir, "key", files->key, sizeof files->key);
    }
    if (result == 0) {
        result = state_path(dir, "relay", files->relay, sizeof files->relay);
    }
    if (result == 0) {
        result = state_path(dir, "peer", files->peer, sizeof files->peer);
    }
    return result;
}

static int load_identity(const struct state_files *files, struct noise_keypair *identity) {
    int result = keys_load(files->key, identity->secret_key);
    if (result == -ENOENT) {
        result = keys_create(files->key, identity->secret_key);
    }
    if (result == 0 && noise_public_key(identity->secret_key, identity->public_key) != RECO_OK) {
        result = -EINVAL;
    }
    return result;
}

static int load_relay(const struct state_files *files, struct endpoint *endpoint) {
    char entry[ENTRY_SIZE];
    int result = state_read(files->relay, entry, sizeof entry);
    if (result != 0) {
        return result;
    }
    char *space = strchr(entry, ' ');
    if (space == NULL) {
        return -EINVAL;
    }
    *space = '\0';
    return config_parse_relay(entry, &endpoint->relay) && parse_key(space + 1, endpoint->relay_key)
               ? 0
               : -EINVAL;
}

// The file holds the role of the other computer and its public key.
static int load_peer(const struct state_files *files, uint8_t *peer, bool *peer_is_host) {
    char entry[ENTRY_SIZE];
    int result = state_read(files->peer, entry, sizeof entry);
    if (result != 0) {
        return result;
    }
    *peer_is_host = strncmp(entry, "host ", 5) == 0;
    const char *key = *peer_is_host ? entry + 5 : entry + 7;
    if (!*peer_is_host && strncmp(entry, "client ", 7) != 0) {
        return -EINVAL;
    }
    return parse_key(key, peer) ? 0 : -EINVAL;
}

static bool save_state(const struct state_files *files, const struct endpoint *endpoint) {
    char address[INET_ADDRSTRLEN];
    char hex[HEX_SIZE + 1];
    char entry[ENTRY_SIZE];
    if (inet_ntop(AF_INET, &endpoint->relay.sin_addr, address, sizeof address) == NULL) {
        return false;
    }
    sodium_bin2hex(hex, sizeof hex, endpoint->relay_key, NOISE_KEY_SIZE);
    snprintf(entry, sizeof entry, "%s:%u %s\n", address, ntohs(endpoint->relay.sin_port), hex);
    int result = state_write(files->relay, entry);
    if (result == 0 && !sodium_is_zero(endpoint->peer, NOISE_KEY_SIZE)) {
        sodium_bin2hex(hex, sizeof hex, endpoint->peer, NOISE_KEY_SIZE);
        snprintf(entry, sizeof entry, "%s %s\n", endpoint->client ? "host" : "client", hex);
        result = state_write(files->peer, entry);
    }
    if (result != 0) {
        log_error("cannot store the keys: %s", strerror(-result));
    }
    return result == 0;
}

static bool set_up(const struct tunnel_config *config, const struct state_files *files,
                   struct endpoint *endpoint) {
    bool peer_is_host = false;
    int peer = load_peer(files, endpoint->peer, &peer_is_host);
    if (peer != 0 && peer != -ENOENT) {
        log_error("%s: %s", files->peer, strerror(-peer));
        return false;
    }
    bool paired = peer == 0;
    if (!config->has_relay) {
        int relay = load_relay(files, endpoint);
        if (relay != 0) {
            log_error("no relay stored, use reco join or reco connect with a code (%s)",
                      strerror(-relay));
            return false;
        }
    }

    switch (config->command) {
    case COMMAND_JOIN:
        if (paired) {
            log_error("already paired, run reco unpair first");
            return false;
        }
        endpoint_start_join(endpoint, &config->code);
        return true;
    case COMMAND_HOST:
        if (paired && peer_is_host) {
            log_error("this computer is paired as a client");
            return false;
        }
        if (!paired) {
            endpoint_start_offer(endpoint);
        }
        return true;
    case COMMAND_CONNECT:
        endpoint->client = true;
        if (config->has_code) {
            if (paired) {
                log_error("already paired, use reco connect without a code, or reco unpair");
                return false;
            }
            endpoint_start_pair(endpoint, &config->code);
            return true;
        }
        if (!paired || !peer_is_host) {
            log_error("not paired with a host, use reco connect <relay ip:port> <code>");
            return false;
        }
        return true;
    case COMMAND_UNPAIR:
        if (!paired) {
            log_error("not paired");
            return false;
        }
        endpoint->client = peer_is_host;
        endpoint_start_unpair(endpoint);
        return true;
    }
    return false;
}

static bool run_loop(int ep, int udp, int sig, const struct tunnel_config *config,
                     const struct state_files *files, struct endpoint *endpoint) {
    bool stopping = false;
    struct line line = {0};
    while (endpoint->state != ENDPOINT_CLOSED) {
        struct endpoint_output out;
        if (endpoint_tick(endpoint, clock_now_ms(), &out) == 1) {
            send_to_relay(udp, endpoint, &out);
        }
        if (endpoint->changed) {
            endpoint->changed = false;
            if (!save_state(files, endpoint)) {
                return false;
            }
            if (config->command == COMMAND_JOIN) {
                log_info("joined the relay, now run: reco host");
                break;
            }
        }
        if (endpoint->state == ENDPOINT_CLOSED) {
            break;
        }

        struct epoll_event ready;
        int count = epoll_wait(ep, &ready, 1, wait_time(endpoint));
        if (count < 0 && errno != EINTR) {
            log_error("epoll_wait: %s", strerror(errno));
            return false;
        }
        if (count != 1) {
            continue;
        }
        if (ready.data.fd == udp) {
            udp_receive(udp, endpoint);
            continue;
        }

        if (ready.data.fd == STDIN_FILENO) {
            if (!read_code(udp, endpoint, &line)) {
                epoll_ctl(ep, EPOLL_CTL_DEL, STDIN_FILENO, NULL);
            }
            continue;
        }

        struct signalfd_siginfo info;
        if (read(sig, &info, sizeof info) != (ssize_t)sizeof info) {
            continue;
        }
        log_info("signal received, stopping");
        if (stopping) {
            break;
        }
        stopping = true;
        if (endpoint_close(endpoint, clock_now_ms(), &out) == 1) {
            send_to_relay(udp, endpoint, &out);
        }
    }
    return !endpoint->failed;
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

    struct state_files files;
    int prepared = prepare_files(config->state_dir, &files);
    if (prepared != 0) {
        log_error("state directory: %s", strerror(-prepared));
        goto cleanup;
    }

    struct endpoint endpoint = {
        .relay = config->relay,
        .goal = PING_COUNT,
        .wall_offset = clock_wall_ms() - clock_now_ms(),
    };
    int loaded = load_identity(&files, &endpoint.identity);
    if (loaded != 0) {
        log_error("%s: %s", files.key, strerror(-loaded));
    } else if (set_up(config, &files, &endpoint)) {
        if (endpoint.client && watch(ep, STDIN_FILENO) < 0) {
            log_warn("cannot read a code from standard input: %s", strerror(errno));
        }
        if (run_loop(ep, udp, sig, config, &files, &endpoint)) {
            result = 0;
        }
        if (config->command == COMMAND_UNPAIR) {
            int deleted = state_delete(files.peer);
            if (deleted != 0) {
                log_error("%s: %s", files.peer, strerror(-deleted));
                result = -1;
            } else {
                log_info("pairing removed on this computer");
            }
        }
    }
    endpoint_wipe(&endpoint);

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
