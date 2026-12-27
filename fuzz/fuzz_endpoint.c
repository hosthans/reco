#include "core/wire/control.h"
#include "endpoint/handler.h"

#include <arpa/inet.h>
#include <sodium.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (sodium_init() < 0 || size < 1) {
        return 0;
    }
    static struct endpoint endpoint;
    memset(&endpoint, 0, sizeof endpoint);
    endpoint.relay.sin_family = AF_INET;
    endpoint.relay.sin_port = htons(1);
    endpoint.identity.secret_key[0] = 1;
    (void)noise_public_key(endpoint.identity.secret_key, endpoint.identity.public_key);
    endpoint.peer[0] = 9;
    endpoint.client = (data[0] & 1) != 0;
    endpoint.tunnel = (data[0] & 8) != 0;
    endpoint.pairing.ask = (data[0] & 16) != 0;
    endpoint.routes[0] = (struct route){.network.s_addr = 0, .prefix = 16};
    endpoint.route_count = (data[0] & 32) != 0;
    struct code code = {.ticket = 1, .secret = "00000000"};
    if ((data[0] & 2) != 0) {
        endpoint_start_pair(&endpoint, &code);
    } else {
        endpoint.state = ENDPOINT_REGISTERED;
        endpoint.pairing.offering = (data[0] & 4) != 0;
    }

    struct noise_keys ours = {.send = {3}, .receive = {4}};
    struct noise_keys theirs = {.send = {4}, .receive = {3}};
    struct session relay;
    struct session peer;
    session_start(&endpoint.hop, &ours, 1, 0, 1000);
    endpoint.hop.type = PACKET_CONTROL;
    session_start(&relay, &theirs, 1, 0, 1000);
    relay.type = PACKET_CONTROL;
    memset(&peer, 0, sizeof peer);
    data++;
    size--;

    uint64_t now = 1000;
    while (size >= 2) {
        uint8_t mode = data[0];
        size_t len = data[1];
        data += 2;
        size -= 2;
        len = len < size ? len : size;
        uint8_t packet[PACKET_DATA_MAX_SIZE];
        size_t packet_len = len;
        memcpy(packet, data, len);
        if ((mode & 3u) == 1) {
            uint8_t plain[CONTROL_SIZE] = {0};
            memcpy(plain, data, len < sizeof plain ? len : sizeof plain);
            if (session_seal(&relay, plain, sizeof plain, packet, sizeof packet, &packet_len) !=
                RECO_OK) {
                packet_len = 0;
            }
        } else if ((mode & 3u) == 2) {
            if (!endpoint.current.active || endpoint.current.channel != endpoint.channel) {
                session_start(&endpoint.current, &ours, 2, endpoint.channel, now);
                session_start(&peer, &theirs, 2, endpoint.channel, now);
            }
            if (session_seal(&peer, data, len, packet, sizeof packet, &packet_len) != RECO_OK) {
                packet_len = 0;
            }
        }
        struct endpoint_output out;
        (void)endpoint_handle(&endpoint, packet, packet_len, &endpoint.relay, now, &out);
        (void)endpoint_tick(&endpoint, now, &out);
        (void)endpoint_next_tick(&endpoint);
        (void)endpoint_send_packet(&endpoint, data, len, now, &out);
        (void)endpoint_approve(&endpoint, (mode & 4) != 0, now, &out);
        endpoint.inbound_len = 0;
        now += (uint64_t)(mode >> 2) * 1000;
        data += len;
        size -= len;
    }
    endpoint_wipe(&endpoint);
    return 0;
}
