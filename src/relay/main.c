#include "platform/clock.h"
#include "platform/control_socket.h"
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
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define SERVICE_DIR "/var/lib/reco-relay"
#define REQUEST_SIZE 128
#define REQUEST_WORDS 3
#define HOST_SIZE 254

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
    char address[STATE_PATH_SIZE];
    char port[STATE_PATH_SIZE];
    char control[STATE_PATH_SIZE];
};

static struct relay_files files;

static void load_invite(struct relay *relay) {
    struct code code;
    uint64_t until = 0;
    char name[RELAY_NAME_SIZE];
    if (store_read_invite(files.invite, &code, &until, name) != 0) {
        return;
    }
    uint64_t wall = clock_wall_ms();
    if (until > wall && until - wall <= RELAY_INVITE_MS) {
        relay_invite(relay, &code, clock_now_ms() + (until - wall));
        snprintf(relay->join.name, sizeof relay->join.name, "%s", name);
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

#define RECEIVE_BATCH 64

static void udp_receive(struct relay *relay, int udp) {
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
        if (n > 0 && buf[0] == PACKET_JOIN_START) {
            load_invite(relay);
        }
        handle_packet(relay, udp, buf, (size_t)n, &from);
        if (relay->invite_used) {
            state_delete(files.invite);
            relay->invite_used = false;
        }
        save_changes(relay);
    }
}

static size_t split(char *line, char **words) {
    size_t count = 0;
    char *rest = NULL;
    for (char *word = strtok_r(line, " ", &rest); word != NULL && count < REQUEST_WORDS;
         word = strtok_r(NULL, " ", &rest)) {
        words[count++] = word;
    }
    return count;
}

static void answer_command(struct relay *relay, int udp, int listener) {
    char request[REQUEST_SIZE];
    int fd = control_accept(listener, request, sizeof request);
    if (fd < 0) {
        return;
    }
    char *words[REQUEST_WORDS];
    size_t argc = split(request, words);
    char *reply = NULL;
    size_t len = 0;
    FILE *text = open_memstream(&reply, &len);
    if (text != NULL) {
        static struct relay_output out[RELAY_ADMIN_MAX_OUTPUTS];
        size_t count = 0;
        fputc('0', text);
        int result = relay_admin(relay, argc, words, clock_now_ms(), text, out, &count);
        send_outputs(udp, out, count);
        save_changes(relay);
        if (fclose(text) == 0 && len > 0) {
            reply[0] = result == 0 ? '0' : '1';
            (void)control_send(fd, reply, len);
        }
        free(reply);
    }
    close(fd);
}

static int watch(int ep, int fd) {
    struct epoll_event event = {.events = EPOLLIN, .data.fd = fd};
    return epoll_ctl(ep, EPOLL_CTL_ADD, fd, &event);
}

static bool load_port(uint16_t *port) {
    int result = store_read_port(files.port, port);
    if (result != 0) {
        log_error("%s: %s", files.port, strerror(-result));
    }
    return result == 0;
}

static int relay_run(struct relay *relay) {
    uint16_t port = 0;
    if (!load_port(&port)) {
        return -1;
    }
    int udp = udp_open(port);
    if (udp < 0) {
        log_error("UDP socket: %s", strerror(-udp));
        return -1;
    }

    int result = -1;
    int ep = -1;
    int listener = control_listen(files.control);
    if (listener < 0) {
        log_warn("no commands possible while running, %s: %s", files.control, strerror(-listener));
    }
    int sig = signal_open();
    if (sig < 0) {
        log_error("signalfd: %s", strerror(errno));
        goto cleanup;
    }

    ep = epoll_create1(EPOLL_CLOEXEC);
    if (ep < 0 || watch(ep, udp) < 0 || watch(ep, sig) < 0 ||
        (listener >= 0 && watch(ep, listener) < 0)) {
        log_error("epoll: %s", strerror(errno));
        goto cleanup;
    }

    log_info("relay listening on UDP port %u", (unsigned)port);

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
        if (ready.data.fd == listener) {
            answer_command(relay, udp, listener);
        }
    }

cleanup:
    if (ep >= 0) {
        close(ep);
    }
    if (sig >= 0) {
        close(sig);
    }
    if (listener >= 0) {
        close(listener);
        (void)state_delete(files.control);
    }
    close(udp);
    return result;
}

static bool prepare_files(const char *dir) {
    char chosen[STATE_PATH_SIZE];
    int result = 0;
    struct stat info;
    if (dir == NULL && stat(SERVICE_DIR, &info) == 0) {
        dir = SERVICE_DIR;
    }
    if (dir == NULL) {
        result = state_default_dir("reco-relay", chosen, sizeof chosen);
        dir = chosen;
    }
    if (result == 0) {
        result = control_become_owner(dir);
    }
    if (result == 0) {
        result = state_make_dir(dir);
    }
    if (result == 0 && access(dir, R_OK | W_OK | X_OK) < 0) {
        result = -errno;
    }
    const struct {
        const char *name;
        char *path;
    } all[] = {{"relay.key", files.key}, {"relay.list", files.list},
               {"invite", files.invite}, {"address", files.address},
               {"port", files.port},     {"control.sock", files.control}};
    for (size_t i = 0; result == 0 && i < sizeof all / sizeof *all; i++) {
        result = state_path(dir, all[i].name, all[i].path, STATE_PATH_SIZE);
    }
    if (result == -EACCES) {
        log_error("%s belongs to the service, use: sudo reco-relay ...", dir);
    } else if (result != 0) {
        log_error("state directory %s: %s", dir, strerror(-result));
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

static bool relay_host_characters(const char *name) {
    return name[0] != '-' && strspn(name, "abcdefghijklmnopqrstuvwxyz"
                                          "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") == strlen(name);
}

static bool valid_host(const char *name) {
    size_t len = strlen(name);
    return len > 0 && len < HOST_SIZE && relay_host_characters(name);
}

static void read_host(char *out, size_t cap) {
    char stored[HOST_SIZE + 1];
    if (state_read(files.address, stored, sizeof stored) == 0) {
        stored[strcspn(stored, "\n")] = '\0';
        size_t len = strlen(stored);
        if (valid_host(stored) && len < cap) {
            memcpy(out, stored, len + 1);
            return;
        }
    }
    if (gethostname(out, cap) != 0) {
        snprintf(out, cap, "this-server");
    }
    out[cap - 1] = '\0';
}

static int set_address(const char *name) {
    if (name != NULL) {
        if (!valid_host(name)) {
            fputs("give the public name or IPv4 address of this server, without a port\n", stderr);
            return 1;
        }
        char line[HOST_SIZE + 2];
        snprintf(line, sizeof line, "%s\n", name);
        int result = state_write(files.address, line);
        if (result != 0) {
            log_error("%s: %s", files.address, strerror(-result));
            return 1;
        }
    }
    uint16_t port = 0;
    if (!load_port(&port)) {
        return 1;
    }
    char host[HOST_SIZE];
    read_host(host, sizeof host);
    printf("invites point to %s:%u\n", host, (unsigned)port);
    return 0;
}

static int set_port(const char *text) {
    uint16_t port = 0;
    if (text != NULL) {
        if (!store_parse_port(text, &port)) {
            fprintf(stderr, "give a UDP port from %d to %d\n", STORE_LOWEST_PORT, UINT16_MAX);
            return 1;
        }
        int result = store_write_port(files.port, port);
        if (result != 0) {
            log_error("%s: %s", files.port, strerror(-result));
            return 1;
        }
    }
    if (!load_port(&port)) {
        return 1;
    }
    printf("UDP port %u\n", (unsigned)port);
    if (text != NULL) {
        printf(
            "Restart a running relay and open this port in the firewall. Hosts and clients that\n"
            "are already paired keep the old port until you change it there or pair them again.\n");
    }
    return 0;
}

static int invite(const char *name) {
    if (name[0] != '\0' && !relay_valid_name(name)) {
        fputs("a name has 1 to 32 letters, digits, dots, hyphens or underscores\n", stderr);
        return 1;
    }
    uint16_t port = 0;
    if (!load_port(&port)) {
        return 1;
    }
    struct code code = {.ticket = code_new_ticket()};
    code_new_secret(&code);
    char text[CODE_TEXT_SIZE];
    int result = store_write_invite(files.invite, &code, clock_wall_ms() + RELAY_INVITE_MS, name);
    if (result != 0 || !code_format(&code, text)) {
        log_error("%s: %s", files.invite, strerror(-result));
        return 1;
    }
    char host[HOST_SIZE];
    read_host(host, sizeof host);
    printf("Invite for one new host, valid for 10 minutes. Paste this into the window:\n\n");
    printf("    reco-join://%s:%u/%s\n\n", host, (unsigned)port, text);
    printf("Or in a terminal of the host: reco join %s:%u %s\n", host, (unsigned)port, text);
    code_wipe(&code);
    sodium_memzero(text, sizeof text);
    return 0;
}

static int ask_running_relay(int fd, size_t argc, char *const *argv) {
    char request[REQUEST_SIZE];
    size_t len = 0;
    for (size_t i = 0; i < argc; i++) {
        int written =
            snprintf(request + len, sizeof request - len, "%s%s", i == 0 ? "" : " ", argv[i]);
        if (written < 0 || (size_t)written >= sizeof request - len - 1) {
            fputs("the command is too long\n", stderr);
            return 1;
        }
        len += (size_t)written;
    }
    request[len++] = '\n';
    if (control_send(fd, request, len) != 0) {
        fputs("the running relay does not answer\n", stderr);
        return 1;
    }
    int status = -1;
    char part[4096];
    ssize_t n = 0;
    while ((n = read(fd, part, sizeof part)) > 0) {
        size_t skip = 0;
        if (status < 0) {
            status = part[0] == '0' ? 0 : 1;
            skip = 1;
        }
        fwrite(part + skip, 1, (size_t)n - skip, stdout);
    }
    if (status < 0) {
        fputs("the running relay does not answer\n", stderr);
        return 1;
    }
    return status;
}

static int manage(size_t argc, char *const *argv) {
    for (size_t i = 0; i < argc; i++) {
        if (strpbrk(argv[i], " \n") != NULL) {
            fputs("names have no spaces\n", stderr);
            return 1;
        }
    }
    int fd = control_connect(files.control);
    if (fd >= 0) {
        int result = ask_running_relay(fd, argc, argv);
        close(fd);
        return result;
    }
    static struct relay relay;
    static struct relay_output out[RELAY_ADMIN_MAX_OUTPUTS];
    int result = 1;
    if (load(&relay)) {
        puts("(the relay is not running)");
        size_t count = 0;
        result = relay_admin(&relay, argc, argv, clock_now_ms(), stdout, out, &count);
        save_changes(&relay);
    }
    sodium_memzero(&relay, sizeof relay);
    return result;
}

static void usage(FILE *to) {
    fputs("Usage: reco-relay                          run the relay\n"
          "       reco-relay invite [name]            code for one new host\n"
          "       reco-relay list                     hosts and their clients\n"
          "       reco-relay status                   open connections\n"
          "       reco-relay rename <name|id> <new>   give a host or client a name\n"
          "       reco-relay remove <name|id>         remove a host or client at once\n"
          "       reco-relay address [name]           public name of this server, for invites\n"
          "       reco-relay port [number]            UDP port of the relay, 51820 unless changed\n"
          "Option --state <directory>. With the installed service, use sudo.\n",
          to);
}

int main(int argc, char **argv) {
    char *words[REQUEST_WORDS];
    size_t count = 0;
    const char *dir = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--state") == 0 && i + 1 < argc) {
            dir = argv[++i];
        } else if (strcmp(argv[i], "help") == 0 || strcmp(argv[i], "--help") == 0) {
            usage(stdout);
            return 0;
        } else if (argv[i][0] != '-' && count < REQUEST_WORDS) {
            words[count++] = argv[i];
        } else {
            usage(stderr);
            return 2;
        }
    }
    const char *command = count > 0 ? words[0] : "";
    bool inviting = strcmp(command, "invite") == 0 && count <= 2;
    bool addressing = strcmp(command, "address") == 0 && count <= 2;
    bool porting = strcmp(command, "port") == 0 && count <= 2;
    bool managing = (strcmp(command, "list") == 0 && count == 1) ||
                    (strcmp(command, "status") == 0 && count == 1) ||
                    (strcmp(command, "remove") == 0 && count == 2) ||
                    (strcmp(command, "rename") == 0 && count == 3);
    if (count > 0 && !inviting && !addressing && !porting && !managing) {
        usage(stderr);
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
        return invite(count == 2 ? words[1] : "");
    }
    if (addressing) {
        return set_address(count == 2 ? words[1] : NULL);
    }
    if (porting) {
        return set_port(count == 2 ? words[1] : NULL);
    }
    if (managing) {
        return manage(count, words);
    }
    static struct relay relay;
    int result = 1;
    if (load(&relay)) {
        result = relay_run(&relay) < 0 ? 1 : 0;
    }
    sodium_memzero(&relay, sizeof relay);
    return result;
}
