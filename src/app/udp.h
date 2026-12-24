/* UDP socket: carries tunnel packets between the two computers. Step 1. */
#ifndef RECO_APP_UDP_H
#define RECO_APP_UDP_H

#include <stdint.h>

/* Opens a non-blocking UDP socket on this port. Returns the descriptor or -errno. */
int udp_open(uint16_t port);

#endif
