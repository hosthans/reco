#include "core/wire/packet.h"

#include "core/wire/bytes.h"

reco_status packet_parse(const uint8_t *data, size_t len, struct packet_header *out) {
    (void)data;
    (void)len;
    (void)out;
    return RECO_ERR_MALFORMED;
}

reco_status packet_write_header(const struct packet_header *header, uint8_t *out, size_t cap) {
    (void)header;
    (void)out;
    (void)cap;
    return RECO_ERR_BUFFER_TOO_SMALL;
}
