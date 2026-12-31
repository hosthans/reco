#include "platform/service_request.h"

#include <getopt.h>
#include <sodium.h>
#include <stdio.h>
#include <string.h>

#define DEBUG_WORD "--debug-log"
#define MAX_ARGUMENTS 48
#define PATH_SIZE 1024
#define STATE_ID_SIZE 16

static const struct option options[] = {
    {"address", required_argument, NULL, 'a'},
    {"state", required_argument, NULL, 's'},
    {"listen", required_argument, NULL, 'l'},
    {"tun", required_argument, NULL, 't'},
    {"mtu", required_argument, NULL, 'm'},
    {"peer-address", required_argument, NULL, 'p'},
    {"route", required_argument, NULL, 'r'},
    {"events", no_argument, NULL, 'e'},
    {"test", no_argument, NULL, 'x'},
    {"help", no_argument, NULL, 'h'},
    {NULL, 0, NULL, 0},
};

static const char *const commands[] = {"join",     "host",     "connect",       "unpair", "status",
                                       "networks", "password", "authenticator", "label"};

static bool is_command(const char *word) {
    for (size_t i = 0; i < sizeof commands / sizeof *commands; i++) {
        if (strcmp(word, commands[i]) == 0) {
            return true;
        }
    }
    return false;
}

static bool put(char *out, size_t cap, size_t *len, const char *word) {
    size_t size = strlen(word) + 1;
    if (size > cap - *len) {
        return false;
    }
    memcpy(out + *len, word, size);
    *len += size;
    return true;
}

static void restart_options(void) {
#ifdef __APPLE__
    optreset = 1;
    optind = 1;
#else
    optind = 0;
#endif
}

enum request_result request_pack(int argc, char **argv, bool debug, request_path_resolver resolve,
                                 char *out, size_t cap, size_t *len) {
    *len = 0;
    bool fits = !debug || put(out, cap, len, DEBUG_WORD);
    bool local = false;
    int option = 0;
    int index = 0;
    restart_options();
    opterr = 0;
    while (!local && (option = getopt_long(argc, argv, "", options, &index)) != -1) {
        if (option == '?' || option == 'h') {
            local = true;
            continue;
        }
        char name[32];
        snprintf(name, sizeof name, "--%s", options[index].name);
        const char *value = options[index].has_arg == no_argument ? NULL : optarg;
        char resolved[PATH_SIZE];
        if (option == 's' && *value != '\0') {
            if (!resolve(value, resolved, sizeof resolved)) {
                local = true;
                continue;
            }
            value = resolved;
        }
        fits = fits && put(out, cap, len, name) && (value == NULL || put(out, cap, len, value));
    }
    opterr = 1;
    if (local || optind >= argc || !is_command(argv[optind])) {
        return REQUEST_LOCAL;
    }
    for (int i = optind; i < argc; i++) {
        fits = fits && put(out, cap, len, argv[i]);
    }
    return fits ? REQUEST_SERVICE : REQUEST_TOO_LONG;
}

static bool append(char *line, size_t cap, const char *argument) {
    size_t used = strlen(line);
    int n = snprintf(line + used, cap - used, " \"%s\"", argument);
    return n > 0 && (size_t)n < cap - used;
}

static bool safe(const char *word) {
    return strpbrk(word, "\"\\ \t\r\n") == NULL;
}

static bool state_id(const char *path, char *out, size_t cap) {
    unsigned char hash[STATE_ID_SIZE];
    if (cap < 2 * sizeof hash + 1 ||
        crypto_generichash(hash, sizeof hash, (const unsigned char *)path, strlen(path), NULL, 0) !=
            0) {
        return false;
    }
    sodium_bin2hex(out, cap, hash, sizeof hash);
    return true;
}

bool request_worker_arguments(const char *request, size_t len, const char *user_dir, char *out,
                              size_t cap) {
    if (len == 0 || cap == 0 || request[len - 1] != '\0') {
        return false;
    }
    out[0] = '\0';
    char state[2 * STATE_ID_SIZE + 1] = "default";
    bool has_command = false;
    int count = 0;
    for (const char *word = request; word < request + len; word += strlen(word) + 1) {
        if (++count > MAX_ARGUMENTS) {
            return false;
        }
        const char *next = word + strlen(word) + 1;
        bool has_next = next < request + len;
        if (count == 1 && strcmp(word, DEBUG_WORD) == 0) {
            if (!append(out, cap, word)) {
                return false;
            }
            continue;
        }
        if (strncmp(word, "--", 2) != 0) {
            if (word[0] == '-' || !safe(word) || (!has_command && !is_command(word)) ||
                !append(out, cap, word)) {
                return false;
            }
            has_command = true;
            continue;
        }
        const struct option *option = options;
        while (option->name != NULL && strcmp(word + 2, option->name) != 0) {
            option++;
        }
        if (option->name == NULL || option->val == 'h') {
            return false;
        }
        if (option->has_arg == no_argument) {
            if (!append(out, cap, word)) {
                return false;
            }
            continue;
        }
        if (!has_next) {
            return false;
        }
        if (option->val == 's') {
            if (*next == '\0' || !state_id(next, state, sizeof state)) {
                return false;
            }
        } else if (!safe(next) || (option->val == 't' && strncmp(next, "reco", 4) != 0) ||
                   !append(out, cap, word) || !append(out, cap, next)) {
            return false;
        }
        word = next;
    }
    char path[PATH_SIZE];
    int n = snprintf(path, sizeof path, "%s\\%s", user_dir, state);
    return has_command && n > 0 && (size_t)n < sizeof path && append(out, cap, "--state") &&
           append(out, cap, path);
}
