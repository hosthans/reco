#include "platform/state.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int join_path(char *out, size_t cap, const char *first, const char *second) {
    int len = snprintf(out, cap, "%s/%s", first, second);
    return len < 0 || (size_t)len >= cap ? -ENAMETOOLONG : 0;
}

int state_default_dir(const char *name, char *out, size_t cap) {
    const char *config = getenv("XDG_CONFIG_HOME");
    if (config != NULL && config[0] == '/') {
        return join_path(out, cap, config, name);
    }
    const char *home = getenv("HOME");
    if (home == NULL || home[0] != '/') {
        return -ENOENT;
    }
    char base[STATE_PATH_SIZE];
    int result = join_path(base, sizeof base, home, ".config");
    return result != 0 ? result : join_path(out, cap, base, name);
}

int state_make_dir(const char *dir) {
    char path[STATE_PATH_SIZE];
    size_t len = strlen(dir);
    if (len == 0 || len >= sizeof path) {
        return -ENAMETOOLONG;
    }
    memcpy(path, dir, len + 1);
    for (size_t i = 1; i <= len; i++) {
        if (path[i] != '/' && path[i] != '\0') {
            continue;
        }
        char kept = path[i];
        path[i] = '\0';
        if (mkdir(path, 0700) < 0 && errno != EEXIST) {
            return -errno;
        }
        path[i] = kept;
    }
    struct stat info;
    if (stat(dir, &info) < 0) {
        return -errno;
    }
    if (!S_ISDIR(info.st_mode)) {
        return -ENOTDIR;
    }
    return (info.st_mode & (S_IWGRP | S_IWOTH)) != 0 ? -EPERM : 0;
}

int state_path(const char *dir, const char *file, char *out, size_t cap) {
    return join_path(out, cap, dir, file);
}

int state_read(const char *path, char *out, size_t cap) {
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        return -errno;
    }
    struct stat info;
    int result = 0;
    if (fstat(fd, &info) < 0) {
        result = -errno;
    } else if (!S_ISREG(info.st_mode) || (size_t)info.st_size >= cap) {
        result = -EINVAL;
    } else if ((info.st_mode & (S_IRWXG | S_IRWXO)) != 0) {
        result = -EPERM;
    }
    size_t len = 0;
    while (result == 0 && len < cap - 1) {
        ssize_t n = read(fd, out + len, cap - 1 - len);
        if (n < 0 && errno != EINTR) {
            result = -errno;
        } else if (n == 0) {
            break;
        } else if (n > 0) {
            len += (size_t)n;
        }
    }
    out[result == 0 ? len : 0] = '\0';
    close(fd);
    return result;
}

int state_write(const char *path, const char *content) {
    char temporary[STATE_PATH_SIZE];
    int len = snprintf(temporary, sizeof temporary, "%s.new", path);
    if (len < 0 || (size_t)len >= sizeof temporary) {
        return -ENAMETOOLONG;
    }
    if (unlink(temporary) < 0 && errno != ENOENT) {
        return -errno;
    }
    int fd = open(temporary, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) {
        return -errno;
    }
    size_t size = strlen(content);
    size_t written = 0;
    int result = 0;
    while (result == 0 && written < size) {
        ssize_t n = write(fd, content + written, size - written);
        if (n < 0 && errno != EINTR) {
            result = -errno;
        } else if (n > 0) {
            written += (size_t)n;
        }
    }
    if (result == 0 && fsync(fd) < 0) {
        result = -errno;
    }
    close(fd);
    if (result == 0 && rename(temporary, path) < 0) {
        result = -errno;
    }
    if (result != 0) {
        unlink(temporary);
    }
    return result;
}

int state_delete(const char *path) {
    return unlink(path) < 0 ? -errno : 0;
}
