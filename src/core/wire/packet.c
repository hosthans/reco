#include "core/wire/packet.h"

#include "core/wire/bytes.h"
#include "reco/reco.h"

reco_status packet_parse(const uint8_t *data, size_t len, struct packet_header *out) {
    if (len < PACKET_HEADER_SIZE || data[1] != PACKET_VERSION) {
        return RECO_ERR_MALFORMED;
    }

    struct packet_header header = {.type = data[0],
                                   .key_id = read_u16(data + 2),
                                   .channel = read_u32(data + 4),
                                   .counter = read_u64(data + 8)};

    switch (header.type) {
    case PACKET_REGISTER_INIT:
        if (len != PACKET_INIT_SIZE || header.channel != 0) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case PACKET_REGISTER_REPLY:
        if (len != PACKET_REPLY_SIZE || header.channel != 0 || header.counter != 0) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case PACKET_CONTROL:
        if (len != PACKET_CONTROL_SIZE || header.channel != 0) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case PACKET_TUNNEL_INIT:
        if (len != PACKET_INIT_SIZE || header.channel == 0 || header.counter != 0) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case PACKET_TUNNEL_REPLY:
        if (len != PACKET_REPLY_SIZE || header.channel == 0 || header.counter != 0) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case PACKET_DATA:
        if (len < PACKET_DATA_MIN_SIZE || len > PACKET_DATA_MAX_SIZE || header.channel == 0) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case PACKET_JOIN_START:
    case PACKET_PAIR_START:
        if (len != PACKET_EXCHANGE_SIZE || header.channel == 0) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case PACKET_JOIN_REPLY:
    case PACKET_PAIR_REPLY:
        if (len != PACKET_EXCHANGE_SIZE || header.channel == 0 || header.counter != 0) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case PACKET_JOIN_CONFIRM:
    case PACKET_PAIR_CONFIRM:
        if (len != PACKET_CONFIRM_SIZE || header.channel == 0 || header.counter != 0) {
            return RECO_ERR_MALFORMED;
        }
        break;
    case PACKET_COOKIE:
        if (len != PACKET_HEADER_SIZE || header.counter == 0) {
            return RECO_ERR_MALFORMED;
        }
        break;
    default:
        return RECO_ERR_MALFORMED;
    }

    *out = header;
    return RECO_OK;
}

reco_status packet_write_header(const struct packet_header *header, uint8_t *out, size_t cap) {
    if (cap < PACKET_HEADER_SIZE) {
        return RECO_ERR_BUFFER_TOO_SMALL;
    }

    out[0] = header->type;
    out[1] = PACKET_VERSION;
    write_u16(out + 2, header->key_id);
    write_u32(out + 4, header->channel);
    write_u64(out + 8, header->counter);

    return RECO_OK;
}
