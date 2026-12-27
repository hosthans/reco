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

bool config_parse_relay(const char *text, struct sockaddr_in *relay) {
    unsigned long port = 0;
    *relay = (struct sockaddr_in){.sin_family = AF_INET};
    if (!parse_pair(text, ':', &relay->sin_addr, 1, UINT16_MAX, &port)) {
        return false;
    }
    relay->sin_port = htons((uint16_t)port);
    return true;
}

void config_usage(void) {
    puts(
        "Usage: reco join <relay ip:port> <code>      on the host, once: join the relay\n"
        "       reco host                             wait for the client\n"
        "       reco connect <relay ip:port> <code>   on the client, first time: pair and connect\n"
        "       reco connect                          connect again\n"
        "       reco unpair                           remove the pairing\n"
        "\n"
        "  --state <directory>        where keys are stored, default ~/.config/reco\n"
        "  --listen 0                 UDP port, 0 = let the system choose\n"
        "  --address 10.77.0.1/24     our address inside the tunnel\n"
        "  --tun reco0                name of the virtual network device\n"
        "  --mtu 1280                 largest packet inside the tunnel\n"
        "  --version, --help");
}

static enum config_result fail(const char *message, const char *detail) {
    fprintf(stderr, "reco: %s%s%s, see --help\n", message, detail != NULL ? ": " : "",
            detail != NULL ? detail : "");
    return CONFIG_ERROR;
}

static enum config_result parse_command(int count, char **arguments, struct tunnel_config *config) {
    static const char *const names[] = {"join", "host", "connect", "unpair"};
    if (count == 0) {
        return fail("no command", NULL);
    }
    size_t command = 0;
    while (command < 4 && strcmp(arguments[0], names[command]) != 0) {
        command++;
    }
    if (command == 4) {
        return fail("unknown command", arguments[0]);
    }
    config->command = (enum tunnel_command)command;

    bool with_code =
        config->command == COMMAND_JOIN || (config->command == COMMAND_CONNECT && count > 1);
    if (count != (with_code ? 3 : 1)) {
        return fail("wrong number of arguments for", arguments[0]);
    }
    if (with_code) {
        if (!config_parse_relay(arguments[1], &config->relay)) {
            return fail("invalid relay address", arguments[1]);
        }
        if (!code_parse(arguments[2], &config->code)) {
            return fail("invalid code", NULL);
        }
        config->has_relay = true;
        config->has_code = true;
    }
    return CONFIG_OK;
}

enum config_result config_parse(int argc, char **argv, struct tunnel_config *config) {
    static const struct option options[] = {
        {"address", required_argument, NULL, 'a'},
        {"state", required_argument, NULL, 's'},
        {"listen", required_argument, NULL, 'l'},
        {"tun", required_argument, NULL, 't'},
        {"mtu", required_argument, NULL, 'm'},
        {"help", no_argument, NULL, 'h'},
        {NULL, 0, NULL, 0},
    };
    *config = (struct tunnel_config){
        .tun_name = "reco0",
        .mtu = TUNNEL_DEFAULT_MTU,
    };
    bool has_address = false;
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
        case 's':
            ok = *optarg != '\0';
            config->state_dir = optarg;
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
    enum config_result result = parse_command(argc - optind, argv + optind, config);
    if (result == CONFIG_OK && !has_address) {
        const char *address = config->command == COMMAND_CONNECT ? "10.77.0.2" : "10.77.0.1";
        inet_pton(AF_INET, address, &config->address);
        config->prefix = 24;
    }
    return result;
}
