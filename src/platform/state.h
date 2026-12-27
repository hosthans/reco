#ifndef RECO_PLATFORM_STATE_H
#define RECO_PLATFORM_STATE_H

#include <stddef.h>

#define STATE_PATH_SIZE 512

int state_default_dir(const char *name, char *out, size_t cap);

int state_make_dir(const char *dir);

int state_path(const char *dir, const char *file, char *out, size_t cap);

int state_read(const char *path, char *out, size_t cap);

int state_write(const char *path, const char *content);

int state_delete(const char *path);

#endif
