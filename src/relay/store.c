#include "relay/store.h"

#include "platform/state.h"
#include "relay/internal.h"

#include <errno.h>
#include <sodium.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define LINE_SIZE 256
#define HEX_SIZE (2 * RELAY_KEY_SIZE)
#define LIST_SIZE                                                                                  \
    (RELAY_MAX_MEMBERS * (HEX_SIZE + RELAY_NAME_SIZE + 8) + 2 * RELAY_MAX_PAIRS * (HEX_SIZE + 8) + \
     1)
#define INVITE_SIZE 128

static bool parse_key(const char *text, uint8_t *key) {
    size_t len = 0;
    return text != NULL && strlen(text) == HEX_SIZE &&
           sodium_hex2bin(key, RELAY_KEY_SIZE, text, HEX_SIZE, NULL, &len, NULL) == 0 &&
           len == RELAY_KEY_SIZE;
}

static bool load_line(struct relay *relay, char *line) {
    char *rest = NULL;
    const char *word = strtok_r(line, " \t\n", &rest);
    if (word == NULL || word[0] == '#') {
        return true;
    }
    uint8_t first[RELAY_KEY_SIZE];
    uint8_t second[RELAY_KEY_SIZE];
    bool ok = false;
    bool host = strcmp(word, "host") == 0;
    if (host || strcmp(word, "client") == 0) {
        ok = parse_key(strtok_r(NULL, " \t\n", &rest), first) &&
             relay_add_member(relay, first, host);
        const char *name = strtok_r(NULL, " \t\n", &rest);
        if (ok && name != NULL) {
            struct relay_member *member = relay_find_member(relay, first);
            ok = member != NULL && relay_valid_name(name);
            if (ok) {
                snprintf(member->name, sizeof member->name, "%s", name);
            }
        }
    } else if (strcmp(word, "pair") == 0) {
        ok = parse_key(strtok_r(NULL, " \t\n", &rest), first) &&
             parse_key(strtok_r(NULL, " \t\n", &rest), second) &&
             relay_allow_pair(relay, first, second);
    }
    return ok && strtok_r(NULL, " \t\n", &rest) == NULL;
}

int store_load(struct relay *relay, const char *path) {
    FILE *file = fopen(path, "re");
    if (file == NULL) {
        return -errno;
    }
    struct stat info;
    int result = 0;
    if (fstat(fileno(file), &info) < 0 || !S_ISREG(info.st_mode)) {
        result = -EINVAL;
    } else if ((info.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
        result = -EPERM;
    }
    char line[LINE_SIZE];
    while (result == 0 && fgets(line, sizeof line, file) != NULL) {
        if ((strchr(line, '\n') == NULL && !feof(file)) || !load_line(relay, line)) {
            result = -EINVAL;
        }
    }
    fclose(file);
    return result;
}

static void append_key(char *text, size_t *len, const char *word, const uint8_t *key) {
    char hex[HEX_SIZE + 1];
    sodium_bin2hex(hex, sizeof hex, key, RELAY_KEY_SIZE);
    int written = snprintf(text + *len, LIST_SIZE - *len, "%s%s", word, hex);
    if (written > 0) {
        *len += (size_t)written;
    }
}

int store_save(const struct relay *relay, const char *path) {
    static char text[LIST_SIZE];
    size_t len = 0;
    text[0] = '\0';
    for (size_t i = 0; i < RELAY_MAX_MEMBERS; i++) {
        const struct relay_member *member = &relay->members[i];
        if (member->used) {
            append_key(text, &len, member->host ? "host " : "client ", member->public_key);
            int written = snprintf(text + len, LIST_SIZE - len, "%s%s\n",
                                   member->name[0] != '\0' ? " " : "", member->name);
            if (written > 0) {
                len += (size_t)written;
            }
        }
    }
    for (size_t i = 0; i < RELAY_MAX_PAIRS; i++) {
        const struct relay_pair *pair = &relay->pairs[i];
        if (pair->used) {
            append_key(text, &len, "pair ", pair->client);
            append_key(text, &len, " ", pair->host);
            text[len++] = '\n';
            text[len] = '\0';
        }
    }
    return state_write(path, text);
}

int store_write_invite(const char *path, const struct code *code, uint64_t until_wall_ms,
                       const char *name) {
    char text[CODE_TEXT_SIZE];
    char content[INVITE_SIZE];
    if (!code_format(code, text)) {
        return -EINVAL;
    }
    snprintf(content, sizeof content, "%s %llu %s\n", text, (unsigned long long)until_wall_ms,
             name);
    int result = state_write(path, content);
    sodium_memzero(content, sizeof content);
    sodium_memzero(text, sizeof text);
    return result;
}

int store_read_invite(const char *path, struct code *code, uint64_t *until_wall_ms, char *name) {
    char content[INVITE_SIZE];
    int result = state_read(path, content, sizeof content);
    if (result != 0) {
        return result;
    }
    char *space = strchr(content, ' ');
    result = -EINVAL;
    if (space != NULL) {
        *space = '\0';
        char *end = NULL;
        unsigned long long until = strtoull(space + 1, &end, 10);
        if (end != space + 1 && (*end == ' ' || *end == '\n') && code_parse(content, code)) {
            const char *given = *end == ' ' ? end + 1 : end;
            size_t len = strcspn(given, "\n");
            snprintf(name, RELAY_NAME_SIZE, "%.*s", (int)(len < RELAY_NAME_SIZE ? len : 0), given);
            if (name[0] != '\0' && !relay_valid_name(name)) {
                name[0] = '\0';
            }
            *until_wall_ms = until;
            result = 0;
        }
    }
    sodium_memzero(content, sizeof content);
    return result;
}

bool store_parse_port(const char *text, uint16_t *port) {
    size_t len = strspn(text, "0123456789");
    if (len == 0 || len > 5 || text[len] != '\0') {
        return false;
    }
    unsigned long value = strtoul(text, NULL, 10);
    if (value < STORE_LOWEST_PORT || value > UINT16_MAX) {
        return false;
    }
    *port = (uint16_t)value;
    return true;
}

int store_write_port(const char *path, uint16_t port) {
    char text[8];
    snprintf(text, sizeof text, "%u\n", (unsigned)port);
    return state_write(path, text);
}

int store_read_port(const char *path, uint16_t *port) {
    char text[16];
    int result = state_read(path, text, sizeof text);
    if (result == -ENOENT) {
        *port = STORE_DEFAULT_PORT;
        return 0;
    }
    if (result != 0) {
        return result;
    }
    text[strcspn(text, "\n")] = '\0';
    return store_parse_port(text, port) ? 0 : -EINVAL;
}
