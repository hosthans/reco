#ifndef RECO_PLATFORM_SERVICE_REQUEST_H
#define RECO_PLATFORM_SERVICE_REQUEST_H

#include <stdbool.h>
#include <stddef.h>

enum request_result {
    REQUEST_LOCAL,
    REQUEST_SERVICE,
    REQUEST_TOO_LONG,
};

typedef bool (*request_path_resolver)(const char *path, char *out, size_t cap);

enum request_result request_pack(int argc, char **argv, bool debug, request_path_resolver resolve,
                                 char *out, size_t cap, size_t *len);

bool request_worker_arguments(const char *request, size_t len, const char *user_dir, char *out,
                              size_t cap);

#endif
