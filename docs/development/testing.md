# Testing

| Command | Tests | Needs |
| --- | --- | --- |
| `make test` | C unit tests with AddressSanitizer and UBSan | nothing else |
| `make core-check` | `src/core` uses no operating system functions | nothing else |
| `make rust` | Rust tests and Clippy | cargo |
| `make lab-check` | tunnel between two virtual computers | root, python, tcpdump |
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

`tests/lab/lab.sh` creates three network namespaces that behave like three computers:

```text
client                      relay                        host
10.2.0.2  <-------->  10.2.0.1 | 10.1.0.1  <-------->  10.1.0.2
```

The relay does not forward IP packets, so client and host cannot reach each other directly.

```bash
make
sudo tests/lab/lab.sh relay-check
```

`relay-check` joins and pairs with the shown codes and then connects twice more through the relay: 10,000
packets each time, then Close. It also checks that
there is no direct way and that no sanitizer complains. The script reads the code from the output of the host
and types it into the client.

`make lab-check` tests ping, 20 MB over port 3389 in both directions, whether the content is readable on
the wire, and memory errors. **It fails until the TUN step is done.**

By hand, with the steps of the [quick start](../../README.md#quick-start), the relay and the host in their own
terminals:

```bash
sudo tests/lab/lab.sh up
sudo tests/lab/lab.sh run relay  build/debug/reco-relay --state /tmp/lab/relay
sudo tests/lab/lab.sh run relay  build/debug/reco-relay invite --state /tmp/lab/relay
sudo tests/lab/lab.sh run host   build/debug/reco join 10.1.0.1:51820 CODE --state /tmp/lab/host
sudo tests/lab/lab.sh run host   build/debug/reco host --state /tmp/lab/host
sudo tests/lab/lab.sh run client build/debug/reco connect 10.2.0.1:51820 PAIR_CODE --state /tmp/lab/client
sudo tests/lab/lab.sh down
```

If `ip` reports `Unknown device type`, the kernel module `veth` cannot be loaded. After a kernel update,
restart the computer.

## Fuzzing

See [fuzz/README.md](../../fuzz/README.md).
