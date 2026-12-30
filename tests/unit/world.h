#ifndef RECO_TEST_WORLD_H
#define RECO_TEST_WORLD_H

#include "endpoint/handler.h"
#include "reco/reco.h"
#include "relay/relay.h"
#include "test.h"

#include <arpa/inet.h>
#include <string.h>

#define QUEUE_SIZE 8
#define DELIVERIES_PER_STEP 100
#define MARKER "RECO-PLAINTEXT-MARKER"

struct world;
typedef void (*tamper_function)(struct world *world, struct relay_output *packet);
typedef void (*upload_function)(struct world *world, const struct endpoint *from,
                                const struct endpoint_output *packet);

struct queue {
    struct relay_output packets[QUEUE_SIZE];
    size_t first;
    size_t count;
};

struct world {
    struct relay relay;
    struct endpoint client;
    struct endpoint host;
    struct sockaddr_in relay_address;
    struct sockaddr_in client_address;
    struct sockaddr_in host_address;
    uint64_t now;
    bool relay_down;
    bool types_code;
    struct queue queue;
    tamper_function tamper;
    upload_function upload;
    struct relay_output recorded[14];
    struct endpoint_output first_init;
    struct endpoint_output last_control;
    unsigned seen[14];
    unsigned readable;
};

static inline struct sockaddr_in address(uint16_t port) {
    struct sockaddr_in result = {.sin_family = AF_INET, .sin_port = htons(port)};
    result.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return result;
}

static inline struct noise_keypair keypair(uint8_t seed) {
    struct noise_keypair result = {.secret_key = {seed, 1}};
    CHECK(noise_public_key(result.secret_key, result.public_key) == RECO_OK);
    return result;
}

enum { CLIENT_SEED = 8, HOST_SEED = 16, STRANGER_SEED = 24, RELAY_SEED = 32 };

static inline struct world make_world(uint8_t allowed_by_host, unsigned goal) {
    struct world world = {.relay_address = address(1),
                          .client_address = address(2),
                          .host_address = address(3),
                          .types_code = true,
                          .now = 1000};
    world.client = (struct endpoint){.relay = world.relay_address,
                                     .identity = keypair(CLIENT_SEED),
                                     .client = true,
                                     .goal = goal,
                                     .wall_offset = 1000000};
    world.host = (struct endpoint){.relay = world.relay_address, .identity = keypair(HOST_SEED)};
    world.relay.identity = keypair(RELAY_SEED);
    memcpy(world.client.relay_key, world.relay.identity.public_key, NOISE_KEY_SIZE);
    memcpy(world.host.relay_key, world.relay.identity.public_key, NOISE_KEY_SIZE);
    CHECK(relay_add_member(&world.relay, world.client.identity.public_key, false));
    CHECK(relay_add_member(&world.relay, world.host.identity.public_key, true));
    CHECK(relay_allow_pair(&world.relay, world.client.identity.public_key,
                           world.host.identity.public_key));
    memcpy(world.client.peer, keypair(HOST_SEED).public_key, NOISE_KEY_SIZE);
    memcpy(world.host.peer, keypair(allowed_by_host).public_key, NOISE_KEY_SIZE);
    return world;
}

static inline void push(struct queue *queue, const struct relay_output *packets, size_t count) {
    for (size_t i = 0; i < count; i++) {
        CHECK(queue->count < QUEUE_SIZE);
        queue->packets[(queue->first + queue->count++) % QUEUE_SIZE] = packets[i];
    }
}

static inline void to_relay(struct world *world, const struct endpoint *from,
                            const struct endpoint_output *packet) {
    const struct sockaddr_in *source =
        from == &world->client ? &world->client_address : &world->host_address;
    struct relay_output out[RELAY_MAX_OUTPUTS];
    if (world->relay_down) {
        return;
    }
    if (packet->data[0] == PACKET_REGISTER_INIT && world->first_init.len == 0 &&
        from == &world->client) {
        world->first_init = *packet;
    }
    if (packet->data[0] == PACKET_CONTROL && from == &world->client) {
        world->last_control = *packet;
    }
    if (world->upload != NULL) {
        world->upload(world, from, packet);
    }
    push(&world->queue, out,
         relay_handle(&world->relay, packet->data, packet->len, source, world->now, out));
}

static inline void drain(struct world *world) {
    struct queue *queue = &world->queue;
    for (int i = 0; i < DELIVERIES_PER_STEP && queue->count > 0; i++) {
        struct relay_output packet = queue->packets[queue->first];
        queue->first = (queue->first + 1) % QUEUE_SIZE;
        queue->count--;
        struct endpoint *to =
            packet.to.sin_port == world->client_address.sin_port ? &world->client : &world->host;
        for (size_t at = 0; at + sizeof MARKER - 1 <= packet.len; at++) {
            if (memcmp(packet.data + at, MARKER, sizeof MARKER - 1) == 0) {
                world->readable++;
            }
        }
        uint8_t type = packet.data[0];
        if (type < 14 && world->seen[type]++ == 0) {
            world->recorded[type] = packet;
        }
        if (world->tamper != NULL) {
            world->tamper(world, &packet);
        }
        struct endpoint_output answer;
        if (endpoint_handle(to, packet.data, packet.len, &world->relay_address, world->now,
                            &answer) == 1) {
            to_relay(world, to, &answer);
        }
    }
}

static inline void tick(struct world *world, struct endpoint *endpoint) {
    struct endpoint_output out;
    if (endpoint_tick(endpoint, world->now, &out) == 1) {
        to_relay(world, endpoint, &out);
        drain(world);
    }
}

static inline void enter_code(struct world *world, const char *digits) {
    struct endpoint_output out;
    if (endpoint_enter_code(&world->client, digits, world->now, &out) == 1) {
        to_relay(world, &world->client, &out);
        drain(world);
    }
}

static inline void run(struct world *world, uint64_t duration) {
    for (uint64_t end = world->now + duration; world->now < end; world->now += 500) {
        struct relay_output out[RELAY_MAX_CHANNELS];
        push(&world->queue, out, relay_expire(&world->relay, world->now, out));
        drain(world);
        tick(world, &world->host);
        tick(world, &world->client);
        if (world->types_code && world->client.access.code_needed) {
            enter_code(world, world->host.access.code);
        }
    }
}

#endif
