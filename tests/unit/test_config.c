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

    return TEST_RESULT();
}
