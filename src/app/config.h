/* Command line settings of the tunnel program. */
#ifndef RECO_APP_CONFIG_H
#define RECO_APP_CONFIG_H

#include <net/if.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>

#define TUNNEL_DEFAULT_PORT 51820
#define TUNNEL_DEFAULT_MTU 1280

struct tunnel_config {
    char tun_name[IF_NAMESIZE]; /* virtual network device, e.g. "reco0" */
    struct in_addr address;     /* our address inside the tunnel */
    uint8_t prefix;             /* size of the tunnel network, e.g. 24 */
    uint16_t mtu;               /* largest packet inside the tunnel */
    uint16_t listen_port;       /* UDP port, 0 lets the system choose */
    bool has_peer;              /* false: wait until the other side calls */
    struct sockaddr_in peer;    /* where to send UDP packets */
};

enum config_result { CONFIG_OK, CONFIG_HELP, CONFIG_ERROR };

/* Fills config from the arguments. Prints a message on CONFIG_ERROR. */
enum config_result config_parse(int argc, char **argv, struct tunnel_config *config);

void config_usage(void);

#endif
