/* The tunnel itself: connects the TUN device with the UDP socket. */
#ifndef RECO_APP_TUNNEL_H
#define RECO_APP_TUNNEL_H

#include "config.h"

/* Runs until SIGINT or SIGTERM. Returns 0 or -errno. */
int tunnel_run(const struct tunnel_config *config);

#endif
