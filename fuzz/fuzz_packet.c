#include "core/wire/packet.h"

#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    struct packet_header header;
    if (packet_parse(data, size, &header) != RECO_OK) {
        return 0;
    }
    uint8_t out[PACKET_HEADER_SIZE];
    if (packet_write_header(&header, out, sizeof out) != RECO_OK ||
        memcmp(out, data, sizeof out) != 0) {
        __builtin_trap();
    }
    return 0;
}
