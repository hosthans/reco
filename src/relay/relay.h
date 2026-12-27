#ifndef RECO_RELAY_RELAY_H
#define RECO_RELAY_RELAY_H

#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>

#define RELAY_KEY_SIZE 32
#define RELAY_MAX_ENDPOINTS 16
#define RELAY_MAX_CHANNELS 16

struct relay_endpoint {
    bool used;
    uint8_t public_key[RELAY_KEY_SIZE];
    struct sockaddr_in address;
    uint16_t key_id;
};

struct relay_channel {
    bool used;
    uint32_t id;
    struct relay_endpoint *client;
    struct relay_endpoint *host;
};

struct relay {
    struct relay_endpoint endpoints[RELAY_MAX_ENDPOINTS];
    struct relay_channel channels[RELAY_MAX_CHANNELS];
};

struct relay_endpoint *relay_find(struct relay *relay, const uint8_t *public_key);

struct relay_endpoint *relay_register(struct relay *relay, const uint8_t *public_key,
                                      const struct sockaddr_in *address, uint16_t key_id);

struct relay_endpoint *relay_find_address(struct relay *relay, const struct sockaddr_in *address,
                                          uint16_t key_id);

struct relay_channel *relay_find_channel(struct relay *relay, uint32_t id);

struct relay_channel *relay_open_channel(struct relay *relay, struct relay_endpoint *client,
                                         struct relay_endpoint *host);
#endif
