#include "relay.h"
#include <stdbool.h>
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
