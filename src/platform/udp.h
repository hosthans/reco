#ifndef RECO_PLATFORM_UDP_H
#define RECO_PLATFORM_UDP_H

#include <netinet/in.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

int udp_open(uint16_t port);

int udp_send(int fd, const uint8_t *data, size_t len, const struct sockaddr_in *to);

ssize_t udp_receive_from(int fd, uint8_t *data, size_t cap, struct sockaddr_in *from);

void udp_close(int fd);

#endif
