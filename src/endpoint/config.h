#ifndef RECO_ENDPOINT_CONFIG_H
#define RECO_ENDPOINT_CONFIG_H

#include <net/if.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>

#define TUNNEL_DEFAULT_PORT 51820
#define TUNNEL_DEFAULT_MTU 1280

struct tunnel_config {
    char tun_name[IF_NAMESIZE];
    struct in_addr address;
    uint8_t prefix;
    uint16_t mtu;
    uint16_t listen_port;
    struct sockaddr_in relay;
    uint8_t key;     // test key, replaced by a real key with encryption
    uint8_t connect; // test key of the host, 0 = we are the host
};

enum config_result { CONFIG_OK, CONFIG_HELP, CONFIG_ERROR };

enum config_result config_parse(int argc, char **argv, struct tunnel_config *config);

void config_usage(void);

#endif
