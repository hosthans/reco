#ifndef RECO_CORE_WIRE_PACKET_H
#define RECO_CORE_WIRE_PACKET_H

#include "reco/reco.h"

#include <stddef.h>
#include <stdint.h>

#define PACKET_VERSION 0
#define PACKET_HEADER_SIZE 16
#define PACKET_INIT_SIZE 120
#define PACKET_REPLY_SIZE 64
#define PACKET_CONTROL_SIZE 72
#define PACKET_DATA_MIN_SIZE 32
#define PACKET_DATA_MAX_SIZE 1452
#define PACKET_EXCHANGE_SIZE 176
#define PACKET_CONFIRM_SIZE 80

enum packet_type {
    PACKET_REGISTER_INIT = 1,
    PACKET_REGISTER_REPLY = 2,
    PACKET_CONTROL = 3,
    PACKET_TUNNEL_INIT = 4,
    PACKET_TUNNEL_REPLY = 5,
    PACKET_DATA = 6,
    PACKET_JOIN_START = 7,
    PACKET_JOIN_REPLY = 8,
    PACKET_JOIN_CONFIRM = 9,
    PACKET_PAIR_START = 10,
    PACKET_PAIR_REPLY = 11,
    PACKET_PAIR_CONFIRM = 12,
    PACKET_COOKIE = 13,
};

struct packet_header {
    uint8_t type;
    uint16_t key_id;
    uint32_t channel;
    uint64_t counter;
};

reco_status packet_parse(const uint8_t *data, size_t len, struct packet_header *out);

reco_status packet_write_header(const struct packet_header *header, uint8_t *out, size_t cap);

#endif
