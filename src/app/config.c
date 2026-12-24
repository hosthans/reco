#include "config.h"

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

/* Splits "left<separator>right" and parses the IPv4 address on the left. */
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
    puts("Usage: reco --address <ip/prefix> [options]\n"
         "\n"
         "  --address 10.77.0.1/24     our address inside the tunnel\n"
         "  --peer 192.0.2.1:51820     the other computer, leave out to wait for it\n"
         "  --listen 51820             UDP port, 0 = let the system choose\n"
         "  --tun reco0                name of the virtual network device\n"
         "  --mtu 1280                 largest packet inside the tunnel\n"
         "  --version, --help");
}

enum config_result config_parse(int argc, char **argv, struct tunnel_config *config) {
    static const struct option options[] = {
        {"address", required_argument, NULL, 'a'},
        {"peer", required_argument, NULL, 'p'},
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
    unsigned long number = 0;
    int option;

    optind = 0; /* start over, so that tests can call this several times */
    while ((option = getopt_long(argc, argv, "", options, NULL)) != -1) {
        bool ok = true;
        switch (option) {
        case 'a':
            ok = parse_pair(optarg, '/', &config->address, 1, 30, &number);
            config->prefix = (uint8_t)number;
            has_address = ok;
            break;
        case 'p':
            ok = parse_pair(optarg, ':', &config->peer.sin_addr, 1, UINT16_MAX, &number);
            config->peer.sin_family = AF_INET;
            config->peer.sin_port = htons((uint16_t)number);
            config->has_peer = ok;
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
            return CONFIG_ERROR; /* getopt_long already printed the reason */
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
    return CONFIG_OK;
}
