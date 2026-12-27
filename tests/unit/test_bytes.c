#include "core/wire/bytes.h"
#include "test.h"

#include <string.h>

int main(void) {
    const uint8_t header[16] = {0x06, 0x00, 0x34, 0x12, 0xd4, 0xc3, 0xb2, 0xa1, 0x05};

    CHECK(read_u16(header + 2) == 0x1234);
    CHECK(read_u32(header + 4) == 0xA1B2C3D4);
    CHECK(read_u64(header + 8) == 5);

    uint8_t out[16] = {0x06};
    write_u16(out + 2, 0x1234);
    write_u32(out + 4, 0xA1B2C3D4);
    write_u64(out + 8, 5);
    CHECK(memcmp(out, header, sizeof header) == 0);

    write_u64(out, 0xF1E2D3C4B5A69788);
    CHECK(out[0] == 0x88 && out[7] == 0xF1);
    CHECK(read_u64(out) == 0xF1E2D3C4B5A69788);

    return TEST_RESULT();
}
