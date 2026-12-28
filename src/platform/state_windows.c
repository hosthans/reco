#include "platform/state.h"

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static int join_path(char *out, size_t cap, const char *first, const char *second) {
    int len = snprintf(out, cap, "%s\\%s", first, second);
    return len < 0 || (size_t)len >= cap ? -ENAMETOOLONG : 0;
}

static int last_error(void) {
    DWORD error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? -ENOENT : -EACCES;
}

int state_default_dir(const char *name, char *out, size_t cap) {
    const char *home = getenv("USERPROFILE");
    if (home == NULL) {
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
    for (size_t i = 3; i <= len; i++) {
        if (path[i] != '\\' && path[i] != '/' && path[i] != '\0') {
            continue;
        }
        char kept = path[i];
        path[i] = '\0';
        CreateDirectoryA(path, NULL);
        path[i] = kept;
    }
    DWORD attributes = GetFileAttributesA(dir);
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0
               ? 0
               : -ENOTDIR;
}

int state_path(const char *dir, const char *file, char *out, size_t cap) {
    return join_path(out, cap, dir, file);
}

int state_read(const char *path, char *out, size_t cap) {
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                              FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        out[0] = '\0';
        return last_error();
    }
    DWORD n = 0;
    int result = ReadFile(file, out, (DWORD)cap, &n, NULL) ? 0 : -EIO;
    if (result == 0 && n >= cap) {
        result = -EINVAL;
    }
    out[result == 0 ? n : 0] = '\0';
    CloseHandle(file);
    return result;
}

int state_write(const char *path, const char *content) {
    char temporary[STATE_PATH_SIZE];
    int len = snprintf(temporary, sizeof temporary, "%s.new", path);
    if (len < 0 || (size_t)len >= sizeof temporary) {
        return -ENAMETOOLONG;
    }
    DeleteFileA(temporary);
    HANDLE file =
        CreateFileA(temporary, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return last_error();
    }
    DWORD size = (DWORD)strlen(content);
    DWORD written = 0;
    bool stored =
        WriteFile(file, content, size, &written, NULL) && written == size && FlushFileBuffers(file);
    CloseHandle(file);
    if (!stored || !MoveFileExA(temporary, path, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileA(temporary);
        return -EIO;
    }
    return 0;
}

int state_delete(const char *path) {
    return DeleteFileA(path) ? 0 : last_error();
}
