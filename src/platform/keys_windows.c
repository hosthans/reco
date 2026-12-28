#include "platform/keys.h"

#include <errno.h>
#include <sodium.h>
#include <stdbool.h>
#include <windows.h>

#define TEXT_SIZE (2 * KEYS_SECRET_SIZE + 1)

int keys_create(const char *path, uint8_t *secret_key) {
    HANDLE file =
        CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return GetLastError() == ERROR_FILE_EXISTS ? -EEXIST : -EACCES;
    }
    char text[TEXT_SIZE];
    randombytes_buf(secret_key, KEYS_SECRET_SIZE);
    sodium_bin2hex(text, sizeof text, secret_key, KEYS_SECRET_SIZE);
    text[TEXT_SIZE - 1] = '\n';
    DWORD written = 0;
    bool stored = WriteFile(file, text, sizeof text, &written, NULL) && written == sizeof text &&
                  FlushFileBuffers(file);
    sodium_memzero(text, sizeof text);
    CloseHandle(file);
    if (!stored) {
        DeleteFileA(path);
        sodium_memzero(secret_key, KEYS_SECRET_SIZE);
        return -EIO;
    }
    return 0;
}

int keys_load(const char *path, uint8_t *secret_key) {
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                              FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return GetLastError() == ERROR_FILE_NOT_FOUND ? -ENOENT : -EACCES;
    }
    char text[TEXT_SIZE + 1];
    DWORD n = 0;
    size_t len = 0;
    int result = -EINVAL;
    if (ReadFile(file, text, sizeof text, &n, NULL) && n == TEXT_SIZE &&
        text[TEXT_SIZE - 1] == '\n' &&
        sodium_hex2bin(secret_key, KEYS_SECRET_SIZE, text, TEXT_SIZE - 1, NULL, &len, NULL) == 0 &&
        len == KEYS_SECRET_SIZE) {
        result = 0;
    }
    sodium_memzero(text, sizeof text);
    CloseHandle(file);
    return result;
}
