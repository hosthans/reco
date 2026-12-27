# Testing

| Command | Tests | Needs |
| --- | --- | --- |
| `make test` | C unit tests with AddressSanitizer and UBSan | nothing else |
| `make core-check` | `src/core` uses no operating system functions | nothing else |
| `make rust` | Rust tests and Clippy | cargo |
| `make lab-check` | tunnel between three virtual computers | python, tcpdump |
| `make fuzz` | builds all fuzzers | clang |

`make check` runs the first three.

## Unit tests

Each `tests/unit/test_<name>.c` becomes a program. The Makefile finds new files by itself. `CHECK()` from
`test.h` reports the failing line and keeps going, and `main` ends with `return TEST_RESULT();`.

## Security tests

| Test | Checks |
| --- | --- |
| `test_noise.c` | the handshake against the published `Noise_IK_25519_ChaChaPoly_BLAKE2b` vector of [cacophony](https://github.com/haskell-cryptography/cacophony), and every changed byte |
| `test_session.c` | every changed byte, replay window, counter limit |
| `test_cpace.c` | CPace against the published test vector, the code format |
| `test_exchange.c` | join and pairing packets: wrong codes and every changed byte |
| `test_pairing.c` | join, pairing, first connection and unpair with client, relay and host |
| `test_access.c` | the code per connection: no data without it, wrong and expired codes, lock, new keys |
| `test_hostile_relay.c` | a relay that changes, repeats, reflects and invents packets and uses its own keys |
| `test_keys.c` | permissions of key files, no overwriting, no links |

`tests/unit/world.h` connects client, relay and host in memory with simulated time.

## Test lab

`make lab-check` runs `tests/lab/lab.sh`, which creates three network namespaces that behave like three
computers, without root:

```text
client                              relay                              host
198.51.100.2  <-------->  198.51.100.1 | 192.0.2.1  <-------->  192.0.2.2
```

The relay does not forward IP packets, so client and host cannot reach each other directly. The lab joins,
pairs and allows the client, then checks ping through the tunnel, 20 MB over port 3389 in both directions,
that the content is not readable at the relay, that both programs gave up their rights and that no sanitizer
complains. `tests/lab/lab.sh check build/release` tests other binaries.

It needs unprivileged user namespaces and the kernel modules `veth` and `tun`. The window has its own test:
`cargo test -p reco-gui -- --ignored` after `make`, with UDP port 51820 free.

## Fuzzing

See [fuzz/README.md](../../fuzz/README.md).
