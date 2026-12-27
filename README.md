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
> Version 0.1.0 is the first release. It passes its tests on one Linux computer, has not run between real
> computers over the internet yet, and nobody has reviewed its cryptography.

## Status

| Part | State |
| --- | --- |
| Relay on a server | working, with a systemd service |
| End-to-end encryption and encryption to the relay | working |
| Pairing with a link, confirmation on the host, code per connection | working |
| Tunnel for applications (TUN device) | working on Linux |
| Window for host and client | working on Linux |
| Windows | planned |

The [roadmap](docs/roadmap.md) lists the next steps.

## Install

**With the installer** (one file). `make portable` builds it in `build/portable/` for Ubuntu 22.04,
Debian 12 and newer, and Arch:

```bash
sh reco-0.1.0-linux-x86_64.run
```

On a computer with a screen a window guides you, on the server it asks in the terminal. It installs missing
packages, sets everything up and can remove reco again. `make portable` downloads an Ubuntu base system
once into `~/.cache/reco-build` and needs no root, but `/etc/subuid`. `make installer` builds for systems
like your own only.

**By hand:**

Requirements: Linux, libsodium, `setcap` (package `libcap`). To build: a C compiler, `make`, `pkg-config`,
and for the window Rust 1.94 or newer. Binaries only run on systems with a C library at least as new as that
of the build computer, so build on the oldest one or on the server itself.

**Server** (no window, no Rust):

```bash
make release
sudo packaging/install.sh relay relay.example.org    # starts the service; open UDP port 51820
sudo reco-relay invite office                        # a new host called "office"
```

### Manage the server

| Command | Does |
| --- | --- |
| `sudo reco-relay invite [name]` | invite for one new host, valid for 10 minutes |
| `sudo reco-relay list` | hosts and their clients, online or not |
| `sudo reco-relay status` | open connections, duration and amount of data |
| `sudo reco-relay rename <name\|id> <new>` | name a host or client |
| `sudo reco-relay remove <name\|id>` | remove it at once; a host takes its clients with it |
| `sudo reco-relay address [name]` | public name of the server that invites point to |

`id` is the number in the list, four digits of it are enough. Changes apply to the running relay without a
restart. A removed host needs a new invite. A removed client stays stored on its host until you choose
**New link for another client** there, or run `reco unpair`.

**Host and client:**

```bash
make release && (cd rust && cargo build --release -p reco-gui)
sudo packaging/install.sh endpoint
sudo usermod -aG reco "$USER"      # then log in again
reco-gui
```

`make dist` puts the programs and the install script into one archive with its checksum. From an
unpacked archive run `sudo ./install.sh relay` or `sudo ./install.sh endpoint`.

## Use

1. Host, once: paste the invite `reco-join://...` of the server, **Set up this host**.
2. Host: **Open connection** and send the link `reco://...` to the client.
3. Client: paste the link, **Join**. Host: compare the number, **Allow**.
4. Later: host **Open connection**, client **Connect**, and type the code the host shows.

The host is then `10.77.0.1` and the client `10.77.0.2`, see the [RDP guide](docs/guides/rdp.md).

Without the window:

```bash
reco join SERVER:51820 CODE       # host, once
reco host                         # shows a pair code, asks "allow it? [y/N]"
reco connect SERVER:51820 CODE    # client, first time
reco connect                      # client, later
reco status                       # or: reco unpair
```

### Reach the network behind the host

For Remote Desktop to another computer there, or its file shares:

1. Host: once `sudo systemctl enable --now reco-share` (needs `nftables`), then add the devices under
   **Devices the client may reach**, or use `reco host --route 192.168.1.50`.
2. Client: the link brings the list along. Without the window: `reco connect --route 192.168.1.50`.
3. Use the normal addresses: Remote Desktop to `192.168.1.50`, shares as `\\192.168.1.50\name`.

Only the listed devices are reachable behind the host. Names and network discovery do not cross the tunnel.
If the network of the client uses the same addresses, list single devices, not the whole network.

## Develop

```bash
make check       # tests
make lab-check   # real tunnel between three virtual computers, no root
make gui         # window with the programs from build/debug
```

The debug build may not create a network device. Switch on **Test mode** in the window, or use `--test`:
then both sides connect and stay connected, but no program can use the connection.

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
  reco/            safe Rust API
  reco-gui/        window for host and client, starts the C programs
packaging/         install script, systemd service, desktop entry
tests/
  unit/            C unit tests
  lab/             three virtual computers for end-to-end tests
fuzz/              fuzzers for everything that reads packets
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
