#include "endpoint/tunnel.h"

#include "endpoint/handler.h"
#include "platform/clock.h"
#include "platform/keys.h"
#include "platform/log.h"
#include "platform/signals.h"
#include "platform/state.h"
#include "platform/tun.h"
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

#define RECEIVE_BATCH 64

static void udp_receive(int udp, int tun, struct endpoint *endpoint) {
    // Larger than PACKET_DATA_MAX_SIZE, so that packet_parse sees and rejects longer packets.
    uint8_t buf[2048];
    for (int i = 0; i < RECEIVE_BATCH; i++) {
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
        if (endpoint->inbound_len != 0) {
            if (tun >= 0 && write(tun, endpoint->inbound, endpoint->inbound_len) < 0) {
                log_debug("write to the network device: %s", strerror(errno));
            }
            endpoint->inbound_len = 0;
        }
    }
}

static void tun_receive(int udp, int tun, struct endpoint *endpoint) {
    uint8_t packet[2048];
    for (int i = 0; i < RECEIVE_BATCH; i++) {
        ssize_t n = read(tun, packet, sizeof packet);
        if (n <= 0) {
            return;
        }
        struct endpoint_output out;
        if (endpoint_send_packet(endpoint, packet, (size_t)n, clock_now_ms(), &out) == 1) {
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
    if (endpoint->pairing.approval_pending) {
        bool yes = !line->too_long && (strcmp(digits, "y") == 0 || strcmp(digits, "yes") == 0);
        if (endpoint_approve(endpoint, yes, clock_now_ms(), &out) == 1) {
            send_to_relay(udp, endpoint, &out);
        }
    } else if (!line->too_long &&
               endpoint_enter_code(endpoint, digits, clock_now_ms(), &out) == 1) {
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

#define ENTRY_SIZE 384
#define UNPAIR_WAIT_MS 10000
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

static int load_relay(const struct state_files *files, struct endpoint *endpoint, char *name) {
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
    snprintf(name, CONFIG_RELAY_SIZE, "%.*s", CONFIG_RELAY_SIZE - 1, entry);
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

static bool save_state(const struct state_files *files, const struct endpoint *endpoint,
                       const char *relay_name) {
    char hex[HEX_SIZE + 1];
    char entry[ENTRY_SIZE];
    sodium_bin2hex(hex, sizeof hex, endpoint->relay_key, NOISE_KEY_SIZE);
    snprintf(entry, sizeof entry, "%s %s\n", relay_name, hex);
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
                   struct endpoint *endpoint, char *relay_name) {
    bool peer_is_host = false;
    int peer = load_peer(files, endpoint->peer, &peer_is_host);
    if (peer != 0 && peer != -ENOENT) {
        log_error("%s: %s", files->peer, strerror(-peer));
        return false;
    }
    bool paired = peer == 0;
    if (!config->has_relay) {
        int relay = load_relay(files, endpoint, relay_name);
        if (relay != 0) {
            log_error("no relay stored, use reco join or reco connect with a code (%s)",
                      strerror(-relay));
            return false;
        }
    }

    if (config->has_relay) {
        snprintf(relay_name, CONFIG_RELAY_SIZE, "%s", config->relay_name);
    }

    switch (config->command) {
    case COMMAND_STATUS:
        return false;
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

static bool run_loop(int ep, int udp, int sig, int tun, const struct tunnel_config *config,
                     const struct state_files *files, struct endpoint *endpoint,
                     const char *relay_name) {
    bool stopping = false;
    struct line line = {0};
    uint64_t unpair_until = clock_now_ms() + UNPAIR_WAIT_MS;
    while (endpoint->state != ENDPOINT_CLOSED) {
        if (config->command == COMMAND_UNPAIR && clock_now_ms() >= unpair_until) {
            log_warn("the relay does not confirm, removing the pairing on this computer only");
            return false;
        }
        struct endpoint_output out;
        if (endpoint_tick(endpoint, clock_now_ms(), &out) == 1) {
            send_to_relay(udp, endpoint, &out);
        }
        if (endpoint->changed) {
            endpoint->changed = false;
            if (!save_state(files, endpoint, relay_name)) {
                return false;
            }
            if (config->command == COMMAND_JOIN) {
                log_info("joined the relay, now run: reco host");
                log_event("joined", "-");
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
            udp_receive(udp, tun, endpoint);
            continue;
        }
        if (ready.data.fd == tun) {
            tun_receive(udp, tun, endpoint);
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

static int show_status(const struct state_files *files) {
    struct endpoint endpoint = {0};
    char name[CONFIG_RELAY_SIZE] = "";
    char entry[ENTRY_SIZE];
    if (state_read(files->relay, entry, sizeof entry) == 0) {
        char *space = strchr(entry, ' ');
        if (space != NULL) {
            *space = '\0';
            snprintf(name, sizeof name, "%.*s", CONFIG_RELAY_SIZE - 1, entry);
        }
    }
    bool peer_is_host = false;
    int peer = load_peer(files, endpoint.peer, &peer_is_host);
    if (peer != 0 && peer != -ENOENT) {
        log_error("%s: %s", files->peer, strerror(-peer));
        return -1;
    }
    char fingerprint[ENDPOINT_FINGERPRINT_SIZE] = "";
    if (peer == 0) {
        endpoint_fingerprint(endpoint.peer, fingerprint);
    }
    printf("relay: %s\n", name[0] != '\0' ? name : "none");
    printf("paired: %s %s\n",
           peer != 0      ? "no"
           : peer_is_host ? "with host"
                          : "with client",
           fingerprint);
    log_event("relay", name[0] != '\0' ? name : "-");
    log_event("peer", peer != 0 ? "none" : peer_is_host ? "host" : "client");
    return 0;
}

static int open_network_device(const struct tunnel_config *config) {
    int tun = tun_open(config->tun_name, config->address, config->prefix, config->mtu);
    if (tun < 0) {
        log_error("network device %s: %s", config->tun_name, strerror(-tun));
        log_error("install reco, or run: sudo setcap cap_net_admin+ep <path of reco>");
        log_event("error", "no-network-device");
    }
    return tun;
}

int tunnel_run(const struct tunnel_config *config) {
    if (config->events) {
        log_enable_events();
    }
    bool tunnel = config->command == COMMAND_HOST || config->command == COMMAND_CONNECT;
    int tun = -1;
    if (tunnel && !config->test_traffic) {
        tun = open_network_device(config);
        if (tun < 0) {
            return -1;
        }
        // Only the client sends these networks into the tunnel. The host reaches them as before.
        for (size_t i = 0; config->command == COMMAND_CONNECT && i < config->route_count; i++) {
            int added = tun_add_route(config->tun_name, &config->routes[i]);
            if (added != 0) {
                log_warn("cannot add a route into the tunnel: %s", strerror(-added));
            }
        }
    }
    int dropped = tun_drop_privileges();

    int result = -1;
    int ep = -1;
    int sig = -1;
    int udp = -1;
    if (dropped != 0) {
        log_error("cannot drop privileges: %s", strerror(-dropped));
        goto cleanup;
    }

    struct state_files files;
    int prepared = prepare_files(config->state_dir, &files);
    if (prepared != 0) {
        log_error("state directory: %s", strerror(-prepared));
        goto cleanup;
    }
    if (config->command == COMMAND_STATUS) {
        result = show_status(&files);
        goto cleanup;
    }

    udp = udp_open(config->listen_port);
    if (udp < 0) {
        log_error("UDP socket: %s", strerror(-udp));
        goto cleanup;
    }
    sig = signal_open();
    if (sig < 0) {
        log_error("signalfd: %s", strerror(errno));
        goto cleanup;
    }
    ep = epoll_create1(EPOLL_CLOEXEC);
    if (ep < 0 || watch(ep, udp) < 0 || watch(ep, sig) < 0 || (tun >= 0 && watch(ep, tun) < 0)) {
        log_error("epoll: %s", strerror(errno));
        goto cleanup;
    }

    struct endpoint endpoint = {
        .relay = config->relay,
        .wall_offset = clock_wall_ms() - clock_now_ms(),
        .tunnel = tunnel,
        .own_address = config->address,
        .peer_address = config->peer_address,
        .route_count = config->route_count,
        .pairing.ask = true,
    };
    memcpy(endpoint.routes, config->routes, sizeof endpoint.routes);
    char relay_name[CONFIG_RELAY_SIZE] = "";
    int loaded = load_identity(&files, &endpoint.identity);
    if (loaded != 0) {
        log_error("%s: %s", files.key, strerror(-loaded));
    } else if (set_up(config, &files, &endpoint, relay_name)) {
        char fingerprint[ENDPOINT_FINGERPRINT_SIZE];
        endpoint_fingerprint(endpoint.identity.public_key, fingerprint);
        log_info("this computer is %s", fingerprint);
        log_event("fingerprint", fingerprint);
        bool asks = config->command == COMMAND_HOST || config->command == COMMAND_CONNECT;
        if (asks && watch(ep, STDIN_FILENO) < 0) {
            log_warn("cannot read from standard input: %s", strerror(errno));
        }
        if (run_loop(ep, udp, sig, tun, config, &files, &endpoint, relay_name)) {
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
    if (udp >= 0) {
        close(udp);
    }
    if (tun >= 0) {
        close(tun);
    }
    return result;
}
