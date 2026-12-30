# Fuzzers

A fuzzer calls a function with millions of random inputs and reports crashes and memory errors.
Every file `fuzz/fuzz_<name>.c` becomes a program.

| Fuzzer | Tests |
| --- | --- |
| `fuzz_packet.c` | `packet_parse()`, and that writing an accepted header gives the same bytes |
| `fuzz_noise.c` | reading handshake messages |
| `fuzz_relay.c` | everything the relay does with packets, also from registered endpoints |
| `fuzz_endpoint.c` | everything an endpoint does with packets, also from a taken over relay or peer |
| `fuzz_filter.c` | what the client lets in from the other side of the tunnel |
| `fuzz_world.c` | relay, host and client together on a network that drops, changes, replays and forges packets |
| `fuzz_service_request.c` | what the Windows service accepts from its pipe |

```bash
make fuzz
build/fuzz/fuzz_packet -max_len=1500 -max_total_time=60
build/fuzz/fuzz_relay -max_len=1500 -max_total_time=60 -close_fd_mask=3    # hide the log lines
make fuzz-check FUZZ_SECONDS=3600                                          # all of them, one after another
```

On macOS the clang of Xcode has no libFuzzer: `brew install llvm` and run
`PATH=$(brew --prefix llvm)/bin:$PATH make fuzz-check`.
