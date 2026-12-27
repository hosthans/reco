#ifndef RECO_RELAY_RELAY_H
#define RECO_RELAY_RELAY_H

#include "core/wire/packet.h"
#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>

#define RELAY_KEY_SIZE 32
#define RELAY_MAX_ENDPOINTS 16
#define RELAY_MAX_CHANNELS 16
#define RELAY_MAX_OUTPUTS 2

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

struct relay_output {
    struct sockaddr_in to;
    size_t len;
    uint8_t data[PACKET_DATA_MAX_SIZE];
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

size_t relay_handle(struct relay *relay, const uint8_t *data, size_t len,
                    const struct sockaddr_in *from, struct relay_output *out);

#endif
