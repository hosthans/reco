#include "core/wire/control.h"
#include "relay/relay.h"

#include <arpa/inet.h>
#include <sodium.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static struct sockaddr_in address(unsigned who) {
    struct sockaddr_in result = {.sin_family = AF_INET, .sin_port = htons((uint16_t)(1 + who))};
    result.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return result;
}

static void set_up(struct relay *relay, struct session *senders) {
    memset(relay, 0, sizeof *relay);
    relay->identity.secret_key[0] = 1;
    (void)noise_public_key(relay->identity.secret_key, relay->identity.public_key);
    struct code code = {.ticket = 1, .secret = "00000000"};
    relay_invite(relay, &code, 1000000);
    uint8_t keys[2][RELAY_KEY_SIZE] = {{1}, {2}};
    (void)relay_add_member(relay, keys[0], false);
    (void)relay_add_member(relay, keys[1], true);
    (void)relay_allow_pair(relay, keys[0], keys[1]);
    for (unsigned who = 0; who < 2; who++) {
        struct noise_keys ours = {.send = {(uint8_t)(3 + who)}, .receive = {(uint8_t)(5 + who)}};
        struct noise_keys theirs = {.send = {(uint8_t)(5 + who)}, .receive = {(uint8_t)(3 + who)}};
        struct relay_endpoint *endpoint = relay_register(relay, keys[who]);
        endpoint->reachable = true;
        endpoint->address = address(who);
        endpoint->last_seen = 1000;
        session_start(&endpoint->current, &ours, (uint16_t)(1 + who), 0, 1000);
        endpoint->current.type = PACKET_CONTROL;
        session_start(&senders[who], &theirs, (uint16_t)(1 + who), 0, 1000);
        senders[who].type = PACKET_CONTROL;
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static struct relay relay;
    struct session senders[2];
    if (sodium_init() < 0) {
        return 0;
    }
    set_up(&relay, senders);
    uint64_t now = 1000;
    while (size >= 2) {
        uint8_t mode = data[0];
        size_t len = data[1];
        data += 2;
        size -= 2;
        len = len < size ? len : size;
        unsigned who = mode & 1u;
        struct sockaddr_in from = address(who);
        struct relay_output out[RELAY_MAX_CHANNELS];
        if ((mode & 2u) != 0) {
            uint8_t plain[CONTROL_SIZE] = {0};
            uint8_t packet[PACKET_CONTROL_SIZE];
            size_t packet_len = 0;
            memcpy(plain, data, len < sizeof plain ? len : sizeof plain);
            if (session_seal(&senders[who], plain, sizeof plain, packet, sizeof packet,
                             &packet_len) == RECO_OK) {
                (void)relay_handle(&relay, packet, packet_len, &from, now, out);
            }
        } else {
            (void)relay_handle(&relay, data, len, &from, now, out);
        }
        now += (uint64_t)(mode >> 2) * 1000;
        (void)relay_expire(&relay, now, out);
        data += len;
        size -= len;
    }
    return 0;
}
