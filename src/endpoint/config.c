#include "endpoint/config.h"

#include <arpa/inet.h>
#include <getopt.h>
#include <netdb.h>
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

#define HOST_NAME_SIZE 254
#define NAME_CHARACTERS "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-"

static bool private_network(struct in_addr address, unsigned long prefix) {
    uint32_t ip = ntohl(address.s_addr);
    bool ten = ip >> 24 == 10;
    bool shared = ip >> 22 == 0x6440 >> 6;
    bool sixteen = ip >> 20 == 0xac1;
    bool home = ip >> 16 == 0xc0a8;
    return prefix >= 16 && (ten || shared || sixteen || home);
}

// "22" or "22+3389"
static bool parse_ports(const char *text, struct route *route) {
    route->port_count = 0;
    while (route->port_count < ROUTE_MAX_PORTS) {
        size_t len = strcspn(text, "+");
        char number[8];
        unsigned long port = 0;
        if (len == 0 || len >= sizeof number) {
            return false;
        }
        memcpy(number, text, len);
        number[len] = '\0';
        if (!parse_number(number, 1, UINT16_MAX, &port)) {
            return false;
        }
        route->ports[route->port_count++] = (uint16_t)port;
        if (text[len] == '\0') {
            return true;
        }
        text += len + 1;
    }
    return false;
}

// "address" for one device, "address/prefix" for a network, only private ones. A list of ports
// after a colon limits what the client reaches there.
static bool parse_route(const char *value, struct route *route) {
    char text[INET_ADDRSTRLEN + 4];
    const char *colon = strchr(value, ':');
    size_t len = colon != NULL ? (size_t)(colon - value) : strlen(value);
    route->port_count = 0;
    if (len >= sizeof text || (colon != NULL && !parse_ports(colon + 1, route))) {
        return false;
    }
    memcpy(text, value, len);
    text[len] = '\0';
    unsigned long prefix = 32;
    bool parsed = strchr(text, '/') != NULL
                      ? parse_pair(text, '/', &route->network, 16, 32, &prefix)
                      : inet_pton(AF_INET, text, &route->network) == 1;
    if (!parsed || !private_network(route->network, prefix)) {
        return false;
    }
    route->prefix = (uint8_t)prefix;
    route->network.s_addr &= htonl(UINT32_MAX << (32 - prefix));
    return true;
}

bool config_parse_relay(const char *text, struct sockaddr_in *relay) {
    char name[HOST_NAME_SIZE];
    const char *split = strrchr(text, ':');
    if (split == NULL || split == text || (size_t)(split - text) >= sizeof name) {
        return false;
    }
    memcpy(name, text, (size_t)(split - text));
    name[split - text] = '\0';
    unsigned long port = 0;
    if (name[0] == '-' || strspn(name, NAME_CHARACTERS) != strlen(name) ||
        !parse_number(split + 1, 1, UINT16_MAX, &port)) {
        return false;
    }
    *relay = (struct sockaddr_in){.sin_family = AF_INET};
    if (inet_pton(AF_INET, name, &relay->sin_addr) != 1) {
        if (strspn(name, "0123456789.") == strlen(name)) {
            return false;
        }
        const struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_DGRAM};
        struct addrinfo *found = NULL;
        if (getaddrinfo(name, NULL, &hints, &found) != 0) {
            return false;
        }
        struct sockaddr_in first;
        memcpy(&first, found->ai_addr, sizeof first);
        relay->sin_addr = first.sin_addr;
        freeaddrinfo(found);
    }
    relay->sin_port = htons((uint16_t)port);
    return true;
}

void config_usage(void) {
    puts(
        "Usage: reco join <relay:port> <code>         on the host, once: join the relay\n"
        "       reco host                             wait for the client\n"
        "       reco connect <relay:port> <code>      on the client, first time: pair and connect\n"
        "       reco connect                          connect again\n"
        "       reco unpair                           remove the pairing\n"
        "       reco status                           show relay and pairing\n"
        "       reco networks [list|none]             show or store the shared networks\n"
        "       reco label [hex|none]                 show or store the name of this pairing\n"
        "       reco password                         set or check the password of the keys\n"
        "       reco authenticator [new|confirm <code>|off]\n"
        "                                             on the host: codes of an authenticator app\n"
        "\n"
        "  --state <directory>        where keys are stored, default ~/.config/reco\n"
        "  --listen 0                 UDP port, 0 = let the system choose\n"
        "  --address 10.77.0.1/24     our address inside the tunnel\n"
        "  --peer-address 10.77.0.2   address of the other computer inside the tunnel\n"
        "  --route 192.168.1.50       device or network behind the host, on host and client\n"
        "  --route 192.168.1.50:22    on the host: only these ports there, such as :22+3389,\n"
        "                             10.77.0.1:22 limits the ports of the host itself\n"
        "  --events                   print lines for other programs on standard output\n"
        "  --test                     connect without creating a network device\n"
        "  --tun reco0                name of the virtual network device\n"
        "  --mtu 1280                 largest packet inside the tunnel\n"
        "  --version, --help");
}

static enum config_result fail(const char *message, const char *detail) {
    fprintf(stderr, "reco: %s%s%s, see --help\n", message, detail != NULL ? ": " : "",
            detail != NULL ? detail : "");
    return CONFIG_ERROR;
}

static bool valid_networks(const char *list) {
    if (strcmp(list, "none") == 0) {
        return true;
    }
    if (strlen(list) >= CONFIG_NETWORKS_SIZE) {
        return false;
    }
    char copy[CONFIG_NETWORKS_SIZE];
    snprintf(copy, sizeof copy, "%s", list);
    size_t count = 0;
    for (char *entry = copy; entry != NULL; count++) {
        char *comma = strchr(entry, ',');
        if (comma != NULL) {
            *comma = '\0';
        }
        struct route route;
        if (count >= TUN_MAX_ROUTES || !parse_route(entry, &route)) {
            return false;
        }
        entry = comma != NULL ? comma + 1 : NULL;
    }
    return true;
}

static enum config_result parse_command(int count, char **arguments, struct tunnel_config *config) {
    static const char *const names[] = {"join",     "host",     "connect",       "unpair", "status",
                                        "networks", "password", "authenticator", "label"};
    if (count == 0) {
        return fail("no command", NULL);
    }
    size_t command = 0;
    while (command < 9 && strcmp(arguments[0], names[command]) != 0) {
        command++;
    }
    if (command == 9) {
        return fail("unknown command", arguments[0]);
    }
    config->command = (enum tunnel_command)command;

    if (config->command == COMMAND_NETWORKS && count == 2) {
        if (!valid_networks(arguments[1])) {
            return fail("invalid list of networks", arguments[1]);
        }
        snprintf(config->networks, sizeof config->networks, "%s", arguments[1]);
        return CONFIG_OK;
    }

    if (config->command == COMMAND_LABEL && count == 2) {
        size_t len = strlen(arguments[1]);
        if (strcmp(arguments[1], "none") != 0 &&
            (len == 0 || len >= CONFIG_LABEL_SIZE || len % 2 != 0 ||
             strspn(arguments[1], "0123456789abcdef") != len)) {
            return fail("invalid name", arguments[1]);
        }
        snprintf(config->label, sizeof config->label, "%s", arguments[1]);
        return CONFIG_OK;
    }

    if (config->command == COMMAND_AUTHENTICATOR && count > 1) {
        bool confirm = strcmp(arguments[1], "confirm") == 0;
        if (confirm && count == 3 && strlen(arguments[2]) == 6 &&
            strspn(arguments[2], "0123456789") == 6) {
            config->authenticator = AUTHENTICATOR_CONFIRM;
            snprintf(config->digits, sizeof config->digits, "%s", arguments[2]);
            return CONFIG_OK;
        }
        if (count == 2 && strcmp(arguments[1], "new") == 0) {
            config->authenticator = AUTHENTICATOR_NEW;
            return CONFIG_OK;
        }
        if (count == 2 && strcmp(arguments[1], "off") == 0) {
            config->authenticator = AUTHENTICATOR_OFF;
            return CONFIG_OK;
        }
        return fail("use authenticator new, confirm <6 digits> or off", NULL);
    }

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
        snprintf(config->relay_name, sizeof config->relay_name, "%s", arguments[1]);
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
        {"peer-address", required_argument, NULL, 'p'},
        {"route", required_argument, NULL, 'r'},
        {"events", no_argument, NULL, 'e'},
        {"test", no_argument, NULL, 'x'},
        {"help", no_argument, NULL, 'h'},
        {NULL, 0, NULL, 0},
    };
    *config = (struct tunnel_config){
        .tun_name = "reco0",
        .mtu = TUNNEL_DEFAULT_MTU,
    };
    bool has_address = false;
    bool has_peer_address = false;
    unsigned long number = 0;
    int option;

#ifdef __APPLE__
    optreset = 1;
    optind = 1;
#else
    optind = 0;
#endif
    while ((option = getopt_long(argc, argv, "", options, NULL)) != -1) {
        bool ok = true;
        switch (option) {
        case 'a':
            ok = parse_pair(optarg, '/', &config->address, 1, 30, &number) &&
                 private_network(config->address, number);
            config->prefix = (uint8_t)number;
            has_address = ok;
            break;
        case 'p':
            ok = inet_pton(AF_INET, optarg, &config->peer_address) == 1;
            has_peer_address = ok;
            break;
        case 'r':
            ok = config->route_count < TUN_MAX_ROUTES &&
                 parse_route(optarg, &config->routes[config->route_count]);
            config->route_count += ok ? 1u : 0u;
            break;
        case 'e':
            config->events = true;
            break;
        case 'x':
            config->test_traffic = true;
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
    if (result == CONFIG_OK && !has_peer_address) {
        const char *peer = config->command == COMMAND_CONNECT ? "10.77.0.1" : "10.77.0.2";
        inet_pton(AF_INET, peer, &config->peer_address);
    }
    return result;
}
