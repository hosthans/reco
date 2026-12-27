#include "endpoint/config.h"
#include "test.h"

#include <arpa/inet.h>
#include <string.h>

#define PARSE(config, ...)                                                                         \
    config_parse((int)(sizeof((char *[]){"reco", __VA_ARGS__}) / sizeof(char *)),                  \
                 (char *[]){"reco", __VA_ARGS__, NULL}, config)

// the options that every endpoint needs
#define REQUIRED "--address", "10.77.0.1/24", "--relay", "192.0.2.3:4000", "--key", "1"

int main(void) {
    struct tunnel_config c;

    CHECK(PARSE(&c, REQUIRED) == CONFIG_OK);
    CHECK(c.address.s_addr == inet_addr("10.77.0.1"));
    CHECK(c.prefix == 24);
    CHECK(c.relay.sin_addr.s_addr == inet_addr("192.0.2.3"));
    CHECK(ntohs(c.relay.sin_port) == 4000);
    CHECK(c.key == 1);
    CHECK(c.connect == 0);
    CHECK(c.mtu == 1280);
    CHECK(c.listen_port == 51820);
    CHECK(strcmp(c.tun_name, "reco0") == 0);

    CHECK(PARSE(&c, REQUIRED, "--connect", "255", "--listen", "0", "--tun", "test1", "--mtu",
                "1400") == CONFIG_OK);
    CHECK(c.connect == 255);
    CHECK(c.listen_port == 0);
    CHECK(c.mtu == 1400);
    CHECK(strcmp(c.tun_name, "test1") == 0);

    CHECK(PARSE(&c, "--help") == CONFIG_HELP);

    fputs("(the following error messages are expected)\n", stderr);
    CHECK(PARSE(&c, "--relay", "192.0.2.3:4000", "--key", "1") == CONFIG_ERROR);
    CHECK(PARSE(&c, "--address", "10.77.0.1/24", "--key", "1") == CONFIG_ERROR);
    CHECK(PARSE(&c, "--address", "10.77.0.1/24", "--relay", "192.0.2.3:4000") == CONFIG_ERROR);
    CHECK(PARSE(&c, "--address", "10.77.0.1") == CONFIG_ERROR);
    CHECK(PARSE(&c, "--address", "10.77.0.1/33") == CONFIG_ERROR);
    CHECK(PARSE(&c, "--address", "10.77.0.300/24") == CONFIG_ERROR);
    CHECK(PARSE(&c, REQUIRED, "--relay", "192.0.2.3:70000") == CONFIG_ERROR);
    CHECK(PARSE(&c, REQUIRED, "--relay", "192.0.2.3:-1") == CONFIG_ERROR);
    CHECK(PARSE(&c, REQUIRED, "--key", "0") == CONFIG_ERROR);
    CHECK(PARSE(&c, REQUIRED, "--connect", "256") == CONFIG_ERROR);
    CHECK(PARSE(&c, REQUIRED, "--peer", "192.0.2.1:4000") == CONFIG_ERROR);
    CHECK(PARSE(&c, REQUIRED, "--tun", "a-name-that-is-too-long") == CONFIG_ERROR);
    CHECK(PARSE(&c, REQUIRED, "extra") == CONFIG_ERROR);

    return TEST_RESULT();
}
