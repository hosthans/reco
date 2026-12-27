#include "world.h"

#include "core/wire/control.h"
#include "relay/store.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static struct world registered_world(void) {
    struct world world = make_world(CLIENT_SEED, 0);
    world.client.client = false;
    run(&world, 1000);
    CHECK(world.client.state == ENDPOINT_REGISTERED);
    CHECK(world.host.state == ENDPOINT_REGISTERED);
    return world;
}

static size_t send_message(struct world *world, struct endpoint *from,
                           const struct sockaddr_in *source, const struct control_message *message,
                           struct relay_output *out) {
    uint8_t plain[CONTROL_SIZE];
    uint8_t packet[PACKET_CONTROL_SIZE];
    size_t len = 0;
    CHECK(control_write(message, plain, sizeof plain) == RECO_OK);
    CHECK(session_seal(&from->hop, plain, sizeof plain, packet, sizeof packet, &len) == RECO_OK);
    return relay_handle(&world->relay, packet, len, source, world->now, out);
}

static struct control_message read_message(struct endpoint *to, const struct relay_output *out) {
    uint8_t plain[CONTROL_SIZE] = {0};
    size_t len = 0;
    struct control_message message = {0};
    CHECK(session_open(&to->hop, out->data, out->len, plain, sizeof plain, &len) == RECO_OK);
    CHECK(control_parse(plain, len, &message) == RECO_OK);
    return message;
}

static struct control_message about(uint8_t kind, const struct endpoint *other) {
    struct control_message message = {.kind = kind};
    memcpy(message.public_key, other->identity.public_key, RELAY_KEY_SIZE);
    return message;
}

static void test_only_members_register(void) {
    struct world world = make_world(CLIENT_SEED, 0);
    memset(world.relay.members, 0, sizeof world.relay.members);
    run(&world, 15000);
    CHECK(world.host.state == ENDPOINT_REGISTERING);
    CHECK(relay_find(&world.relay, world.host.identity.public_key) == NULL);
}

static void test_address_moves_only_with_new_packets(void) {
    struct world world = registered_world();
    struct relay_output out[RELAY_MAX_OUTPUTS];
    struct relay_endpoint *known = relay_find(&world.relay, world.client.identity.public_key);
    struct sockaddr_in moved = address(50);
    struct control_message ping = {.kind = CONTROL_PING};

    CHECK(send_message(&world, &world.client, &moved, &ping, out) == 1);
    CHECK(out[0].to.sin_port == moved.sin_port);
    CHECK(known->address.sin_port == moved.sin_port);
    CHECK(read_message(&world.client, &out[0]).kind == CONTROL_PONG);

    struct session copy = world.client.hop;
    CHECK(send_message(&world, &world.client, &world.client_address, &ping, out) == 1);
    world.client.hop = copy;
    CHECK(send_message(&world, &world.client, &moved, &ping, out) == 0);
    CHECK(known->address.sin_port == world.client_address.sin_port);
}

static void test_open_needs_an_allowed_pair_and_a_host(void) {
    struct world world = registered_world();
    struct relay_output out[RELAY_MAX_OUTPUTS];
    struct control_message open = about(CONTROL_OPEN, &world.host);

    memset(world.relay.pairs, 0, sizeof world.relay.pairs);
    CHECK(send_message(&world, &world.client, &world.client_address, &open, out) == 1);
    CHECK(read_message(&world.client, &out[0]).reason == CONTROL_REASON_PAIR_NOT_ALLOWED);

    CHECK(relay_allow_pair(&world.relay, world.host.identity.public_key,
                           world.client.identity.public_key));
    CHECK(send_message(&world, &world.client, &world.client_address, &open, out) == 1);
    CHECK(read_message(&world.client, &out[0]).reason == CONTROL_REASON_PAIR_NOT_ALLOWED);
    CHECK(relay_allow_pair(&world.relay, world.client.identity.public_key,
                           world.host.identity.public_key));
    CHECK(send_message(&world, &world.client, &world.client_address, &open, out) == 2);
    struct control_message opened = read_message(&world.client, &out[0]);
    struct control_message told = read_message(&world.host, &out[1]);
    CHECK(opened.kind == CONTROL_OPENED && told.kind == CONTROL_OPENED);
    CHECK(opened.channel != 0 && opened.channel == told.channel);
    CHECK(memcmp(opened.public_key, world.host.identity.public_key, RELAY_KEY_SIZE) == 0);
    CHECK(memcmp(told.public_key, world.client.identity.public_key, RELAY_KEY_SIZE) == 0);

    uint8_t data[PACKET_DATA_MIN_SIZE] = {0};
    struct packet_header header = {.type = PACKET_DATA, .channel = opened.channel};
    CHECK(packet_write_header(&header, data, sizeof data) == RECO_OK);
    struct sockaddr_in stranger = address(60);
    CHECK(relay_handle(&world.relay, data, sizeof data, &world.client_address, world.now, out) ==
          1);
    CHECK(out[0].to.sin_port == world.host_address.sin_port);
    CHECK(memcmp(out[0].data, data, sizeof data) == 0);
    CHECK(relay_handle(&world.relay, data, sizeof data, &stranger, world.now, out) == 0);

    struct control_message close_message = about(CONTROL_CLOSE, &world.client);
    close_message.channel = opened.channel;
    CHECK(send_message(&world, &world.host, &world.host_address, &close_message, out) == 2);
    CHECK(relay_find_channel(&world.relay, opened.channel) == NULL);
    CHECK(read_message(&world.client, &out[1]).reason == CONTROL_REASON_CLOSED_BY_PEER);

    memset(relay_find(&world.relay, world.host.identity.public_key), 0,
           sizeof(struct relay_endpoint));
    CHECK(send_message(&world, &world.client, &world.client_address, &open, out) == 1);
    CHECK(read_message(&world.client, &out[0]).reason == CONTROL_REASON_ENDPOINT_NOT_REGISTERED);
}

static size_t register_once(struct world *world, const struct sockaddr_in *source,
                            struct relay_output *out) {
    struct endpoint_output sent;
    world->host.state = ENDPOINT_REGISTERING;
    world->host.retry_at = 0;
    CHECK(endpoint_tick(&world->host, 1000, &sent) == 1);
    return relay_handle(&world->relay, sent.data, sent.len, source, 1000, out);
}

static void test_limit_for_register_inits(void) {
    struct world world = make_world(CLIENT_SEED, 0);
    struct relay_output out[RELAY_MAX_OUTPUTS];
    struct endpoint_output again;

    for (int i = 0; i < 3 * RELAY_INITS_TOTAL; i++) {
        uint8_t junk[PACKET_INIT_SIZE] = {0};
        struct packet_header header = {.type = PACKET_REGISTER_INIT, .key_id = 1};
        CHECK(packet_write_header(&header, junk, sizeof junk) == RECO_OK);
        struct sockaddr_in faked = address((uint16_t)(100 + i));
        size_t count = relay_handle(&world.relay, junk, sizeof junk, &faked, 1000, out);
        if (i >= RELAY_FREE_INITS) {
            CHECK(count == 1 && out[0].len == PACKET_HEADER_SIZE &&
                  out[0].data[0] == PACKET_COOKIE);
        }
    }

    CHECK(register_once(&world, &world.host_address, out) == 1);
    CHECK(out[0].data[0] == PACKET_COOKIE);
    CHECK(endpoint_handle(&world.host, out[0].data, out[0].len, &world.relay_address, 1000,
                          &again) == 1);
    CHECK(relay_handle(&world.relay, again.data, again.len, &world.host_address, 1000, out) == 1);
    CHECK(out[0].data[0] == PACKET_REGISTER_REPLY);

    unsigned answered = 1;
    for (int i = 0; i < 3 * RELAY_INITS_PER_SOURCE; i++) {
        answered += (unsigned)register_once(&world, &world.host_address, out);
    }
    CHECK(answered == RELAY_INITS_PER_SOURCE);

    struct sockaddr_in other = address(70);
    CHECK(register_once(&world, &other, out) == 1);
    CHECK(out[0].data[0] == PACKET_COOKIE);
}

static void test_one_host_cannot_fill_the_lists(void) {
    struct world world = registered_world();
    struct relay_output out[RELAY_MAX_OUTPUTS];
    for (uint8_t i = 0; i < 2 * RELAY_MAX_PAIRS; i++) {
        struct control_message allow = {.kind = CONTROL_ALLOW, .public_key = {i, 0xaa}};
        send_message(&world, &world.host, &world.host_address, &allow, out);
    }
    size_t pairs = 0;
    size_t members = 0;
    for (size_t i = 0; i < RELAY_MAX_PAIRS; i++) {
        pairs += world.relay.pairs[i].used ? 1u : 0u;
    }
    for (size_t i = 0; i < RELAY_MAX_MEMBERS; i++) {
        members += world.relay.members[i].used ? 1u : 0u;
    }
    CHECK(pairs == RELAY_MAX_PAIRS_PER_HOST);
    CHECK(members == 2 + RELAY_MAX_PAIRS_PER_HOST - 1);
}

static void test_old_keys_are_deleted(void) {
    struct world world = registered_world();
    struct relay_output out[RELAY_MAX_CHANNELS];
    struct relay_endpoint *known = relay_find(&world.relay, world.client.identity.public_key);
    known->last_seen = world.now + RELAY_KEY_LIFETIME_MS;
    CHECK(relay_expire(&world.relay, world.now + RELAY_KEY_LIFETIME_MS, out) == 0);
    CHECK(!known->current.active);
    CHECK(!known->reachable);
}

static int load(struct relay *relay, const char *path, const char *content) {
    FILE *file = fopen(path, "w");
    CHECK(file != NULL);
    fputs(content, file);
    fclose(file);
    CHECK(chmod(path, 0600) == 0);
    memset(relay, 0, sizeof *relay);
    return store_load(relay, path);
}

#define A "0101010101010101010101010101010101010101010101010101010101010101"
#define B "0202020202020202020202020202020202020202020202020202020202020202"

static void test_list_file(void) {
    static struct relay relay;
    char path[] = "/tmp/reco-list-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);

    CHECK(load(&relay, path, "# comment\n\nclient " A "\nhost " B "\npair " A " " B "\n") == 0);
    uint8_t a[RELAY_KEY_SIZE], b[RELAY_KEY_SIZE];
    memset(a, 1, sizeof a);
    memset(b, 2, sizeof b);
    CHECK(relay_pair_allowed(&relay, a, b));
    CHECK(!relay_pair_allowed(&relay, b, a));
    CHECK(load(&relay, path, "host " A " two words\n") == -EINVAL);
    CHECK(load(&relay, path, "host 01\n") == -EINVAL);
    CHECK(load(&relay, path, "pair " A "\n") == -EINVAL);
    CHECK(load(&relay, path, "friend " A "\n") == -EINVAL);
    CHECK(chmod(path, 0622) == 0);
    CHECK(store_load(&relay, path) == -EPERM);
    unlink(path);
    CHECK(store_load(&relay, path) == -ENOENT);
}

int main(void) {
    CHECK(reco_init() == RECO_OK);
    test_only_members_register();
    test_address_moves_only_with_new_packets();
    test_open_needs_an_allowed_pair_and_a_host();
    test_limit_for_register_inits();
    test_one_host_cannot_fill_the_lists();
    test_old_keys_are_deleted();
    test_list_file();
    return TEST_RESULT();
}
