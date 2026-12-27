#ifndef RECO_RELAY_RELAY_H
#define RECO_RELAY_RELAY_H

#include <netinet/in.h>
#include <stdbool.h>
#include <stdint.h>

#define RELAY_KEY_SIZE 32
#define RELAY_MAX_ENDPOINTS 16

struct relay_endpoints {
    bool used;
    uint8_t public_key[RELAY_KEY_SIZE];
    struct sockaddr_in address;
    uint16_t key_id;
};

struct relay {
    struct relay_endpoints endpoints[];
};

#endif
