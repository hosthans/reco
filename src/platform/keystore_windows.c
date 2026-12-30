#include "platform/keystore.h"

#include <errno.h>
#include <sodium.h>
#include <string.h>
#include <windows.h>

#include <wincrypt.h>

#define PREFIX "win:"

static int wrap(const uint8_t *key, char *ref, size_t cap) {
    DATA_BLOB plain = {KEYSTORE_KEY_SIZE, (BYTE *)(uintptr_t)key};
    DATA_BLOB sealed = {0};
    if (!CryptProtectData(&plain, L"reco", NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &sealed)) {
        return -EACCES;
    }
    size_t used = strlen(PREFIX);
    int result = used + 2 * (size_t)sealed.cbData + 1 <= cap ? 0 : -ENAMETOOLONG;
    if (result == 0) {
        memcpy(ref, PREFIX, used);
        sodium_bin2hex(ref + used, cap - used, sealed.pbData, sealed.cbData);
    }
    LocalFree(sealed.pbData);
    return result;
}

static int unwrap(const char *ref, uint8_t *key) {
    uint8_t blob[KEYSTORE_REF_SIZE / 2];
    size_t len = 0;
    const char *hex = ref + strlen(PREFIX);
    if (strncmp(ref, PREFIX, strlen(PREFIX)) != 0 ||
        sodium_hex2bin(blob, sizeof blob, hex, strlen(hex), NULL, &len, NULL) != 0) {
        return -EBADMSG;
    }
    DATA_BLOB sealed = {(DWORD)len, blob};
    DATA_BLOB plain = {0};
    if (!CryptUnprotectData(&sealed, NULL, NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &plain)) {
        return -EACCES;
    }
    int result = plain.cbData == KEYSTORE_KEY_SIZE ? 0 : -EBADMSG;
    if (result == 0) {
        memcpy(key, plain.pbData, KEYSTORE_KEY_SIZE);
    }
    sodium_memzero(plain.pbData, plain.cbData);
    LocalFree(plain.pbData);
    return result;
}

const struct keystore keystore_system = {.wrap = wrap, .unwrap = unwrap};
