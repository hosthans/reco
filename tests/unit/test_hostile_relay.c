#include "world.h"

#include "core/wire/bytes.h"
#include "core/wire/control.h"

#include <string.h>

static uint8_t changed_type;
static size_t changed_byte;

static void change_one_byte(struct world *world, struct relay_output *packet) {
    (void)world;
    if (packet->data[0] == changed_type) {
        packet->data[changed_byte % packet->len] ^= 1;
    }
}

static size_t inject(struct world *world, struct endpoint *to, const uint8_t *data, size_t len,
                     struct endpoint_output *answer) {
    return endpoint_handle(to, data, len, &world->relay_address, world->now, answer);
}

static void connect_pair(struct world *world) {
    *world = make_world(CLIENT_SEED, 0);
    run(world, 2000);
    CHECK(world->client.current.active);
    CHECK(world->host.current.active);
    CHECK(world->client.answers > 0);
    world->queue.count = 0;
}

static void test_changed_packets(uint8_t type, size_t len) {
    for (size_t i = 0; i < len; i++) {
        struct world world = make_world(CLIENT_SEED, 0);
        changed_type = type;
        changed_byte = i;
        world.tamper = change_one_byte;
        run(&world, 1500);
        CHECK(world.client.answers == 0);
        CHECK(world.readable == 0);
        if (type == PACKET_TUNNEL_INIT) {
            CHECK(!world.host.next.active && !world.host.current.active);
        }
        if (type == PACKET_TUNNEL_REPLY) {
            CHECK(!world.client.current.active);
        }
    }
}

static size_t make_init(struct world *world, const struct noise_keypair *identity,
                        uint64_t timestamp, uint8_t *packet) {
    uint8_t prologue[12] = {'r', 'e', 'c', 'o', PACKET_VERSION, 2};
    write_u16(prologue + 6, 77);
    write_u32(prologue + 8, world->host.channel);
    uint8_t payload[8];
    write_u64(payload, timestamp);
    struct packet_header header = {
        .type = PACKET_TUNNEL_INIT, .key_id = 77, .channel = world->host.channel};
    struct noise_handshake handshake;
    memset(packet, 0, PACKET_INIT_SIZE);
    CHECK(packet_write_header(&header, packet, PACKET_INIT_SIZE) == RECO_OK);
    CHECK(noise_start_initiator(&handshake, identity, world->host.identity.public_key, prologue,
                                sizeof prologue) == RECO_OK);
    CHECK(noise_write_init(&handshake, payload, sizeof payload, packet + PACKET_HEADER_SIZE,
                           PACKET_INIT_SIZE - PACKET_HEADER_SIZE) == RECO_OK);
    return PACKET_INIT_SIZE;
}

static void test_relay_uses_its_own_key_against_the_host(void) {
    struct world world;
    connect_pair(&world);
    struct noise_keypair relay_key = keypair(STRANGER_SEED);
    uint8_t packet[PACKET_INIT_SIZE];
    struct endpoint_output answer;
    size_t len = make_init(&world, &relay_key, UINT64_C(1) << 50, packet);
    CHECK(inject(&world, &world.host, packet, len, &answer) == 0);
    CHECK(!world.host.next.active);
}

static void test_relay_claims_the_public_key_of_the_client(void) {
    struct world world;
    connect_pair(&world);
    struct noise_keypair forged = keypair(STRANGER_SEED);
    memcpy(forged.public_key, world.client.identity.public_key, NOISE_KEY_SIZE);
    uint8_t packet[PACKET_INIT_SIZE];
    struct endpoint_output answer;
    size_t len = make_init(&world, &forged, UINT64_C(1) << 50, packet);
    CHECK(inject(&world, &world.host, packet, len, &answer) == 0);
    CHECK(!world.host.next.active);
}

static void test_relay_cannot_read_the_init(void) {
    struct world world;
    connect_pair(&world);
    struct noise_keypair relay_key = keypair(STRANGER_SEED);
    struct noise_handshake handshake;
    uint8_t prologue[12] = {'r', 'e', 'c', 'o', PACKET_VERSION, 2};
    const uint8_t *init = world.recorded[PACKET_TUNNEL_INIT].data;
    memcpy(prologue + 6, init + 2, 2);
    memcpy(prologue + 8, init + 4, 4);
    uint8_t payload[8];
    CHECK(noise_start_responder(&handshake, &relay_key, prologue, sizeof prologue) == RECO_OK);
    CHECK(noise_read_init(&handshake, init + PACKET_HEADER_SIZE,
                          PACKET_INIT_SIZE - PACKET_HEADER_SIZE, payload,
                          sizeof payload) == RECO_ERR_MALFORMED);
}

static void test_repeated_packets(void) {
    struct world world;
    connect_pair(&world);
    struct endpoint_output answer;
    const struct relay_output *init = &world.recorded[PACKET_TUNNEL_INIT];
    const struct relay_output *reply = &world.recorded[PACKET_TUNNEL_REPLY];
    const struct relay_output *data = &world.recorded[PACKET_DATA];
    CHECK(inject(&world, &world.host, init->data, init->len, &answer) == 0);
    CHECK(!world.host.next.active);
    CHECK(inject(&world, &world.client, reply->data, reply->len, &answer) == 0);
    CHECK(inject(&world, &world.host, data->data, data->len, &answer) == 0);
}

static void test_reflected_packets(void) {
    struct world world;
    connect_pair(&world);
    struct endpoint_output answer;
    const struct relay_output *init = &world.recorded[PACKET_TUNNEL_INIT];
    const struct relay_output *reply = &world.recorded[PACKET_TUNNEL_REPLY];
    const struct relay_output *data = &world.recorded[PACKET_DATA];
    CHECK(inject(&world, &world.client, init->data, init->len, &answer) == 0);
    CHECK(inject(&world, &world.host, reply->data, reply->len, &answer) == 0);
    unsigned answers = world.client.answers;
    CHECK(inject(&world, &world.client, data->data, data->len, &answer) == 0);
    CHECK(world.client.answers == answers);
}

static void test_old_init_after_restart_of_the_host(void) {
    struct world world;
    connect_pair(&world);
    struct endpoint_output answer;
    const struct relay_output *init = &world.recorded[PACKET_TUNNEL_INIT];
    session_wipe(&world.host.current);
    world.host.timestamp_seen = 0;
    CHECK(inject(&world, &world.host, init->data, init->len, &answer) == 1);
    CHECK(!world.host.current.active);
    const struct relay_output *data = &world.recorded[PACKET_DATA];
    CHECK(inject(&world, &world.host, data->data, data->len, &answer) == 0);
    CHECK(!world.host.current.active);
}

static struct relay_output control_from_relay(struct world *world, const struct endpoint *to,
                                              const struct control_message *message) {
    struct relay_output out = {0};
    struct relay_endpoint *known = relay_find(&world->relay, to->identity.public_key);
    uint8_t plain[CONTROL_SIZE];
    CHECK(known != NULL);
    CHECK(control_write(message, plain, sizeof plain) == RECO_OK);
    CHECK(session_seal(&known->current, plain, sizeof plain, out.data, sizeof out.data, &out.len) ==
          RECO_OK);
    return out;
}

static void test_opened_with_another_key(void) {
    struct world world;
    connect_pair(&world);
    struct control_message opened = {.kind = CONTROL_OPENED, .channel = 1234};
    memcpy(opened.public_key, keypair(STRANGER_SEED).public_key, NOISE_KEY_SIZE);
    struct relay_output packet = control_from_relay(&world, &world.client, &opened);
    struct endpoint_output answer;
    uint32_t channel = world.client.channel;
    CHECK(inject(&world, &world.client, packet.data, packet.len, &answer) == 0);
    CHECK(world.client.channel == channel);
    CHECK(world.client.current.active);
}

static void test_forged_closed_only_interrupts(void) {
    struct world world;
    connect_pair(&world);
    struct control_message closed = {.kind = CONTROL_CLOSED,
                                     .reason = CONTROL_REASON_ENDPOINT_FORGOTTEN,
                                     .channel = world.client.channel};
    memcpy(closed.public_key, world.client.peer, NOISE_KEY_SIZE);
    struct relay_output packet = control_from_relay(&world, &world.client, &closed);
    struct endpoint_output answer;
    CHECK(inject(&world, &world.client, packet.data, packet.len, &answer) == 0);
    CHECK(!world.client.current.active);
    CHECK(world.client.channel == 0);
    run(&world, 10000);
    CHECK(world.client.current.active);
    CHECK(world.readable == 0);
}

static void test_path_attacker_cannot_use_recorded_packets(void) {
    struct world world;
    connect_pair(&world);
    struct sockaddr_in attacker = address(9);
    struct relay_output out[RELAY_MAX_OUTPUTS];
    struct relay_endpoint *client = relay_find(&world.relay, world.client.identity.public_key);
    CHECK(client != NULL);
    CHECK(world.first_init.len == PACKET_INIT_SIZE);
    CHECK(world.last_control.len == PACKET_CONTROL_SIZE);

    CHECK(relay_handle(&world.relay, world.first_init.data, world.first_init.len, &attacker,
                       world.now, out) == 0);
    CHECK(relay_handle(&world.relay, world.last_control.data, world.last_control.len, &attacker,
                       world.now, out) == 0);
    CHECK(client->address.sin_port == world.client_address.sin_port);
}

static void test_wrong_relay_key(void) {
    struct world world = make_world(CLIENT_SEED, 0);
    memcpy(world.client.relay_key, keypair(STRANGER_SEED).public_key, NOISE_KEY_SIZE);
    run(&world, 15000);
    CHECK(world.client.state == ENDPOINT_REGISTERING);
    CHECK(relay_find(&world.relay, world.client.identity.public_key) == NULL);
}

int main(void) {
    CHECK(reco_init() == RECO_OK);
    test_changed_packets(PACKET_TUNNEL_INIT, PACKET_INIT_SIZE);
    test_changed_packets(PACKET_TUNNEL_REPLY, PACKET_REPLY_SIZE);
    test_changed_packets(PACKET_DATA, PACKET_DATA_MIN_SIZE + 64);
    test_relay_uses_its_own_key_against_the_host();
    test_relay_claims_the_public_key_of_the_client();
    test_relay_cannot_read_the_init();
    test_repeated_packets();
    test_reflected_packets();
    test_old_init_after_restart_of_the_host();
    test_opened_with_another_key();
    test_forged_closed_only_interrupts();
    test_path_attacker_cannot_use_recorded_packets();
    test_wrong_relay_key();
    return TEST_RESULT();
}
