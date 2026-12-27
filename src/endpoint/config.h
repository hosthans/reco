#ifndef RECO_ENDPOINT_CONFIG_H
#define RECO_ENDPOINT_CONFIG_H

#include "core/crypto/code.h"

#include <net/if.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>

#define TUNNEL_DEFAULT_MTU 1280

enum tunnel_command { COMMAND_JOIN, COMMAND_HOST, COMMAND_CONNECT, COMMAND_UNPAIR };

struct tunnel_config {
    enum tunnel_command command;
    char tun_name[IF_NAMESIZE];
    struct in_addr address;
    uint8_t prefix;
    uint16_t mtu;
    uint16_t listen_port;
    bool has_relay;
    struct sockaddr_in relay;
    bool has_code;
    struct code code;
    const char *state_dir;
};

enum config_result { CONFIG_OK, CONFIG_HELP, CONFIG_ERROR };

enum config_result config_parse(int argc, char **argv, struct tunnel_config *config);

bool config_parse_relay(const char *text, struct sockaddr_in *relay);

void config_usage(void);

#endif
