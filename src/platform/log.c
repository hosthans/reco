#include "platform/log.h"

#include <arpa/inet.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static bool debug_enabled(void) {
    const char *level = getenv("RECO_LOG");
    return level != NULL && strcmp(level, "debug") == 0;
}

static bool events_enabled;

void log_enable_events(void) {
    events_enabled = true;
}

void log_event(const char *name, const char *value) {
    if (events_enabled) {
        printf("@event %s %s\n", name, value);
        fflush(stdout);
    }
}

const char *log_address(const struct sockaddr_in *address, char *out) {
    char ip[INET_ADDRSTRLEN] = "?";
    inet_ntop(AF_INET, &address->sin_addr, ip, sizeof ip);
    snprintf(out, LOG_ADDRESS_SIZE, "%s:%u", ip, (unsigned)ntohs(address->sin_port));
    return out;
}

void log_write(enum log_level level, const char *format, ...) {
    static const char *const names[] = {"DEBUG", "INFO ", "WARN ", "ERROR"};
    if (level == LOG_LEVEL_DEBUG && !debug_enabled()) {
        return;
    }

    struct timespec now = {0};
    struct tm local = {0};
    clock_gettime(CLOCK_REALTIME, &now);
#ifdef _WIN32
    localtime_s(&local, &now.tv_sec);
#else
    localtime_r(&now.tv_sec, &local);
#endif
    char time_text[16];
    strftime(time_text, sizeof time_text, "%H:%M:%S", &local);

    char message[256];
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof message, format, args);
    va_end(args);

    fprintf(stderr, "%s.%03ld %s %s\n", time_text, now.tv_nsec / 1000000, names[level], message);
}
