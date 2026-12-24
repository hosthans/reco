# reco

An encrypted tunnel between two computers, so that Remote Desktop (RDP) and everything else
works as if both stood next to each other. The protocol is a C library that C and Rust programs share.

```text
RDP client -> reco0 -> reco ==== encrypted UDP ====> reco -> reco0 -> RDP server
```

**Status:** skeleton. The tunnel itself is not written yet, start with step 1 in
[docs/roadmap.md](docs/roadmap.md).

| Document | Contents |
| --- | --- |
| [docs/tunnel.md](docs/tunnel.md) | goal, how the tunnel works, security, RDP |
| [docs/roadmap.md](docs/roadmap.md) | the steps, and when each one is done |
| [docs/protocol.md](docs/protocol.md) | packets on the wire, to be filled in |
| [docs/api-rules.md](docs/api-rules.md) | rules for the interface between C and Rust |
| [CONTRIBUTING.md](CONTRIBUTING.md) | commits, branches, new versions |

## Setup on Arch

```bash
sudo pacman -S --needed base-devel clang compiler-rt pkgconf libsodium iproute2 iputils tcpdump python
sudo pacman -S --needed rustup && rustup default stable   # only if cargo is missing
make check
```

## Layout

| Path | Contents |
| --- | --- |
| `include/reco/reco.h` | public API, the contract between C and Rust |
| `src/core/` | protocol: packets, handshake, sessions. No sockets, no Linux |
| `src/app/config.c` | command line, finished |
| `src/app/udp_linux.c` | UDP socket, step 1 |
| `src/app/tun_linux.c` | virtual network card, step 2 |
| `src/app/tunnel_linux.c` | loop that connects both, steps 1 and 2 |
| `tests/` | C tests, and `lab.sh` for two virtual computers |
| `fuzz/` | fuzzers, from step 3 |
| `rust/reco-sys/` | raw bindings, generated from `reco.h` |
| `rust/reco/` | safe Rust API |

## Commands

`make` builds, `make test` runs the C tests, `make check` runs everything. `make help` lists the rest.

`make lab-check` starts `reco` on two virtual computers and tests ping, port 3389 and whether the
content is readable on the way. It fails until step 2 is done.

```bash
# By hand, each side in its own terminal
sudo tests/lab.sh up
sudo tests/lab.sh run host   build/debug/reco --address 10.77.0.1/24
sudo tests/lab.sh run client build/debug/reco --address 10.77.0.2/24 --peer 192.0.2.1:51820 --listen 0
sudo tests/lab.sh down

# The same library from Rust
cd rust && cargo run --example hello
```
