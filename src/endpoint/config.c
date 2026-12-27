#include "endpoint/config.h"

#include <arpa/inet.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool parse_number(const char *text, unsigned long min, unsigned long max,
                         unsigned long *out) {
    if (*text < '0' || *text > '9') {
        return false;
    }
    char *end;
    unsigned long value = strtoul(text, &end, 10);
    if (*end != '\0' || value < min || value > max) {
        return false;
    }
    *out = value;
    return true;
}

static bool parse_pair(const char *text, char separator, struct in_addr *address, unsigned long min,
                       unsigned long max, unsigned long *number) {
    char left[INET_ADDRSTRLEN];
    const char *split = strchr(text, separator);
    if (split == NULL || (size_t)(split - text) >= sizeof left) {
        return false;
    }
    memcpy(left, text, (size_t)(split - text));
    left[split - text] = '\0';
    return inet_pton(AF_INET, left, address) == 1 && parse_number(split + 1, min, max, number);
}

void config_usage(void) {
    puts("Usage: reco --address <ip/prefix> --relay <ip:port> --key <n> [options]\n"
         "\n"
         "  --address 10.77.0.1/24     our address inside the tunnel\n"
         "  --relay 192.0.2.3:51820    the relay server\n"
         "  --key 1                    our test key, 1 to 255\n"
         "  --connect 2                test key of the host, leave out to be the host\n"
         "  --listen 51820             UDP port, 0 = let the system choose\n"
         "  --tun reco0                name of the virtual network device\n"
         "  --mtu 1280                 largest packet inside the tunnel\n"
         "  --version, --help");
}

enum config_result config_parse(int argc, char **argv, struct tunnel_config *config) {
    static const struct option options[] = {
        {"address", required_argument, NULL, 'a'},
        {"relay", required_argument, NULL, 'r'},
        {"key", required_argument, NULL, 'k'},
        {"connect", required_argument, NULL, 'c'},
        {"listen", required_argument, NULL, 'l'},
        {"tun", required_argument, NULL, 't'},
        {"mtu", required_argument, NULL, 'm'},
        {"help", no_argument, NULL, 'h'},
        {NULL, 0, NULL, 0},
    };
    *config = (struct tunnel_config){
        .tun_name = "reco0",
        .mtu = TUNNEL_DEFAULT_MTU,
        .listen_port = TUNNEL_DEFAULT_PORT,
    };
    bool has_address = false;
    bool has_relay = false;
    unsigned long number = 0;
    int option;

    optind = 0;
    while ((option = getopt_long(argc, argv, "", options, NULL)) != -1) {
        bool ok = true;
        switch (option) {
        case 'a':
            ok = parse_pair(optarg, '/', &config->address, 1, 30, &number);
            config->prefix = (uint8_t)number;
            has_address = ok;
            break;
        case 'r':
            ok = parse_pair(optarg, ':', &config->relay.sin_addr, 1, UINT16_MAX, &number);
            config->relay.sin_family = AF_INET;
            config->relay.sin_port = htons((uint16_t)number);
            has_relay = ok;
            break;
        case 'k':
            ok = parse_number(optarg, 1, UINT8_MAX, &number);
            config->key = (uint8_t)number;
            break;
        case 'c':
            ok = parse_number(optarg, 1, UINT8_MAX, &number);
            config->connect = (uint8_t)number;
            break;
        case 'l':
            ok = parse_number(optarg, 0, UINT16_MAX, &number);
            config->listen_port = (uint16_t)number;
            break;
        case 't':
            ok = *optarg != '\0' && strlen(optarg) < sizeof config->tun_name;
            if (ok) {
                strcpy(config->tun_name, optarg);
            }
            break;
        case 'm':
            ok = parse_number(optarg, 576, 1420, &number);
            config->mtu = (uint16_t)number;
            break;
        case 'h':
            return CONFIG_HELP;
        default:
            return CONFIG_ERROR;
        }
        if (!ok) {
            fprintf(stderr, "reco: invalid value: %s\n", optarg);
            return CONFIG_ERROR;
        }
    }
    if (optind < argc) {
        fprintf(stderr, "reco: unexpected argument: %s\n", argv[optind]);
        return CONFIG_ERROR;
    }
    if (!has_address) {
        fputs("reco: --address is missing, see --help\n", stderr);
        return CONFIG_ERROR;
    }
    if (!has_relay) {
        fputs("reco: --relay is missing, see --help\n", stderr);
        return CONFIG_ERROR;
    }
    if (config->key == 0) {
        fputs("reco: --key is missing, see --help\n", stderr);
        return CONFIG_ERROR;
    }
    return CONFIG_OK;
}
