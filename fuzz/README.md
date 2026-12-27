# Fuzzers

A fuzzer calls a function with millions of random inputs and reports crashes and memory errors.
Every file `fuzz/fuzz_<name>.c` becomes a program.

| Fuzzer | Tests |
| --- | --- |
| `fuzz_packet.c` | `packet_parse()`, and that writing an accepted header gives the same bytes |
| `fuzz_noise.c` | reading handshake messages |

```bash
make fuzz
build/fuzz/fuzz_packet -max_len=1500 -max_total_time=60
```
