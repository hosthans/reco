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
> reco is in early development and does not forward applications yet: it sends test packets. The code has not
> been reviewed. Use it only locally or in the test lab.

## Status

| Part | State |
| --- | --- |
| Build, tests, Rust bindings | working |
| UDP socket and event loop | working |
| Packet format | working |
| Relay | working: register, ping, open and close a channel, forward packets |
| End-to-end encryption and encryption to the relay | working with test traffic |
| Pairing with a code, code per connection | working |
| TUN device | designed, not written |
| Frontend in Rust | planned |

The [roadmap](docs/roadmap.md) lists the next steps.

## Quick start

On Arch Linux:

```bash
sudo pacman -S --needed base-devel clang compiler-rt pkgconf libsodium iproute2 iputils tcpdump python
sudo pacman -S --needed rustup && rustup default stable   # only if cargo is missing
make check
```

Try the current state on one computer. You copy no keys, only codes. Build, then start the relay in one
terminal:

```bash
make
build/debug/reco-relay --state /tmp/reco/relay
```

Once: let the relay invite a host, join it and pair the client.

```bash
build/debug/reco-relay invite --state /tmp/reco/relay           # shows an invite code
build/debug/reco join 127.0.0.1:51820 CODE --state /tmp/reco/host
build/debug/reco host --state /tmp/reco/host                    # keeps running, shows a pair code
build/debug/reco connect 127.0.0.1:51820 PAIR_CODE --state /tmp/reco/client   # in a third terminal
```

The client sends 10,000 encrypted test packets through the relay and ends.

Every later connection: the host keeps running, you start the client again.

```bash
build/debug/reco connect --state /tmp/reco/client
```

The host then shows `code for this connection: 123 456`. Type these 6 digits into the terminal of the client
and press Enter. `reco unpair` removes the pairing.

Between real computers, leave out `--state`: each one stores its keys in `~/.config/reco`. `RECO_LOG=debug`
shows every packet.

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
    crypto/        handshake and encrypted sessions
  platform/        UDP socket, TUN device, signals and log, one file per operating system
  endpoint/        the program that runs on client and host
  relay/           the program that runs on the relay server
rust/
  reco-sys/        raw bindings, generated from include/reco/reco.h
  reco/            safe Rust API, the base for the frontend
tests/
  unit/            C unit tests
  lab/             two virtual computers for end-to-end tests
fuzz/              fuzzers for the packet parser
docs/              design, guides and development rules
```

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
