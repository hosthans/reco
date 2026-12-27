#ifndef RECO_PLATFORM_CONTROL_SOCKET_H
#define RECO_PLATFORM_CONTROL_SOCKET_H

#include <stddef.h>

int control_listen(const char *path);

int control_accept(int listener, char *request, size_t cap);

int control_connect(const char *path);

int control_send(int fd, const char *data, size_t len);

int control_become_owner(const char *dir);

#endif
