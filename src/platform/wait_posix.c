#include "platform/wait.h"

#include <errno.h>
#include <poll.h>
#include <unistd.h>

enum { UDP, SIGNAL, TUN, INPUT, COUNT };

static struct pollfd sources[COUNT];

int wait_open(int udp, int sig, int tun) {
    const int all[COUNT] = {udp, sig, tun, -1};
    for (int i = 0; i < COUNT; i++) {
        sources[i] = (struct pollfd){.fd = all[i], .events = POLLIN};
    }
    return 0;
}

void wait_watch_input(bool watch) {
    sources[INPUT].fd = watch ? STDIN_FILENO : -1;
}

int wait_for(int timeout_ms) {
    if (poll(sources, COUNT, timeout_ms) < 0) {
        return errno == EINTR ? 0 : -errno;
    }
    int ready = 0;
    for (int i = 0; i < COUNT; i++) {
        ready |= sources[i].revents != 0 ? 1 << i : 0;
    }
    return ready;
}

ssize_t wait_read_input(char *out, size_t cap) {
    ssize_t n = read(STDIN_FILENO, out, cap);
    return n < 0 ? -errno : n;
}
