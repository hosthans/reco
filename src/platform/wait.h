#ifndef RECO_PLATFORM_WAIT_H
#define RECO_PLATFORM_WAIT_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

enum wait_source { WAIT_UDP = 1, WAIT_SIGNAL = 2, WAIT_TUN = 4, WAIT_INPUT = 8 };

int wait_open(int udp, int sig, int tun);

void wait_watch_input(bool watch);

int wait_for(int timeout_ms);

ssize_t wait_read_input(char *out, size_t cap);

#endif
