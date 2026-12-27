#include "platform/signals.h"

#include <signal.h>
#include <stddef.h>
#include <sys/signalfd.h>

// Turns SIGINT and SIGTERM into a file descriptor that epoll can watch.
int signal_open(void) {
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    if (sigprocmask(SIG_BLOCK, &mask, NULL) < 0) {
        return -1;
    }
    return signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
}
