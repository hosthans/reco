#include "../src/app/config.h"
#include "test.h"

#include <arpa/inet.h>
#include <string.h>

#define PARSE(config, ...)                                                                         \
    config_parse((int)(sizeof((char *[]){"reco", __VA_ARGS__}) / sizeof(char *)),                  \
                 (char *[]){"reco", __VA_ARGS__, NULL}, config)

int main(void) {
    struct tunnel_config c;

    CHECK(PARSE(&c, "--address", "10.77.0.1/24") == CONFIG_OK);
    CHECK(c.address.s_addr == inet_addr("10.77.0.1"));
    CHECK(c.prefix == 24);
    CHECK(c.mtu == 1280);
    CHECK(c.listen_port == 51820);
    CHECK(!c.has_peer);
    CHECK(strcmp(c.tun_name, "reco0") == 0);

    CHECK(PARSE(&c, "--address", "10.77.0.2/24", "--peer", "192.0.2.1:4000", "--listen", "0",
                "--tun", "test1", "--mtu", "1400") == CONFIG_OK);
    CHECK(c.has_peer);
    CHECK(c.peer.sin_addr.s_addr == inet_addr("192.0.2.1"));
    CHECK(ntohs(c.peer.sin_port) == 4000);
    CHECK(c.listen_port == 0);
    CHECK(c.mtu == 1400);
    CHECK(strcmp(c.tun_name, "test1") == 0);

    CHECK(PARSE(&c, "--help") == CONFIG_HELP);

    fputs("(the following error messages are expected)\n", stderr);
    CHECK(PARSE(&c, "--listen", "1") == CONFIG_ERROR); /* address missing */
    CHECK(PARSE(&c, "--address", "10.77.0.1") == CONFIG_ERROR);
    CHECK(PARSE(&c, "--address", "10.77.0.1/33") == CONFIG_ERROR);
    CHECK(PARSE(&c, "--address", "10.77.0.300/24") == CONFIG_ERROR);
    CHECK(PARSE(&c, "--address", "10.77.0.1/24", "--peer", "192.0.2.1:70000") == CONFIG_ERROR);
    CHECK(PARSE(&c, "--address", "10.77.0.1/24", "--peer", "192.0.2.1:-1") == CONFIG_ERROR);
    CHECK(PARSE(&c, "--address", "10.77.0.1/24", "--tun", "a-name-that-is-too-long") ==
          CONFIG_ERROR);
    CHECK(PARSE(&c, "--address", "10.77.0.1/24", "extra") == CONFIG_ERROR);

    return TEST_RESULT();
}
