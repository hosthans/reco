# reco

**An encrypted UDP tunnel between two computers that never talk to each other directly.**

Every packet goes through a relay server. The two endpoints only know the relay, not each other's
network address, and the relay only sees encrypted packets it cannot read. Applications such as
Remote Desktop (RDP) use the tunnel without being changed.

```mermaid
flowchart LR
    subgraph C["Client"]
        A1["RDP client"] <--> E1["reco endpoint"]
    end
    subgraph H["Host"]
        E2["reco endpoint"] <--> A2["RDP server"]
    end
    E1 <-- "encrypted UDP" --> R["reco relay"]
    R <-- "encrypted UDP" --> E2
```

> [!WARNING]
> reco is in early development. There is no relay and no encryption yet, so use it only in the
> local test lab, never over the internet.

## Status

| Part | State |
| --- | --- |
| Build, tests, Rust bindings | working |
| UDP socket and event loop | working, sends and echoes a test packet |
| Packet format, relay, TUN device, encryption | designed, not written |
| Frontend in Rust | planned |

The [roadmap](docs/roadmap.md) lists the next steps.

## Quick start

On Arch Linux:

```bash
sudo pacman -S --needed base-devel clang compiler-rt pkgconf libsodium iproute2 iputils tcpdump python
sudo pacman -S --needed rustup && rustup default stable   # only if cargo is missing
make check
```

Try the current UDP exchange in two terminals:

```bash
build/debug/reco --address 10.77.0.1/24
build/debug/reco --address 10.77.0.2/24 --peer 127.0.0.1:51820 --listen 0
```

| Command | Purpose |
| --- | --- |
| `make` | build the program and the library into `build/debug` |
| `make test` | run the C tests with AddressSanitizer and UBSan |
| `make check` | run everything, including Rust |
| `make release` | optimized build in `build/release` |
| `make help` | list all targets |

## Repository layout

```text
include/reco/      public C API, the contract between C and Rust
src/
  core/            protocol library: no sockets, no clock, no operating system
    wire/          bytes and packets on the wire
  platform/        UDP socket and TUN device, one file per operating system
  endpoint/        the program that runs on client and host
rust/
  reco-sys/        raw bindings, generated from include/reco/reco.h
  reco/            safe Rust API, the base for the frontend
tests/
  unit/            C unit tests
  lab/             two virtual computers for end-to-end tests
fuzz/              fuzzers for the packet parser
docs/              design, guides and development rules
```

The relay will live in `src/relay/` and use the same `core` and `platform` code.

## Documentation

| Document | Contents |
| --- | --- |
| [Architecture](docs/architecture.md) | roles, the way of a packet, design decisions |
| [Protocol](docs/protocol.md) | packets on the wire, handshakes, relay behaviour |
| [Security](docs/security.md) | what is protected, from whom, and what is not |
| [Roadmap](docs/roadmap.md) | the steps, and when each one is done |
| [RDP guide](docs/guides/rdp.md) | Remote Desktop through the tunnel |
| [API rules](docs/development/api-rules.md) | the C API and its rules |
| [Testing](docs/development/testing.md) | unit tests, test lab, fuzzing |
| [Contributing](CONTRIBUTING.md) | commits, branches, new versions |
