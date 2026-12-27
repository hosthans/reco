#ifndef RECO_RELAY_RELAY_H
#define RECO_RELAY_RELAY_H

#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>

#define RELAY_KEY_SIZE 32
#define RELAY_MAX_ENDPOINTS 16

struct relay_endpoint {
    bool used;
    uint8_t public_key[RELAY_KEY_SIZE];
    struct sockaddr_in address;
    uint16_t key_id;
};

struct relay {
    struct relay_endpoint endpoints[RELAY_MAX_ENDPOINTS];
};

struct relay_endpoint *relay_find(struct relay *relay, const uint8_t *public_key);

struct relay_endpoint *relay_register(struct relay *relay, const uint8_t *public_key,
                                      const struct sockaddr_in *address, uint16_t key_id);

#endif
