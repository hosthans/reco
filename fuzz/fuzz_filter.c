#include "endpoint/filter.h"

#include <stdlib.h>
#include <string.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static struct filter filter;
    memset(&filter, 0, sizeof filter);
    uint64_t now = 1000;
    while (size >= 2) {
        bool outgoing = (data[0] & 1) != 0;
        now += (uint64_t)(data[0] >> 1) * 1000;
        size_t len = data[1];
        data += 2;
        size -= 2;
        len = len < size ? len : size;
        uint8_t *packet = malloc(len);
        if (packet == NULL && len != 0) {
            return 0;
        }
        if (len != 0) {
            memcpy(packet, data, len);
        }
        if (outgoing) {
            filter_outgoing(&filter, packet, len, now);
        } else if (filter_incoming(&filter, packet, len, now) && packet[9] == 6 &&
                   (packet[6] & 0x1f) == 0 && packet[7] == 0) {
            size_t header = (size_t)(packet[0] & 0x0f) * 4;
            if ((packet[header + 13] & 0x12) == 0x02) {
                abort();
            }
        }
        free(packet);
        data += len;
        size -= len;
    }
    return 0;
}
