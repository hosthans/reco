#include "tunnel.h"

#include "tun.h"
#include "udp.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

int tunnel_run(const struct tunnel_config *config) {
    int udp = udp_open(config->listen_port);
    if (udp < 0) {
        fprintf(stderr, "reco: UDP socket: %s\n", strerror(-udp));
        return udp;
    }
    int tun = tun_open(config);
    if (tun < 0) {
        fprintf(stderr, "reco: TUN device: %s\n", strerror(-tun));
        close(udp);
        return tun;
    }

    /*
     * TODO steps 1 and 2: epoll loop
     *   tun readable:  read one IP packet  -> [core: encrypt] -> sendto() the peer
     *   udp readable:  recvfrom() a packet -> [core: decrypt] -> write() to tun
     *   signalfd:      SIGINT or SIGTERM   -> leave the loop
     * Read until EAGAIN, a single event can mean many packets.
     *
     * Without --peer the address of the other side is not known yet. Until step 4
     * take the sender of the last packet. From step 4 on only accept an address
     * after the packet passed the authenticity check.
     *
     * The parts in [brackets] arrive with steps 3 and 4. Until then the tunnel is
     * NOT ENCRYPTED: use it in the test lab only.
     */

    close(tun);
    close(udp);
    return 0;
}
