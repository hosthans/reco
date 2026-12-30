#include "platform/keystore.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <sodium.h>
#include <spawn.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define ID_SIZE 16
#define TEXT_SIZE (2 * KEYSTORE_KEY_SIZE + 1)
#define COMMAND_SIZE 256
#define PREFIX "os:"

extern char **environ;

static int run(char *const *arguments, const char *input, char *out, size_t cap) {
    int in[2];
    int back[2];
    if (pipe(in) < 0) {
        return -errno;
    }
    if (pipe(back) < 0) {
        int error = -errno;
        close(in[0]);
        close(in[1]);
        return error;
    }
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, in[0], STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&actions, back[1], STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addclose(&actions, in[1]);
    posix_spawn_file_actions_addclose(&actions, back[0]);
    pid_t child = 0;
    int error = posix_spawn(&child, arguments[0], &actions, NULL, arguments, environ);
    posix_spawn_file_actions_destroy(&actions);
    close(in[0]);
    close(back[1]);

    if (error == 0) {
        void (*before)(int) = signal(SIGPIPE, SIG_IGN);
        size_t size = strlen(input);
        if (size > 0 && write(in[1], input, size) != (ssize_t)size) {
            error = EIO;
        }
        signal(SIGPIPE, before);
    }
    close(in[1]);

    size_t len = 0;
    ssize_t n = 1;
    while (error == 0 && len < cap - 1 && n != 0) {
        n = read(back[0], out + len, cap - 1 - len);
        if (n < 0 && errno != EINTR) {
            error = errno;
        } else if (n > 0) {
            len += (size_t)n;
        }
    }
    out[len] = '\0';
    close(back[0]);
    if (child > 0) {
        int status = 0;
        pid_t done = 0;
        do {
            done = waitpid(child, &status, 0);
        } while (done < 0 && errno == EINTR);
        if (done < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
            error = error != 0 ? error : EACCES;
        }
    }
    return -error;
}

static int look_up(const char *id, uint8_t *key) {
    char account[2 * ID_SIZE + 1];
    snprintf(account, sizeof account, "%s", id);
#ifdef __APPLE__
    char *arguments[] = {
        "/usr/bin/security", "find-generic-password", "-s", "reco", "-a", account, "-w", NULL};
#else
    char *arguments[] = {
        "/usr/bin/secret-tool", "lookup", "service", "reco", "account", account, NULL};
#endif
    char text[TEXT_SIZE + 1];
    int result = run(arguments, "", text, sizeof text);
    size_t len = 0;
    if (result == 0 &&
        (sodium_hex2bin(key, KEYSTORE_KEY_SIZE, text, strcspn(text, "\n"), NULL, &len, NULL) != 0 ||
         len != KEYSTORE_KEY_SIZE)) {
        result = -EACCES;
    }
    sodium_memzero(text, sizeof text);
    return result;
}

static int put(const char *id, const char *secret) {
    char out[COMMAND_SIZE];
#ifdef __APPLE__
    char *arguments[] = {"/usr/bin/security", "-i", NULL};
    char input[COMMAND_SIZE];
    snprintf(input, sizeof input, "add-generic-password -U -s reco -a %s -w %s\n", id, secret);
    int result = run(arguments, input, out, sizeof out);
    sodium_memzero(input, sizeof input);
#else
    char account[2 * ID_SIZE + 1];
    snprintf(account, sizeof account, "%s", id);
    char *arguments[] = {"/usr/bin/secret-tool",
                         "store",
                         "--label=reco",
                         "service",
                         "reco",
                         "account",
                         account,
                         NULL};
    int result = run(arguments, secret, out, sizeof out);
#endif
    return result;
}

static int wrap(const uint8_t *key, char *ref, size_t cap) {
    uint8_t bytes[ID_SIZE];
    char id[2 * ID_SIZE + 1];
    char secret[TEXT_SIZE];
    uint8_t back[KEYSTORE_KEY_SIZE];
    randombytes_buf(bytes, sizeof bytes);
    sodium_bin2hex(id, sizeof id, bytes, sizeof bytes);
    sodium_bin2hex(secret, sizeof secret, key, KEYSTORE_KEY_SIZE);
    int result = put(id, secret);
    if (result == 0) {
        result = look_up(id, back);
    }
    if (result == 0 && sodium_memcmp(back, key, KEYSTORE_KEY_SIZE) != 0) {
        result = -EACCES;
    }
    if (result == 0) {
        int n = snprintf(ref, cap, PREFIX "%s", id);
        result = n > 0 && (size_t)n < cap ? 0 : -ENAMETOOLONG;
    }
    sodium_memzero(secret, sizeof secret);
    sodium_memzero(back, sizeof back);
    return result;
}

static int unwrap(const char *ref, uint8_t *key) {
    if (strncmp(ref, PREFIX, strlen(PREFIX)) != 0) {
        return -EBADMSG;
    }
    const char *id = ref + strlen(PREFIX);
    if (strlen(id) != (size_t)2 * ID_SIZE || strspn(id, "0123456789abcdef") != strlen(id)) {
        return -EBADMSG;
    }
    return look_up(id, key);
}

const struct keystore keystore_system = {.wrap = wrap, .unwrap = unwrap};
