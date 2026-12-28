#ifndef RECO_PLATFORM_LOG_H
#define RECO_PLATFORM_LOG_H

#include <netinet/in.h>

// Logging to stderr. Never pass private keys, session keys or packet contents to these functions.
// Debug lines appear only with the environment variable RECO_LOG=debug.

enum log_level { LOG_LEVEL_DEBUG, LOG_LEVEL_INFO, LOG_LEVEL_WARN, LOG_LEVEL_ERROR };

// "255.255.255.255:65535" and the final zero
#define LOG_ADDRESS_SIZE (INET_ADDRSTRLEN + 6)

// Writes "ip:port" into out, which holds LOG_ADDRESS_SIZE bytes, and returns out.
const char *log_address(const struct sockaddr_in *address, char *out);

#ifdef __MINGW32__
#define LOG_FORMAT gnu_printf
#else
#define LOG_FORMAT printf
#endif

void log_write(enum log_level level, const char *format, ...)
    __attribute__((format(LOG_FORMAT, 2, 3)));

void log_enable_events(void);

void log_event(const char *name, const char *value);

#define log_debug(...) log_write(LOG_LEVEL_DEBUG, __VA_ARGS__)
#define log_info(...) log_write(LOG_LEVEL_INFO, __VA_ARGS__)
#define log_warn(...) log_write(LOG_LEVEL_WARN, __VA_ARGS__)
#define log_error(...) log_write(LOG_LEVEL_ERROR, __VA_ARGS__)

#endif
