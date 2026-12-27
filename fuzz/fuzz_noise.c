#include "core/crypto/noise.h"

#include <stddef.h>
#include <stdint.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    struct noise_keypair local = {.secret_key = {1}};
    struct noise_handshake handshake;
    uint8_t payload[2048];
    if (noise_public_key(local.secret_key, local.public_key) != RECO_OK) {
        return 0;
    }
    noise_start_responder(&handshake, &local, NULL, 0);
    noise_read_init(&handshake, data, size, payload, sizeof payload);
    noise_start_initiator(&handshake, &local, local.public_key, NULL, 0);
    noise_write_init(&handshake, NULL, 0, payload, sizeof payload);
    noise_read_reply(&handshake, data, size, payload, sizeof payload);
    noise_wipe(&handshake);
    return 0;
}
