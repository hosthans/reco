#include "platform/keys.h"

#include <errno.h>
#include <fcntl.h>
#include <sodium.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TEXT_SIZE (2 * KEYS_SECRET_SIZE + 1)

int keys_create(const char *path, uint8_t *secret_key) {
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        return -errno;
    }

    char text[TEXT_SIZE];
    randombytes_buf(secret_key, KEYS_SECRET_SIZE);
    sodium_bin2hex(text, sizeof text, secret_key, KEYS_SECRET_SIZE);
    text[TEXT_SIZE - 1] = '\n';

    int result = 0;
    errno = 0;
    if (write(fd, text, sizeof text) != (ssize_t)sizeof text || fsync(fd) < 0) {
        result = errno != 0 ? -errno : -EIO;
    }
    sodium_memzero(text, sizeof text);
    if (close(fd) < 0 && result == 0) {
        result = -errno;
    }
    if (result != 0) {
        unlink(path);
        sodium_memzero(secret_key, KEYS_SECRET_SIZE);
    }
    return result;
}

static int read_key(int fd, uint8_t *secret_key) {
    struct stat info;
    if (fstat(fd, &info) < 0) {
        return -errno;
    }
    if (!S_ISREG(info.st_mode)) {
        return -EINVAL;
    }
    if ((info.st_mode & (S_IRWXG | S_IRWXO)) != 0) {
        return -EPERM;
    }

    char text[TEXT_SIZE + 1];
    ssize_t n = read(fd, text, sizeof text);
    size_t len = 0;
    int result = -EINVAL;
    if (n == TEXT_SIZE && text[TEXT_SIZE - 1] == '\n' &&
        sodium_hex2bin(secret_key, KEYS_SECRET_SIZE, text, TEXT_SIZE - 1, NULL, &len, NULL) == 0 &&
        len == KEYS_SECRET_SIZE) {
        result = 0;
    }
    sodium_memzero(text, sizeof text);
    return result;
}

int keys_load(const char *path, uint8_t *secret_key) {
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) {
        return -errno;
    }
    int result = read_key(fd, secret_key);
    close(fd);
    return result;
}
