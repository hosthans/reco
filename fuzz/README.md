# Fuzzers

Starts to matter in step 3, when `packet.c` reads bytes from the network.
Every file `fuzz/fuzz_<name>.c` becomes a program: `make fuzz`, then `build/fuzz/fuzz_<name>`.

```c
#include "reco/reco.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    /* call your parser with data and size here */
    return 0;
}
```
