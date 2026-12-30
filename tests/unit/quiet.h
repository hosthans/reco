#ifndef RECO_TEST_QUIET_H
#define RECO_TEST_QUIET_H

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#if defined(__SANITIZE_ADDRESS__)
#define SANITIZED
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
#define SANITIZED
#endif
#endif
#ifdef SANITIZED
#include <sanitizer/common_interface_defs.h>
#endif

static inline int hide_log(void) {
    if (getenv("RECO_TEST_LOG") != NULL) {
        return -1;
    }
    fflush(stderr);
    int saved = dup(STDERR_FILENO);
    int nowhere = open("/dev/null", O_WRONLY);
#ifdef SANITIZED
    __sanitizer_set_report_fd((void *)(intptr_t)saved);
#endif
    dup2(nowhere, STDERR_FILENO);
    close(nowhere);
    return saved;
}

static inline void show_log(int saved) {
    if (saved < 0) {
        return;
    }
    fflush(stderr);
    dup2(saved, STDERR_FILENO);
#ifdef SANITIZED
    __sanitizer_set_report_fd((void *)(intptr_t)STDERR_FILENO);
#endif
    close(saved);
}

#endif
