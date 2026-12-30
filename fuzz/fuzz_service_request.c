#include "platform/service_request.h"

#include <sodium.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static const char user_dir[] = "C:\\data\\reco\\S-1-5-21";
    static char request[2048];
    char line[4096];
    if (sodium_init() < 0 || size > sizeof request) {
        return 0;
    }
    memcpy(request, data, size);
    if (!request_worker_arguments(request, size, user_dir, line, sizeof line)) {
        return 0;
    }
    size_t quotes = 0;
    for (const char *at = line; *at != '\0'; at++) {
        quotes += *at == '"' ? 1u : 0u;
        if (*at == '\r' || *at == '\n' || *at == '\t') {
            __builtin_trap();
        }
    }
    static const char last[] = " \"--state\" \"";
    const char *state = NULL;
    for (const char *at = strstr(line, last); at != NULL; at = strstr(at + 1, last)) {
        state = at;
    }
    if (quotes % 2 != 0 || state == NULL ||
        strncmp(state + sizeof last - 1, user_dir, sizeof user_dir - 1) != 0 ||
        line[strlen(line) - 1] != '"') {
        __builtin_trap();
    }
    return 0;
}
