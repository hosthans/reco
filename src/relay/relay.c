#include "relay.h"
#include <netinet/in.h>
#include <sodium.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

struct relay_endpoint *relay_find(struct relay *relay, const uint8_t *public_key) {
    for (size_t i = 0; i < RELAY_MAX_ENDPOINTS; i++) {
        struct relay_endpoint *endpoint = &relay->endpoints[i];
        if (endpoint->used && memcmp(endpoint->public_key, public_key, RELAY_KEY_SIZE) == 0) {
            return endpoint;
        }
    }
    return NULL;
}

struct relay_endpoint *relay_register(struct relay *relay, const uint8_t *public_key,
                                      const struct sockaddr_in *address, uint16_t key_id) {
    struct relay_endpoint *endpoint = relay_find(relay, public_key);

    // unknown key: take the first free entry
    for (size_t i = 0; endpoint == NULL && i < RELAY_MAX_ENDPOINTS; i++) {
        if (!relay->endpoints[i].used) {
            endpoint = &relay->endpoints[i];
        }
    }
    if (endpoint == NULL) {
        return NULL; // full table no new creation possible
    }

    endpoint->used = true;
    memcpy(endpoint->public_key, public_key, RELAY_KEY_SIZE);
    endpoint->address = *address;
    endpoint->key_id = key_id;
    return endpoint;
}

struct relay_endpoint *relay_find_address(struct relay *relay, const struct sockaddr_in *address,
                                          uint16_t key_id) {
    for (size_t i = 0; i < RELAY_MAX_ENDPOINTS; i++) {
        struct relay_endpoint *endpoint = &relay->endpoints[i];
        if (endpoint->used && endpoint->key_id == key_id &&
            endpoint->address.sin_addr.s_addr == address->sin_addr.s_addr &&
            endpoint->address.sin_port == address->sin_port)
            return endpoint;
    }
    return NULL;
}

struct relay_channel *relay_find_channel(struct relay *relay, uint32_t id) {
    for (size_t i = 0; i < RELAY_MAX_CHANNELS; i++) {
        struct relay_channel *channel = &relay->channels[i];
        if (channel->id == id && channel->used) {
            return channel;
        }
    }
    return NULL;
}

struct relay_channel *relay_open_channel(struct relay *relay, struct relay_endpoint *client,
                                         struct relay_endpoint *host) {
    struct relay_channel *unused = NULL;
    for (size_t i = 0; i < RELAY_MAX_CHANNELS; i++) {
        struct relay_channel *channel = &relay->channels[i];
        if (channel->used && channel->client == client && channel->host == host) {
            return channel; // the pair already has one
        }
        if (!channel->used && unused == NULL) {
            unused = channel;
        }
    }
    if (unused == NULL) {
        return NULL; // full table, no new channels
    }

    uint32_t id = 0;
    while (id == 0 || relay_find_channel(relay, id) != NULL) {
        randombytes_buf(&id, sizeof id);
    }

    unused->used = true;
    unused->id = id;
    unused->client = client;
    unused->host = host;
    return unused;
}
