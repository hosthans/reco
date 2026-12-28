#ifndef RECO_PLATFORM_WINDOWS_INTERNAL_H
#define RECO_PLATFORM_WINDOWS_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <winsock2.h>
#include <windows.h>

HANDLE signal_event(void);

HANDLE tun_event(void);

bool tun_pending(void);

bool program_path(const char *file, char *out, size_t cap);

int share_command(int argc, char **argv);

void share_watch(void);

#endif
