#include "platform/log.h"
#include "relay/internal.h"

#include <arpa/inet.h>
#include <inttypes.h>
#include <sodium.h>
#include <string.h>

#define ID_SIZE 17
#define ID_MIN_PREFIX 4
#define NAME_CHARACTERS "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-"

bool relay_valid_name(const char *name) {
    size_t len = strlen(name);
    return len > 0 && len < RELAY_NAME_SIZE && name[0] != '-' &&
           strspn(name, NAME_CHARACTERS) == len;
}

static void member_id(const struct relay_member *member, char *out) {
    sodium_bin2hex(out, ID_SIZE, member->public_key, ID_SIZE / 2);
}

static const char *label(const struct relay_member *member) {
    return member == NULL ? "?" : member->name[0] != '\0' ? member->name : "-";
}

static struct relay_member *select_member(struct relay *relay, const char *wanted, FILE *text) {
    struct relay_member *found = NULL;
    size_t matches = 0;
    size_t len = strlen(wanted);
    for (size_t i = 0; i < RELAY_MAX_MEMBERS; i++) {
        struct relay_member *member = &relay->members[i];
        if (!member->used) {
            continue;
        }
        if (strcmp(member->name, wanted) == 0) {
            return member;
        }
        char id[ID_SIZE];
        member_id(member, id);
        if (len >= ID_MIN_PREFIX && strncmp(id, wanted, len) == 0) {
            found = member;
            matches++;
        }
    }
    if (matches != 1) {
        fprintf(text, "%s \"%s\", see: reco-relay list\n",
                matches == 0 ? "no host or client" : "more than one id starts with", wanted);
        return NULL;
    }
    return found;
}

static void print_member(struct relay *relay, const struct relay_member *member, const char *indent,
                         FILE *text) {
    char id[ID_SIZE];
    member_id(member, id);
    const struct relay_endpoint *endpoint = relay_find(relay, member->public_key);
    bool online = endpoint != NULL && endpoint->reachable;
    char address[LOG_ADDRESS_SIZE] = "";
    if (online) {
        log_address(&endpoint->address, address);
    }
    fprintf(text, "%s%-6s  %-20s  %s  %-7s  %s\n", indent, member->host ? "host" : "client",
            label(member), id, online ? "online" : "offline", address);
}

static void list(struct relay *relay, FILE *text) {
    size_t shown = 0;
    for (size_t i = 0; i < RELAY_MAX_MEMBERS; i++) {
        const struct relay_member *host = &relay->members[i];
        if (!host->used || !host->host) {
            continue;
        }
        shown++;
        print_member(relay, host, "", text);
        for (size_t k = 0; k < RELAY_MAX_PAIRS; k++) {
            const struct relay_pair *pair = &relay->pairs[k];
            if (!pair->used || memcmp(pair->host, host->public_key, RELAY_KEY_SIZE) != 0) {
                continue;
            }
            const struct relay_member *client = relay_find_member(relay, pair->client);
            if (client != NULL) {
                print_member(relay, client, "  ", text);
            }
        }
    }
    if (shown == 0) {
        fputs("no hosts yet, add one with: reco-relay invite\n", text);
    }
}

static void status(struct relay *relay, uint64_t now, FILE *text) {
    size_t shown = 0;
    for (size_t i = 0; i < RELAY_MAX_CHANNELS; i++) {
        const struct relay_channel *channel = &relay->channels[i];
        if (!channel->used) {
            continue;
        }
        if (shown++ == 0) {
            fprintf(text, "%-20s  %-20s  %-10s  %s\n", "HOST", "CLIENT", "SINCE", "TRANSFERRED");
        }
        uint64_t seconds = (now - channel->opened_at) / 1000;
        char since[32];
        snprintf(since, sizeof since, "%" PRIu64 "h %02" PRIu64 "m", seconds / 3600,
                 seconds / 60 % 60);
        fprintf(text, "%-20s  %-20s  %-10s  %.1f MB\n",
                label(relay_find_member(relay, channel->host->public_key)),
                label(relay_find_member(relay, channel->client->public_key)), since,
                (double)channel->bytes / 1e6);
    }
    if (shown == 0) {
        fputs("no open connections\n", text);
    }
}

static void tell_closed(struct relay *relay, const uint8_t *to, const uint8_t *gone,
                        uint32_t channel, struct relay_output *out, size_t *count) {
    struct relay_endpoint *endpoint = relay_find(relay, to);
    struct control_message closed = {
        .kind = CONTROL_CLOSED, .reason = CONTROL_REASON_PAIR_NOT_ALLOWED, .channel = channel};
    memcpy(closed.public_key, gone, RELAY_KEY_SIZE);
    if (endpoint != NULL && *count < RELAY_ADMIN_MAX_OUTPUTS &&
        relay_write_control(&out[*count], endpoint, &closed)) {
        (*count)++;
    }
}

static void drop_member(struct relay *relay, struct relay_member *member) {
    struct relay_endpoint *endpoint = relay_find(relay, member->public_key);
    if (endpoint != NULL) {
        session_wipe(&endpoint->current);
        session_wipe(&endpoint->next);
        endpoint->used = false;
    }
    for (size_t i = 0; i < RELAY_MAX_OFFERS; i++) {
        if (memcmp(relay->offers[i].host, member->public_key, RELAY_KEY_SIZE) == 0) {
            relay->offers[i].used = false;
        }
    }
    member->used = false;
}

static bool has_pair(const struct relay *relay, const uint8_t *client) {
    for (size_t i = 0; i < RELAY_MAX_PAIRS; i++) {
        if (relay->pairs[i].used && memcmp(relay->pairs[i].client, client, RELAY_KEY_SIZE) == 0) {
            return true;
        }
    }
    return false;
}

static void remove_member(struct relay *relay, struct relay_member *member,
                          struct relay_output *out, size_t *count) {
    uint8_t key[RELAY_KEY_SIZE];
    memcpy(key, member->public_key, sizeof key);
    for (size_t i = 0; i < RELAY_MAX_CHANNELS; i++) {
        struct relay_channel *channel = &relay->channels[i];
        if (!channel->used) {
            continue;
        }
        bool is_host = memcmp(channel->host->public_key, key, RELAY_KEY_SIZE) == 0;
        bool is_client = memcmp(channel->client->public_key, key, RELAY_KEY_SIZE) == 0;
        if (is_host || is_client) {
            const struct relay_endpoint *other = is_host ? channel->client : channel->host;
            tell_closed(relay, other->public_key, key, channel->id, out, count);
            tell_closed(relay, key, other->public_key, channel->id, out, count);
            channel->used = false;
        }
    }
    for (size_t i = 0; i < RELAY_MAX_PAIRS; i++) {
        struct relay_pair *pair = &relay->pairs[i];
        if (!pair->used || (memcmp(pair->client, key, RELAY_KEY_SIZE) != 0 &&
                            memcmp(pair->host, key, RELAY_KEY_SIZE) != 0)) {
            continue;
        }
        pair->used = false;
        struct relay_member *client = relay_find_member(relay, pair->client);
        if (client != NULL && client != member && !client->host && !has_pair(relay, pair->client)) {
            drop_member(relay, client);
        }
    }
    drop_member(relay, member);
    relay->changed = true;
}

int relay_admin(struct relay *relay, size_t argc, char *const *argv, uint64_t now, FILE *text,
                struct relay_output *out, size_t *count) {
    *count = 0;
    if (argc == 1 && strcmp(argv[0], "list") == 0) {
        list(relay, text);
        return 0;
    }
    if (argc == 1 && strcmp(argv[0], "status") == 0) {
        status(relay, now, text);
        return 0;
    }
    if (argc == 2 && strcmp(argv[0], "remove") == 0) {
        struct relay_member *member = select_member(relay, argv[1], text);
        if (member == NULL) {
            return 1;
        }
        fprintf(text, "removed %s %s\n", member->host ? "host" : "client", argv[1]);
        log_info("removed %s by command", member->host ? "a host" : "a client");
        remove_member(relay, member, out, count);
        return 0;
    }
    if (argc == 3 && strcmp(argv[0], "rename") == 0) {
        struct relay_member *member = select_member(relay, argv[1], text);
        if (member == NULL) {
            return 1;
        }
        if (!relay_valid_name(argv[2])) {
            fputs("a name has 1 to 32 letters, digits, dots, hyphens or underscores\n", text);
            return 1;
        }
        for (size_t i = 0; i < RELAY_MAX_MEMBERS; i++) {
            if (&relay->members[i] != member && relay->members[i].used &&
                strcmp(relay->members[i].name, argv[2]) == 0) {
                fprintf(text, "the name \"%s\" is already used\n", argv[2]);
                return 1;
            }
        }
        snprintf(member->name, sizeof member->name, "%s", argv[2]);
        relay->changed = true;
        fprintf(text, "renamed to %s\n", argv[2]);
        return 0;
    }
    fputs("unknown command, see: reco-relay help\n", text);
    return 1;
}
