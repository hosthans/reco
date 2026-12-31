#include "endpoint/tunnel.h"

#include "core/crypto/totp.h"
#include "endpoint/handler.h"
#include "platform/clock.h"
#include "platform/log.h"
#include "platform/signals.h"
#include "platform/state.h"
#include "platform/tun.h"
#include "platform/udp.h"
#include "platform/vault.h"
#include "platform/wait.h"

#include <arpa/inet.h>
#include <errno.h>
#include <limits.h>
#include <sodium.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static void send_to_relay(int udp, const struct endpoint *endpoint,
                          const struct endpoint_output *out) {
    char text[LOG_ADDRESS_SIZE];
    log_address(&endpoint->relay, text);
    int sent = udp_send(udp, out->data, out->len, &endpoint->relay);
    if (sent != 0) {
        log_error("sendto %s: %s", text, strerror(-sent));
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
        ssize_t n = udp_receive_from(udp, buf, sizeof buf, &from);
        if (n < 0) {
            if (n != -EAGAIN) {
                log_error("recvfrom: %s", strerror((int)-n));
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
            if (tun >= 0 && tun_write(tun, endpoint->inbound, endpoint->inbound_len) < 0) {
                log_debug("write to the network device: %s", strerror(errno));
            }
            endpoint->inbound_len = 0;
        }
    }
}

static void tun_receive(int udp, int tun, struct endpoint *endpoint) {
    uint8_t packet[2048];
    for (int i = 0; i < RECEIVE_BATCH; i++) {
        ssize_t n = tun_read(tun, packet, sizeof packet);
        if (n <= 0) {
            return;
        }
        struct endpoint_output out;
        if (endpoint_send_packet(endpoint, packet, (size_t)n, clock_now_ms(), &out) == 1) {
            send_to_relay(udp, endpoint, &out);
        }
    }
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

static bool enter_line(int udp, struct endpoint *endpoint, struct line *line) {
    char digits[sizeof line->text];
    size_t count = 0;
    for (size_t i = 0; i < line->len; i++) {
        if (line->text[i] != ' ') {
            digits[count++] = line->text[i];
        }
    }
    digits[count] = '\0';
    if (!line->too_long && strcmp(digits, "stop") == 0) {
        return true;
    }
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
    return false;
}

static bool read_code(int udp, struct endpoint *endpoint, struct line *line, bool *stop) {
    char buf[64];
    ssize_t n = wait_read_input(buf, sizeof buf);
    if (n <= 0) {
        return n == -EAGAIN || n == -EINTR;
    }
    for (ssize_t i = 0; i < n; i++) {
        if (buf[i] == '\n') {
            *stop |= enter_line(udp, endpoint, line);
            line->len = 0;
            line->too_long = false;
        } else if (buf[i] == '\r') {
            continue;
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
    char networks[STATE_PATH_SIZE];
    char authenticator[STATE_PATH_SIZE];
    char label[STATE_PATH_SIZE];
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
    if (result == 0) {
        result = state_path(dir, "networks", files->networks, sizeof files->networks);
    }
    if (result == 0) {
        result =
            state_path(dir, "authenticator", files->authenticator, sizeof files->authenticator);
    }
    if (result == 0) {
        result = state_path(dir, "label", files->label, sizeof files->label);
    }
    return result;
}

static int migrate_files(const struct state_files *files) {
    const char *paths[] = {files->key, files->relay, files->peer, files->networks,
                           files->authenticator};
#ifndef _WIN32
    if (chmod(files->networks, S_IRUSR | S_IWUSR) != 0 && errno != ENOENT) {
        log_warn("%s: %s", files->networks, strerror(errno));
    }
#endif
    for (size_t i = 0; i < sizeof paths / sizeof *paths; i++) {
        int result = vault_migrate(paths[i]);
        if (result != 0) {
            log_error("%s: cannot encrypt: %s", paths[i], strerror(-result));
            return result;
        }
    }
    return 0;
}

static int load_identity(const struct state_files *files, struct noise_keypair *identity) {
    char text[2 * NOISE_KEY_SIZE + 2];
    int result = vault_read(files->key, text, sizeof text);
    if (result == -ENOENT) {
        randombytes_buf(identity->secret_key, NOISE_KEY_SIZE);
        sodium_bin2hex(text, sizeof text, identity->secret_key, NOISE_KEY_SIZE);
        text[HEX_SIZE] = '\n';
        text[HEX_SIZE + 1] = '\0';
        result = vault_write(files->key, text);
    } else if (result == 0 && !parse_key(text, identity->secret_key)) {
        result = -EINVAL;
    }
    if (result == 0 && noise_public_key(identity->secret_key, identity->public_key) != RECO_OK) {
        result = -EINVAL;
    }
    sodium_memzero(text, sizeof text);
    return result;
}

static int save_networks(const struct state_files *files, const char *list) {
    struct noise_keypair identity;
    int result = load_identity(files, &identity);
    sodium_memzero(&identity, sizeof identity);
    if (result == 0) {
        result = vault_write(files->networks, strcmp(list, "none") == 0 ? "" : list);
    }
    if (result != 0) {
        log_error("cannot store the networks: %s", strerror(-result));
        return -1;
    }
    return 0;
}

static int save_label(const struct state_files *files, const char *label) {
    struct noise_keypair identity;
    int result = load_identity(files, &identity);
    sodium_memzero(&identity, sizeof identity);
    if (result == 0) {
        result = vault_write(files->label, strcmp(label, "none") == 0 ? "" : label);
    }
    if (result != 0) {
        log_error("cannot store the name: %s", strerror(-result));
        return -1;
    }
    return 0;
}

static int show_label(const struct state_files *files) {
    char label[CONFIG_LABEL_SIZE];
    int result = vault_read(files->label, label, sizeof label);
    if (result == -ENOENT) {
        label[0] = '\0';
    } else if (result != 0) {
        log_error("%s: %s", files->label, strerror(-result));
        return -1;
    }
    printf("label: %s\n", label[0] != '\0' ? label : "none");
    log_event("label", label[0] != '\0' ? label : "none");
    return 0;
}

static int show_networks(const struct state_files *files) {
    char list[CONFIG_NETWORKS_SIZE];
    int result = vault_read(files->networks, list, sizeof list);
    if (result != 0 && result != -ENOENT) {
        log_error("%s: %s", files->networks, strerror(-result));
        return -1;
    }
    for (char *c = list; *c != '\0'; c++) {
        if (*c == '\n' || *c == '\r') {
            *c = ',';
        }
    }
    printf("networks: %s\n", list[0] != '\0' ? list : "none");
    log_event("networks", list[0] != '\0' ? list : "none");
    return 0;
}

// The file holds "new" or "on" and the secret. A new one counts after its first right code.
static int load_authenticator(const struct state_files *files, uint8_t *secret, bool *on) {
    char entry[ENTRY_SIZE];
    int result = vault_read(files->authenticator, entry, sizeof entry);
    *on = result == 0 && strncmp(entry, "on ", 3) == 0;
    if (result == 0) {
        const char *hex = *on ? entry + 3 : entry + 4;
        size_t len = 0;
        if ((!*on && strncmp(entry, "new ", 4) != 0) ||
            sodium_hex2bin(secret, TOTP_SECRET_SIZE, hex, strlen(hex), "\n", &len, NULL) != 0 ||
            len != TOTP_SECRET_SIZE) {
            result = -EINVAL;
            *on = false;
        }
    }
    sodium_memzero(entry, sizeof entry);
    return result;
}

static int store_authenticator(const struct state_files *files, const char *state,
                               const uint8_t *secret) {
    char hex[2 * TOTP_SECRET_SIZE + 1];
    char entry[ENTRY_SIZE];
    sodium_bin2hex(hex, sizeof hex, secret, TOTP_SECRET_SIZE);
    snprintf(entry, sizeof entry, "%s %s\n", state, hex);
    int result = vault_write(files->authenticator, entry);
    sodium_memzero(hex, sizeof hex);
    sodium_memzero(entry, sizeof entry);
    return result;
}

static int change_authenticator(const struct tunnel_config *config,
                                const struct state_files *files) {
    uint8_t secret[TOTP_SECRET_SIZE] = {0};
    bool on = false;
    struct noise_keypair identity;
    int result = load_identity(files, &identity);
    sodium_memzero(&identity, sizeof identity);
    if (result == 0 && config->authenticator == AUTHENTICATOR_NEW) {
        randombytes_buf(secret, sizeof secret);
        result = store_authenticator(files, "new", secret);
        if (result == 0) {
            char text[TOTP_TEXT_SIZE];
            totp_text(secret, text);
            char uri[128];
            snprintf(uri, sizeof uri, "otpauth://totp/reco:host?secret=%s&issuer=reco", text);
            printf("add this to your authenticator app: %s\n%s\n", text, uri);
            printf("then run: reco authenticator confirm <code of the app>\n");
            log_event("authenticator-uri", uri);
            sodium_memzero(text, sizeof text);
            sodium_memzero(uri, sizeof uri);
        }
    } else if (result == 0 && config->authenticator == AUTHENTICATOR_CONFIRM) {
        result = load_authenticator(files, secret, &on);
        uint64_t step = 0;
        if (result == 0 &&
            !totp_check(secret, clock_wall_ms() / 1000, (const uint8_t *)config->digits, &step)) {
            log_error("wrong code, check the clock of this computer and of the phone");
            sodium_memzero(secret, sizeof secret);
            return -1;
        }
        if (result == 0) {
            result = store_authenticator(files, "on", secret);
        }
    } else if (result == 0 && config->authenticator == AUTHENTICATOR_OFF) {
        result = state_delete(files->authenticator);
        result = result == -ENOENT ? 0 : result;
    }
    if (result == 0) {
        int loaded = load_authenticator(files, secret, &on);
        result = loaded == -ENOENT ? 0 : loaded;
    }
    sodium_memzero(secret, sizeof secret);
    if (result != 0) {
        log_error("authenticator: %s", strerror(-result));
        return -1;
    }
    printf("authenticator: %s\n", on ? "on" : "off");
    log_event("authenticator", on ? "on" : "off");
    return 0;
}

static int load_relay(const struct state_files *files, struct endpoint *endpoint, char *name) {
    char entry[ENTRY_SIZE];
    int result = vault_read(files->relay, entry, sizeof entry);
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
    int result = vault_read(files->peer, entry, sizeof entry);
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
    int result = vault_write(files->relay, entry);
    if (result == 0 && !sodium_is_zero(endpoint->peer, NOISE_KEY_SIZE)) {
        sodium_bin2hex(hex, sizeof hex, endpoint->peer, NOISE_KEY_SIZE);
        snprintf(entry, sizeof entry, "%s %s\n", endpoint->client ? "host" : "client", hex);
        result = vault_write(files->peer, entry);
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
    case COMMAND_NETWORKS:
    case COMMAND_PASSWORD:
    case COMMAND_AUTHENTICATOR:
    case COMMAND_LABEL:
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

// The window shows the round trip to the relay.
static void report(const struct endpoint *endpoint, uint64_t *reported) {
    if (endpoint->relay_ms != *reported) {
        *reported = endpoint->relay_ms;
        char text[24];
        snprintf(text, sizeof text, "%llu", (unsigned long long)*reported);
        log_event("latency", text);
    }
}

static bool run_loop(int udp, int sig, int tun, const struct tunnel_config *config,
                     const struct state_files *files, struct endpoint *endpoint,
                     const char *relay_name) {
    bool stopping = false;
    struct line line = {0};
    uint64_t reported = 0;
    uint64_t unpair_until = clock_now_ms() + UNPAIR_WAIT_MS;
    while (endpoint->state != ENDPOINT_CLOSED) {
        if (config->command == COMMAND_UNPAIR && clock_now_ms() >= unpair_until) {
            log_warn("the relay does not confirm, removing the pairing on this computer only");
            return false;
        }
        report(endpoint, &reported);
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

        int ready = wait_for(wait_time(endpoint));
        if (ready < 0) {
            log_error("waiting: %s", strerror(-ready));
            return false;
        }
        endpoint->access.wall_ms = clock_wall_ms();
        if ((ready & WAIT_UDP) != 0) {
            udp_receive(udp, tun, endpoint);
        }
        if ((ready & WAIT_TUN) != 0) {
            tun_receive(udp, tun, endpoint);
        }
        bool stop = (ready & WAIT_SIGNAL) != 0 && signal_read(sig);
        if ((ready & WAIT_INPUT) != 0 && !read_code(udp, endpoint, &line, &stop)) {
            wait_watch_input(false);
        }
        if (!stop) {
            continue;
        }
        log_info("stopping");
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
    if (vault_read(files->relay, entry, sizeof entry) == 0) {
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
    uint8_t secret[TOTP_SECRET_SIZE];
    bool app = false;
    load_authenticator(files, secret, &app);
    sodium_memzero(secret, sizeof secret);
    printf("authenticator: %s\n", app ? "on" : "off");
    log_event("authenticator", app ? "on" : "off");
    return 0;
}

static int open_network_device(const struct tunnel_config *config, char *name) {
    int tun = tun_open(name, config->address, config->peer_address, config->prefix, config->mtu);
    if (tun < 0) {
        log_error("network device %s: %s", config->tun_name, strerror(-tun));
#if defined(__APPLE__)
        log_error("install reco, or run it with sudo");
#elif defined(_WIN32)
        log_error("install reco, its service creates the network device");
#else
        log_error("install reco, or run: sudo setcap cap_net_admin+ep <path of reco>");
#endif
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
        char name[IF_NAMESIZE];
        memcpy(name, config->tun_name, sizeof name);
        tun = open_network_device(config, name);
        if (tun < 0) {
            return -1;
        }
        log_event("device", name);
        // Only the client sends these networks into the tunnel. The host reaches them as before.
        for (size_t i = 0; config->command == COMMAND_CONNECT && i < config->route_count; i++) {
            int added = tun_add_route(name, &config->routes[i]);
            if (added != 0) {
                log_warn("cannot add a route into the tunnel: %s", strerror(-added));
            }
        }
    }
    int dropped = tun_drop_privileges();

    int result = -1;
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
    if (migrate_files(&files) != 0) {
        goto cleanup;
    }
    if (config->command == COMMAND_PASSWORD) {
        struct noise_keypair identity;
        int unlocked = load_identity(&files, &identity);
        sodium_memzero(&identity, sizeof identity);
        if (unlocked != 0) {
            log_error("%s: %s", files.key, strerror(-unlocked));
        }
        result = unlocked == 0 ? 0 : -1;
        goto cleanup;
    }
    if (config->command == COMMAND_NETWORKS) {
        result = config->networks[0] != '\0' ? save_networks(&files, config->networks)
                                             : show_networks(&files);
        goto cleanup;
    }
    if (config->command == COMMAND_LABEL) {
        result = config->label[0] != '\0' ? save_label(&files, config->label) : show_label(&files);
        goto cleanup;
    }
    if (config->command == COMMAND_AUTHENTICATOR) {
        result = change_authenticator(config, &files);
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
        log_error("signals: %s", strerror(errno));
        goto cleanup;
    }
    int opened = wait_open(udp, sig, tun);
    if (opened != 0) {
        log_error("waiting: %s", strerror(-opened));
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
        if (config->command == COMMAND_HOST) {
            int app = load_authenticator(&files, endpoint.access.app_secret, &endpoint.access.app);
            if (app != 0 && app != -ENOENT) {
                log_warn("authenticator not used: %s", strerror(-app));
            }
        }
        char fingerprint[ENDPOINT_FINGERPRINT_SIZE];
        endpoint_fingerprint(endpoint.identity.public_key, fingerprint);
        log_info("this computer is %s", fingerprint);
        log_event("fingerprint", fingerprint);
        bool asks = config->command == COMMAND_HOST || config->command == COMMAND_CONNECT;
#ifdef _WIN32
        asks = true;
#endif
        wait_watch_input(asks);
        if (run_loop(udp, sig, tun, config, &files, &endpoint, relay_name)) {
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
    vault_forget();
    if (sig >= 0) {
        signal_close(sig);
    }
    if (udp >= 0) {
        udp_close(udp);
    }
    if (tun >= 0) {
        tun_close(tun);
    }
    return result;
}
