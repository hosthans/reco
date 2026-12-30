#include "../tests/unit/seeded.h"
#include "../tests/unit/storm.h"

#include "core/wire/control.h"

#include <sodium.h>

int LLVMFuzzerInitialize(int *argc, char ***argv);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

struct input {
    const uint8_t *data;
    size_t len;
};

static uint8_t from_input(void *context) {
    struct input *input = context;
    if (input->len == 0) {
        return 0;
    }
    input->len--;
    return *input->data++;
}

int LLVMFuzzerInitialize(int *argc, char ***argv) {
    (void)argc;
    (void)argv;
    if (!seeded_install() || sodium_init() < 0) {
        __builtin_trap();
    }
    return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    static struct storm storm;
    reseed(0);
    struct input input = {data, size};
    storm_start(&storm, from_input, &input);
    for (int i = 0; i < 4000 && input.len > 0 && storm.broken == NULL; i++) {
        storm_step(&storm);
    }
    if (storm.broken != NULL || checks_failed != 0) {
        fprintf(stdout, "%s\n", storm.broken != NULL ? storm.broken : "a check failed");
        fflush(stdout);
        __builtin_trap();
    }
    return 0;
}
