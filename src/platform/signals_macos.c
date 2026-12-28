#include "platform/signals.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <unistd.h>

static int write_end = -1;

static void forward(int number) {
    int kept = errno;
    const char byte = (char)number;
    ssize_t written = write(write_end, &byte, 1);
    (void)written;
    errno = kept;
}

static int prepare(int fd) {
    return fcntl(fd, F_SETFD, FD_CLOEXEC) < 0 || fcntl(fd, F_SETFL, O_NONBLOCK) < 0 ? -1 : 0;
}

int signal_open(void) {
    int ends[2];
    if (pipe(ends) < 0) {
        return -1;
    }
    struct sigaction action = {.sa_handler = forward};
    sigemptyset(&action.sa_mask);
    write_end = ends[1];
    if (prepare(ends[0]) < 0 || prepare(ends[1]) < 0 || sigaction(SIGINT, &action, NULL) < 0 ||
        sigaction(SIGTERM, &action, NULL) < 0) {
        close(ends[0]);
        close(ends[1]);
        return -1;
    }
    return ends[0];
}

bool signal_read(int fd) {
    char byte;
    return read(fd, &byte, 1) == 1;
}

void signal_close(int fd) {
    close(fd);
}
