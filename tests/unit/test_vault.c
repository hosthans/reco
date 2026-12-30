#include "platform/state.h"
#include "platform/vault.h"

#include "test.h"

#include <errno.h>
#include <sodium.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static uint8_t held[KEYSTORE_KEY_SIZE];
static int wraps;
static bool locked;

static int fake_wrap(const uint8_t *key, char *ref, size_t cap) {
    if (locked) {
        return -EACCES;
    }
    memcpy(held, key, sizeof held);
    wraps++;
    snprintf(ref, cap, "os:test");
    return 0;
}

static int fake_unwrap(const char *ref, uint8_t *key) {
    if (locked || strcmp(ref, "os:test") != 0) {
        return -ENOENT;
    }
    memcpy(key, held, sizeof held);
    return 0;
}

static const struct keystore fake = {.wrap = fake_wrap, .unwrap = fake_unwrap};

static void copy(const char *from, const char *to) {
    char text[4096];
    CHECK(state_read(from, text, sizeof text) == 0);
    CHECK(state_write(to, text) == 0);
}

int main(void) {
    CHECK(sodium_init() >= 0);
    vault_use(&fake);
    char directory[] = "/tmp/reco-vault-XXXXXX";
    CHECK(mkdtemp(directory) != NULL);
    char key[64], peer[64];
    snprintf(key, sizeof key, "%s/key", directory);
    snprintf(peer, sizeof peer, "%s/peer", directory);

    char text[VAULT_PLAIN_SIZE];
    char raw[4096];
    CHECK(vault_read(key, text, sizeof text) == -ENOENT);
    CHECK(vault_migrate(key) == 0);
    CHECK(vault_write(key, "secret identity\n") == 0);
    CHECK(vault_write(peer, "host abc\n") == 0);
    CHECK(wraps == 1);
    CHECK(state_read(key, raw, sizeof raw) == 0 && strncmp(raw, "reco1 os:test ", 14) == 0);
    CHECK(strstr(raw, "secret") == NULL);
    CHECK(vault_read(key, text, sizeof text) == 0 && strcmp(text, "secret identity\n") == 0);
    CHECK(vault_read(peer, text, sizeof text) == 0 && strcmp(text, "host abc\n") == 0);

    locked = true;
    CHECK(vault_read(key, text, sizeof text) == -EACCES);
    CHECK(vault_write(peer, "host def\n") == -EACCES);
    locked = false;

    copy(key, peer);
    CHECK(vault_read(peer, text, sizeof text) == -EBADMSG);

    CHECK(state_read(key, raw, sizeof raw) == 0);
    size_t last = strlen(raw) - 2;
    raw[last] = raw[last] == '0' ? '1' : '0';
    CHECK(state_write(key, raw) == 0);
    CHECK(vault_read(key, text, sizeof text) == -EBADMSG && text[0] == '\0');

    CHECK(state_write(key, "plain\n") == 0);
    CHECK(vault_read(key, text, sizeof text) == -EBADMSG);
    CHECK(vault_migrate(key) == 0);
    CHECK(state_read(key, raw, sizeof raw) == 0 && strstr(raw, "plain") == NULL);
    CHECK(vault_read(key, text, sizeof text) == 0 && strcmp(text, "plain\n") == 0);

    vault_use(NULL);
    unlink(key);
    unlink(peer);
    CHECK(setenv("RECO_PASSWORD", "short", 1) == 0);
    CHECK(vault_write(key, "secret\n") == -EACCES);
    CHECK(setenv("RECO_PASSWORD", "a long password", 1) == 0);
    CHECK(vault_write(key, "secret\n") == 0);
    CHECK(state_read(key, raw, sizeof raw) == 0 && strncmp(raw, "reco1 pw:", 9) == 0);
    vault_forget();
    CHECK(vault_read(key, text, sizeof text) == 0 && strcmp(text, "secret\n") == 0);
    vault_forget();
    CHECK(setenv("RECO_PASSWORD", "another password", 1) == 0);
    CHECK(vault_read(key, text, sizeof text) == -EBADMSG);

    unlink(key);
    rmdir(directory);
    return TEST_RESULT();
}
