#ifndef RECO_ENDPOINT_CONFIG_H
#define RECO_ENDPOINT_CONFIG_H

#include "core/crypto/code.h"
#include "platform/tun.h"

#include <net/if.h>
#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>

#define TUNNEL_DEFAULT_MTU 1280

#define CONFIG_RELAY_SIZE 261
#define CONFIG_NETWORKS_SIZE 768
// A name of up to 64 bytes, written in hex so that it passes every command line.
#define CONFIG_LABEL_SIZE 129

enum tunnel_command {
    COMMAND_JOIN,
    COMMAND_HOST,
    COMMAND_CONNECT,
    COMMAND_UNPAIR,
    COMMAND_STATUS,
    COMMAND_NETWORKS,
    COMMAND_PASSWORD,
    COMMAND_AUTHENTICATOR,
    COMMAND_LABEL
};

enum authenticator_action {
    AUTHENTICATOR_STATUS,
    AUTHENTICATOR_NEW,
    AUTHENTICATOR_CONFIRM,
    AUTHENTICATOR_OFF
};

struct tunnel_config {
    enum tunnel_command command;
    char tun_name[IF_NAMESIZE];
    struct in_addr address;
    struct in_addr peer_address;
    bool events;
    struct route routes[TUN_MAX_ROUTES];
    size_t route_count;
    bool test_traffic;
    char relay_name[CONFIG_RELAY_SIZE];
    uint8_t prefix;
    uint16_t mtu;
    uint16_t listen_port;
    bool has_relay;
    struct sockaddr_in relay;
    bool has_code;
    struct code code;
    const char *state_dir;
    char networks[CONFIG_NETWORKS_SIZE];
    char label[CONFIG_LABEL_SIZE];
    enum authenticator_action authenticator;
    char digits[8];
};

enum config_result { CONFIG_OK, CONFIG_HELP, CONFIG_ERROR };

enum config_result config_parse(int argc, char **argv, struct tunnel_config *config);

bool config_parse_relay(const char *text, struct sockaddr_in *relay);

void config_usage(void);

#endif
