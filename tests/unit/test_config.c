#include "endpoint/config.h"
#include "test.h"

#include <arpa/inet.h>
#include <string.h>

#define PARSE(config, ...)                                                                         \
    config_parse((int)(sizeof((char *[]){"reco", __VA_ARGS__}) / sizeof(char *)),                  \
                 (char *[]){"reco", __VA_ARGS__, NULL}, config)

#define RELAY "192.0.2.3:4000"
#define CODE "R8F2-K7QM-4TXR"

int main(void) {
    struct tunnel_config c;

    CHECK(PARSE(&c, "host") == CONFIG_OK);
    CHECK(c.command == COMMAND_HOST && !c.has_relay && !c.has_code);
    CHECK(c.address.s_addr == inet_addr("10.77.0.1") && c.prefix == 24);
    CHECK(c.mtu == 1280 && c.listen_port == 0 && c.state_dir == NULL);
    CHECK(strcmp(c.tun_name, "reco0") == 0);

    CHECK(PARSE(&c, "join", RELAY, CODE) == CONFIG_OK);
    CHECK(c.command == COMMAND_JOIN && c.has_relay && c.has_code);
    CHECK(c.relay.sin_addr.s_addr == inet_addr("192.0.2.3"));
    CHECK(ntohs(c.relay.sin_port) == 4000);
    CHECK(strcmp(c.code.secret, "K7QM4TXR") == 0);

    CHECK(PARSE(&c, "connect") == CONFIG_OK);
    CHECK(c.command == COMMAND_CONNECT && !c.has_code);
    CHECK(c.address.s_addr == inet_addr("10.77.0.2"));
    CHECK(PARSE(&c, "connect", RELAY, CODE, "--state", "dir", "--listen", "5", "--tun", "test1",
                "--mtu", "1400", "--address", "10.1.0.9/16") == CONFIG_OK);
    CHECK(c.has_code && strcmp(c.state_dir, "dir") == 0 && c.listen_port == 5);
    CHECK(c.mtu == 1400 && c.prefix == 16 && strcmp(c.tun_name, "test1") == 0);
    CHECK(PARSE(&c, "--state", "dir", "unpair") == CONFIG_OK);
    CHECK(c.command == COMMAND_UNPAIR);
    CHECK(PARSE(&c, "--help") == CONFIG_HELP);

    fputs("(the following error messages are expected)\n", stderr);
    CHECK(PARSE(&c, "serve") == CONFIG_ERROR);
    CHECK(PARSE(&c, "--state", "dir") == CONFIG_ERROR);
    CHECK(PARSE(&c, "host", "extra") == CONFIG_ERROR);
    CHECK(PARSE(&c, "join") == CONFIG_ERROR);
    CHECK(PARSE(&c, "join", RELAY) == CONFIG_ERROR);
    CHECK(PARSE(&c, "connect", RELAY) == CONFIG_ERROR);
    CHECK(PARSE(&c, "connect", "192.0.2.3", CODE) == CONFIG_ERROR);
    CHECK(PARSE(&c, "connect", "192.0.2.3:70000", CODE) == CONFIG_ERROR);
    CHECK(PARSE(&c, "connect", "192.0.2.3:-1", CODE) == CONFIG_ERROR);
    CHECK(PARSE(&c, "connect", RELAY, "R8F2-K7QM") == CONFIG_ERROR);
    CHECK(PARSE(&c, "host", "--address", "10.77.0.1") == CONFIG_ERROR);
    CHECK(PARSE(&c, "host", "--address", "10.77.0.1/33") == CONFIG_ERROR);
    CHECK(PARSE(&c, "host", "--address", "10.77.0.300/24") == CONFIG_ERROR);
    CHECK(PARSE(&c, "host", "--tun", "a-name-that-is-too-long") == CONFIG_ERROR);
    CHECK(PARSE(&c, "host", "--allow", "00") == CONFIG_ERROR);

    CHECK(PARSE(&c, "connect", "localhost:4000", CODE) == CONFIG_OK);
    CHECK(c.relay.sin_addr.s_addr == inet_addr("127.0.0.1"));
    CHECK(strcmp(c.relay_name, "localhost:4000") == 0);
    CHECK(PARSE(&c, "connect", "a b:4000", CODE) == CONFIG_ERROR);
    CHECK(PARSE(&c, "connect", ":4000", CODE) == CONFIG_ERROR);
    CHECK(PARSE(&c, "status", "--events") == CONFIG_OK);
    CHECK(c.command == COMMAND_STATUS && c.events);
    CHECK(PARSE(&c, "host", "--test", "--peer-address", "10.0.0.9") == CONFIG_OK);
    CHECK(c.test_traffic && c.peer_address.s_addr == inet_addr("10.0.0.9"));

    CHECK(PARSE(&c, "host", "--address", "8.8.8.8/24") == CONFIG_ERROR);
    CHECK(PARSE(&c, "host", "--address", "10.0.0.1/8") == CONFIG_ERROR);
    CHECK(PARSE(&c, "host", "--address", "192.168.7.1/24") == CONFIG_OK);
    CHECK(PARSE(&c, "host", "--address", "172.31.0.1/16") == CONFIG_OK);
    CHECK(PARSE(&c, "host", "--address", "172.32.0.1/16") == CONFIG_ERROR);
    CHECK(PARSE(&c, "host", "--address", "100.100.0.1/16") == CONFIG_OK);

    CHECK(PARSE(&c, "host", "--route", "192.168.1.50", "--route", "10.5.7.9/24") == CONFIG_OK);
    CHECK(c.route_count == 2 && c.routes[0].prefix == 32 && c.routes[1].prefix == 24);
    CHECK(c.routes[1].network.s_addr == inet_addr("10.5.7.0"));
    CHECK(PARSE(&c, "connect", "--route", "8.8.8.8") == CONFIG_ERROR);
    CHECK(PARSE(&c, "host", "--route", "10.77.0.1:22", "--route", "192.168.1.0/24:22+3389") ==
          CONFIG_OK);
    CHECK(c.routes[0].port_count == 1 && c.routes[0].ports[0] == 22);
    CHECK(c.routes[1].prefix == 24 && c.routes[1].port_count == 2 && c.routes[1].ports[1] == 3389);
    CHECK(PARSE(&c, "host", "--route", "192.168.1.5:") == CONFIG_ERROR);
    CHECK(PARSE(&c, "host", "--route", "192.168.1.5:0") == CONFIG_ERROR);
    CHECK(PARSE(&c, "host", "--route", "192.168.1.5:65536") == CONFIG_ERROR);
    CHECK(PARSE(&c, "host", "--route", "192.168.1.5:22+") == CONFIG_ERROR);
    CHECK(PARSE(&c, "host", "--route", "192.168.1.5:1+2+3+4+5+6+7+8+9") == CONFIG_ERROR);
    CHECK(PARSE(&c, "networks", "10.77.0.1/32:22,192.168.1.50/32:80+443") == CONFIG_OK);
    CHECK(PARSE(&c, "connect", "--route", "10.0.0.0/8") == CONFIG_ERROR);
    CHECK(PARSE(&c, "connect", "--route", "192.168.1.0/x") == CONFIG_ERROR);

    CHECK(PARSE(&c, "label") == CONFIG_OK && c.command == COMMAND_LABEL && c.label[0] == '\0');
    CHECK(PARSE(&c, "label", "4e4153") == CONFIG_OK && strcmp(c.label, "4e4153") == 0);
    CHECK(PARSE(&c, "label", "none") == CONFIG_OK);
    CHECK(PARSE(&c, "label", "4e415") == CONFIG_ERROR);
    CHECK(PARSE(&c, "label", "NAS") == CONFIG_ERROR);
    CHECK(PARSE(&c, "networks") == CONFIG_OK);
    CHECK(c.command == COMMAND_NETWORKS && c.networks[0] == '\0');
    CHECK(PARSE(&c, "networks", "none") == CONFIG_OK && strcmp(c.networks, "none") == 0);
    CHECK(PARSE(&c, "networks", "192.168.1.50/32,10.1.0.0/16") == CONFIG_OK);
    CHECK(PARSE(&c, "networks", "8.8.8.8") == CONFIG_ERROR);
    CHECK(PARSE(&c, "networks", "192.168.1.50,") == CONFIG_ERROR);
    CHECK(PARSE(&c, "networks", "") == CONFIG_ERROR);

    CHECK(PARSE(&c, "password") == CONFIG_OK && c.command == COMMAND_PASSWORD);
    CHECK(PARSE(&c, "password", "secret") == CONFIG_ERROR);

    return TEST_RESULT();
}
