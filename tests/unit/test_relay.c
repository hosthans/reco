#include "core/wire/control.h"
#include "core/wire/packet.h"
#include "reco/reco.h"
#include "relay/relay.h"
#include "test.h"

#include <string.h>

static void test_forwarding(void) {
    struct relay relay = {0};
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(1000)};
    struct sockaddr_in b = {.sin_family = AF_INET, .sin_port = htons(2000)};
    struct sockaddr_in stranger = {.sin_family = AF_INET, .sin_port = htons(3000)};
    uint8_t client_key[RELAY_KEY_SIZE] = {1};
    uint8_t host_key[RELAY_KEY_SIZE] = {2};

    struct relay_endpoint *client = relay_register(&relay, client_key, &a, 1);
    struct relay_endpoint *host = relay_register(&relay, host_key, &b, 2);
    struct relay_channel *channel = relay_open_channel(&relay, client, host);
    CHECK(channel != NULL);
    if (channel == NULL) {
        return;
    }

    uint8_t packet[PACKET_DATA_MIN_SIZE] = {0};
    struct packet_header header = {.type = PACKET_DATA, .channel = channel->id};
    CHECK(packet_write_header(&header, packet, sizeof packet) == RECO_OK);

    struct relay_output out = {0};
    CHECK(relay_handle(&relay, packet, sizeof packet, &a, &out) == 1); // client to host
    CHECK(out.to.sin_port == b.sin_port);
    CHECK(out.len == sizeof packet);
    CHECK(memcmp(out.data, packet, sizeof packet) == 0);

    CHECK(relay_handle(&relay, packet, sizeof packet, &b, &out) == 1); // host to client
    CHECK(out.to.sin_port == a.sin_port);

    CHECK(relay_handle(&relay, packet, sizeof packet, &stranger, &out) == 0);
    CHECK(relay_handle(&relay, packet, sizeof packet - 1, &a, &out) == 0); // too short

    header.channel = channel->id == UINT32_MAX ? 1 : channel->id + 1; // unknown channel
    CHECK(packet_write_header(&header, packet, sizeof packet) == RECO_OK);
    CHECK(relay_handle(&relay, packet, sizeof packet, &a, &out) == 0);
}

static void test_register_init(void) {
    struct relay relay = {0};
    struct sockaddr_in from = {.sin_family = AF_INET, .sin_port = htons(1000)};

    // without encryption: header, then the public key at offset 32 of the body
    uint8_t packet[PACKET_INIT_SIZE] = {0};
    struct packet_header header = {.type = PACKET_REGISTER_INIT, .key_id = 0x1234};
    CHECK(packet_write_header(&header, packet, sizeof packet) == RECO_OK);
    uint8_t *key = packet + PACKET_HEADER_SIZE + 32;
    memset(key, 5, RELAY_KEY_SIZE);

    struct relay_output out = {0};
    CHECK(relay_handle(&relay, packet, sizeof packet, &from, &out) == 1);
    CHECK(out.to.sin_port == from.sin_port);
    CHECK(out.len == PACKET_REPLY_SIZE);

    struct packet_header reply;
    CHECK(packet_parse(out.data, out.len, &reply) == RECO_OK);
    CHECK(reply.type == PACKET_REGISTER_REPLY);
    CHECK(reply.key_id == 0x1234);

    struct relay_endpoint *endpoint = relay_find(&relay, key);
    CHECK(endpoint != NULL);
    CHECK(relay_find_address(&relay, &from, 0x1234) == endpoint);

    // wrong size: dropped
    CHECK(relay_handle(&relay, packet, sizeof packet - 1, &from, &out) == 0);

    // full table: no reply
    for (int i = 1; i < RELAY_MAX_ENDPOINTS; i++) {
        memset(key, 5 + i, RELAY_KEY_SIZE);
        CHECK(relay_handle(&relay, packet, sizeof packet, &from, &out) == 1);
    }
    memset(key, 5 + RELAY_MAX_ENDPOINTS, RELAY_KEY_SIZE);
    CHECK(relay_handle(&relay, packet, sizeof packet, &from, &out) == 0);
}

// builds a control packet without encryption: header, message, empty tag
static void make_control(uint8_t *packet, uint16_t key_id, const struct control_message *message) {
    struct packet_header header = {.type = PACKET_CONTROL, .key_id = key_id};
    memset(packet, 0, PACKET_CONTROL_SIZE);
    CHECK(packet_write_header(&header, packet, PACKET_CONTROL_SIZE) == RECO_OK);
    CHECK(control_write(message, packet + PACKET_HEADER_SIZE, CONTROL_SIZE) == RECO_OK);
}

static struct control_message read_control(const struct relay_output *out, uint16_t key_id) {
    struct packet_header header = {0};
    struct control_message message = {0};
    CHECK(out->len == PACKET_CONTROL_SIZE);
    CHECK(packet_parse(out->data, out->len, &header) == RECO_OK);
    CHECK(header.type == PACKET_CONTROL);
    CHECK(header.key_id == key_id);
    CHECK(control_parse(out->data + PACKET_HEADER_SIZE, CONTROL_SIZE, &message) == RECO_OK);
    return message;
}

static void test_control_messages(void) {
    struct relay relay = {0};
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(1000)};
    struct sockaddr_in b = {.sin_family = AF_INET, .sin_port = htons(2000)};
    uint8_t client_key[RELAY_KEY_SIZE] = {1};
    uint8_t host_key[RELAY_KEY_SIZE] = {2};
    uint8_t packet[PACKET_CONTROL_SIZE];
    struct relay_output out[RELAY_MAX_OUTPUTS] = {0};

    CHECK(relay_register(&relay, client_key, &a, 11) != NULL);

    // ping
    struct control_message ping = {.kind = CONTROL_PING};
    make_control(packet, 11, &ping);
    CHECK(relay_handle(&relay, packet, sizeof packet, &a, out) == 1);
    CHECK(out[0].to.sin_port == a.sin_port);
    CHECK(read_control(&out[0], 11).kind == CONTROL_PONG);
    CHECK(relay_handle(&relay, packet, sizeof packet, &b, out) == 0); // unknown sender

    // open while the host is not registered
    struct control_message open = {.kind = CONTROL_OPEN};
    memcpy(open.public_key, host_key, RELAY_KEY_SIZE);
    make_control(packet, 11, &open);
    CHECK(relay_handle(&relay, packet, sizeof packet, &a, out) == 1);
    struct control_message closed = read_control(&out[0], 11);
    CHECK(closed.kind == CONTROL_CLOSED);
    CHECK(closed.reason == CONTROL_REASON_ENDPOINT_NOT_REGISTERED);
    CHECK(closed.channel == 0);
    CHECK(memcmp(closed.public_key, host_key, RELAY_KEY_SIZE) == 0);

    // open with a registered host: Opened to both sides
    CHECK(relay_register(&relay, host_key, &b, 22) != NULL);
    CHECK(relay_handle(&relay, packet, sizeof packet, &a, out) == 2);
    CHECK(out[0].to.sin_port == a.sin_port);
    CHECK(out[1].to.sin_port == b.sin_port);
    struct control_message to_client = read_control(&out[0], 11);
    struct control_message to_host = read_control(&out[1], 22);
    CHECK(to_client.kind == CONTROL_OPENED && to_host.kind == CONTROL_OPENED);
    CHECK(to_client.channel != 0 && to_client.channel == to_host.channel);
    CHECK(memcmp(to_client.public_key, host_key, RELAY_KEY_SIZE) == 0);
    CHECK(memcmp(to_host.public_key, client_key, RELAY_KEY_SIZE) == 0);

    // open again: same channel
    CHECK(relay_handle(&relay, packet, sizeof packet, &a, out) == 2);
    CHECK(read_control(&out[0], 11).channel == to_client.channel);
}

int main(void) {
    struct relay relay = {0};
    struct sockaddr_in first = {.sin_family = AF_INET, .sin_port = htons(1000)};
    struct sockaddr_in second = {.sin_family = AF_INET, .sin_port = htons(2000)};
    uint8_t key[RELAY_KEY_SIZE];

    // empty relay
    memset(key, 1, sizeof key);
    CHECK(relay_find(&relay, key) == NULL);

    // new entry
    struct relay_endpoint *endpoint = relay_register(&relay, key, &first, 7);
    CHECK(endpoint != NULL);
    CHECK(relay_find(&relay, key) == endpoint);

    // same key again: same entry, new values
    CHECK(relay_register(&relay, key, &second, 8) == endpoint);
    CHECK(endpoint->address.sin_port == htons(2000));
    CHECK(endpoint->key_id == 8);

    // fill the remaining entries
    for (int i = 2; i <= RELAY_MAX_ENDPOINTS; i++) {
        memset(key, i, sizeof key);
        CHECK(relay_register(&relay, key, &first, 1) != NULL);
    }

    // full table: unknown key is rejected, known key can still be updated
    memset(key, RELAY_MAX_ENDPOINTS + 1, sizeof key);
    CHECK(relay_register(&relay, key, &first, 1) == NULL);
    memset(key, 1, sizeof key);
    CHECK(relay_register(&relay, key, &first, 9) == endpoint);

    // find by address
    CHECK(relay_find_address(&relay, &first, 9) == endpoint);
    CHECK(relay_find_address(&relay, &second, 9) == NULL); // wrong port
    CHECK(relay_find_address(&relay, &first, 99) == NULL); // wrong key id

    // channels
    CHECK(reco_init() == RECO_OK); // needed for random numbers
    CHECK(relay_find_channel(&relay, 0) == NULL);

    memset(key, 2, sizeof key);
    struct relay_endpoint *host = relay_find(&relay, key);
    struct relay_channel *channel = relay_open_channel(&relay, endpoint, host);
    CHECK(channel != NULL);
    if (channel == NULL) {
        return TEST_RESULT();
    }
    CHECK(channel->id != 0);
    CHECK(channel->client == endpoint);
    CHECK(channel->host == host);
    CHECK(relay_find_channel(&relay, channel->id) == channel);
    CHECK(relay_open_channel(&relay, endpoint, host) == channel); // one channel per pair

    // fill the remaining channels with other pairs
    for (int i = 1; i < RELAY_MAX_CHANNELS; i++) {
        struct relay_channel *other = relay_open_channel(&relay, host, &relay.endpoints[i]);
        CHECK(other != NULL && other != channel);
    }

    // full table: new pair is rejected, existing pair is still found
    CHECK(relay_open_channel(&relay, &relay.endpoints[2], &relay.endpoints[3]) == NULL);
    CHECK(relay_open_channel(&relay, endpoint, host) == channel);

    test_forwarding();
    test_register_init();
    test_control_messages();

    return TEST_RESULT();
}
