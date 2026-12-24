/* TUN device: a network card made of software. Step 2. */
#ifndef RECO_APP_TUN_H
#define RECO_APP_TUN_H

#include "config.h"

/*
 * Creates the device, sets address, prefix and MTU and switches it on.
 * Every read() returns one IP packet, every write() delivers one.
 * Returns a non-blocking descriptor or -errno. Needs CAP_NET_ADMIN.
 */
int tun_open(const struct tunnel_config *config);

#endif
