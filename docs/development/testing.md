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

## Test lab

`tests/lab/lab.sh` creates two network namespaces that behave like two computers:

```text
client                                 host
192.0.2.2  <---- "the internet" ---->  192.0.2.1     real addresses
10.77.0.2  <======= tunnel =========>  10.77.0.1     addresses inside the tunnel
```

They are connected directly for now. The relay step adds a third computer between them.

`make lab-check` tests ping, 20 MB over port 3389 in both directions, whether the content is readable on
the wire, and memory errors. **It fails until the TUN step is done.**

By hand, with each side in its own terminal:

```bash
sudo tests/lab/lab.sh up
sudo tests/lab/lab.sh run host   build/debug/reco --address 10.77.0.1/24
sudo tests/lab/lab.sh run client build/debug/reco --address 10.77.0.2/24 --peer 192.0.2.1:51820 --listen 0
sudo tests/lab/lab.sh down
```

## Fuzzing

See [fuzz/README.md](../../fuzz/README.md).
