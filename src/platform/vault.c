#include "platform/vault.h"

#include "platform/log.h"
#include "platform/state.h"

#include <errno.h>
#include <sodium.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

#define MAGIC "reco1 "
#define PASSWORD_PREFIX "pw:"
#define PASSWORD_MINIMUM 8
#define PASSWORD_SIZE 256
#define KEY_FILE "key"
#define NONCE_SIZE crypto_aead_xchacha20poly1305_ietf_NPUBBYTES
#define TAG_SIZE crypto_aead_xchacha20poly1305_ietf_ABYTES
#define SEALED_SIZE (NONCE_SIZE + VAULT_PLAIN_SIZE + TAG_SIZE)
#define FILE_SIZE (sizeof MAGIC + KEYSTORE_REF_SIZE + 2 * SEALED_SIZE + 4)

static const struct keystore *store = &keystore_system;
static char password[PASSWORD_SIZE];

void vault_use(const struct keystore *keystore) {
    store = keystore;
}

void vault_forget(void) {
    sodium_memzero(password, sizeof password);
}

static const char *file_name(const char *path) {
    const char *name = path;
    for (const char *c = path; *c != '\0'; c++) {
        if (*c == '/' || *c == '\\') {
            name = c + 1;
        }
    }
    return name;
}

#ifndef _WIN32
static const char *prompt(const char *text) {
    int terminal = open("/dev/tty", O_RDWR | O_CLOEXEC);
    if (terminal < 0) {
        return NULL;
    }
    close(terminal);
    return getpass(text);
}
#endif

static int ask_password(bool fresh) {
    if (password[0] != '\0') {
        return 0;
    }
    const char *given = getenv("RECO_PASSWORD");
#ifndef _WIN32
    if (given == NULL) {
        given = prompt(fresh ? "New password for the keys of reco: "
                             : "Password for the keys of reco: ");
    }
#endif
    if (given != NULL && given[0] == '\0') {
        given = NULL;
    }
    if (given == NULL || strlen(given) >= sizeof password ||
        (fresh && strlen(given) < PASSWORD_MINIMUM)) {
        log_event("password", fresh ? "new" : "needed");
        log_error(
            "no keyring: run reco in a terminal and give a password of at least %d characters",
            PASSWORD_MINIMUM);
        return -EACCES;
    }
    snprintf(password, sizeof password, "%s", given);
#ifndef _WIN32
    if (fresh && getenv("RECO_PASSWORD") == NULL) {
        const char *again = prompt("The same password again: ");
        if (again == NULL || strcmp(again, password) != 0) {
            vault_forget();
            return -EACCES;
        }
    }
#endif
    return 0;
}

static int derive(const char *ref, uint8_t *key, bool fresh) {
    uint8_t salt[crypto_pwhash_SALTBYTES];
    size_t len = 0;
    const char *hex = ref + strlen(PASSWORD_PREFIX);
    if (sodium_hex2bin(salt, sizeof salt, hex, strlen(hex), NULL, &len, NULL) != 0 ||
        len != sizeof salt) {
        return -EBADMSG;
    }
    int result = ask_password(fresh);
    if (result == 0 &&
        crypto_pwhash(key, KEYSTORE_KEY_SIZE, password, strlen(password), salt,
                      crypto_pwhash_OPSLIMIT_INTERACTIVE, crypto_pwhash_MEMLIMIT_INTERACTIVE,
                      crypto_pwhash_ALG_ARGON2ID13) != 0) {
        result = -ENOMEM;
    }
    return result;
}

static int open_ref(const char *ref, uint8_t *key) {
    if (strncmp(ref, PASSWORD_PREFIX, strlen(PASSWORD_PREFIX)) == 0) {
        return derive(ref, key, false);
    }
    int result = store != NULL ? store->unwrap(ref, key) : -EACCES;
    return result == -ENOENT ? -EACCES : result;
}

static int new_ref(uint8_t *key, char *ref, size_t cap) {
    randombytes_buf(key, KEYSTORE_KEY_SIZE);
    if (store != NULL && store->wrap(key, ref, cap) == 0) {
        return 0;
    }
#ifdef _WIN32
    return -EACCES;
#else
    uint8_t salt[crypto_pwhash_SALTBYTES];
    char hex[2 * sizeof salt + 1];
    randombytes_buf(salt, sizeof salt);
    sodium_bin2hex(hex, sizeof hex, salt, sizeof salt);
    snprintf(ref, cap, PASSWORD_PREFIX "%s", hex);
    return derive(ref, key, true);
#endif
}

static bool split(char *text, char **ref, char **data) {
    if (strncmp(text, MAGIC, strlen(MAGIC)) != 0) {
        return false;
    }
    *ref = text + strlen(MAGIC);
    char *space = strchr(*ref, ' ');
    if (space == NULL || (size_t)(space - *ref) >= KEYSTORE_REF_SIZE) {
        return false;
    }
    *space = '\0';
    *data = space + 1;
    (*data)[strcspn(*data, "\r\n")] = '\0';
    return true;
}

int vault_read(const char *path, char *out, size_t cap) {
    char text[FILE_SIZE];
    uint8_t sealed[SEALED_SIZE];
    uint8_t key[KEYSTORE_KEY_SIZE];
    char *ref = NULL;
    char *data = NULL;
    size_t len = 0;
    out[0] = '\0';
    int result = state_read(path, text, sizeof text);
    if (result != 0) {
        return result;
    }
    if (!split(text, &ref, &data) ||
        sodium_hex2bin(sealed, sizeof sealed, data, strlen(data), NULL, &len, NULL) != 0 ||
        len < NONCE_SIZE + TAG_SIZE || len - NONCE_SIZE - TAG_SIZE >= cap) {
        return -EBADMSG;
    }
    result = open_ref(ref, key);
    const char *name = file_name(path);
    unsigned long long plain = 0;
    if (result == 0 &&
        crypto_aead_xchacha20poly1305_ietf_decrypt(
            (unsigned char *)out, &plain, NULL, sealed + NONCE_SIZE, len - NONCE_SIZE,
            (const unsigned char *)name, strlen(name), sealed, key) != 0) {
        if (strncmp(ref, PASSWORD_PREFIX, strlen(PASSWORD_PREFIX)) == 0) {
            log_event("password", "needed");
        }
        vault_forget();
        result = -EBADMSG;
    }
    out[result == 0 ? (size_t)plain : 0] = '\0';
    sodium_memzero(key, sizeof key);
    return result;
}

static int directory_key(const char *path, uint8_t *key, char *ref) {
    char sibling[STATE_PATH_SIZE];
    char text[FILE_SIZE];
    char *found = NULL;
    char *data = NULL;
    const char *name = file_name(path);
    int len = snprintf(sibling, sizeof sibling, "%.*s" KEY_FILE, (int)(name - path), path);
    if (len > 0 && (size_t)len < sizeof sibling && state_read(sibling, text, sizeof text) == 0 &&
        split(text, &found, &data)) {
        memcpy(ref, found, strlen(found) + 1);
        return open_ref(ref, key);
    }
    return new_ref(key, ref, KEYSTORE_REF_SIZE);
}

int vault_write(const char *path, const char *content) {
    size_t size = strlen(content);
    if (size >= VAULT_PLAIN_SIZE) {
        return -EINVAL;
    }
    uint8_t key[KEYSTORE_KEY_SIZE];
    uint8_t sealed[SEALED_SIZE];
    char ref[KEYSTORE_REF_SIZE];
    char hex[2 * SEALED_SIZE + 1];
    char text[FILE_SIZE];
    int result = directory_key(path, key, ref);
    if (result == 0) {
        const char *name = file_name(path);
        unsigned long long len = 0;
        randombytes_buf(sealed, NONCE_SIZE);
        crypto_aead_xchacha20poly1305_ietf_encrypt(
            sealed + NONCE_SIZE, &len, (const unsigned char *)content, size,
            (const unsigned char *)name, strlen(name), NULL, sealed, key);
        sodium_bin2hex(hex, sizeof hex, sealed, NONCE_SIZE + (size_t)len);
        snprintf(text, sizeof text, MAGIC "%s %s\n", ref, hex);
        result = state_write(path, text);
    }
    sodium_memzero(key, sizeof key);
    return result;
}

int vault_migrate(const char *path) {
    char text[FILE_SIZE];
    int result = state_read(path, text, sizeof text);
    if (result == -ENOENT) {
        return 0;
    }
    if (result == 0 && strncmp(text, MAGIC, strlen(MAGIC)) != 0) {
        result = vault_write(path, text);
    }
    sodium_memzero(text, sizeof text);
    return result;
}
