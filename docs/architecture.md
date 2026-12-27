# Architecture

## Goal

Selected applications on two computers reach each other through an encrypted tunnel, without a direct
connection between the computers. All traffic passes a relay server.

- Neither endpoint learns the network address of the other.
- Neither endpoint needs a public address or a port forwarding. Both call the relay.
- The relay forwards packets but cannot read or change them.
- The relay is not trusted. Even a taken over relay cannot act as an endpoint.

There is no fallback to a direct connection. If the relay is unreachable, the tunnel is down.

## Roles

| Role | Task | Tunnel address | Knows |
| --- | --- | --- | --- |
| Client | runs the application that connects, such as an RDP client | `10.77.0.2` | relay address, public keys of relay and host |
| Host | runs the service, such as an RDP server | `10.77.0.1` | relay address, public keys of relay and client |
| Relay | connects the two endpoints | none | network addresses and public keys of both |

Client and host run the same program, the **endpoint**. Once the tunnel is up, both can send at any time.

Endpoints identify each other by **public key, not by address**. They must know each other's key: without
it, the relay could pretend to be the other side. They get it once by [pairing](protocol.md#pairing): the user
passes a short code from one computer to the other, and no key is copied by hand.

## The way of a packet

```mermaid
sequenceDiagram
    participant A as RDP client
    participant C as Client endpoint
    participant R as Relay
    participant H as Host endpoint
    participant S as RDP server
    A->>C: IP packet to 10.77.0.1 via reco0
    C->>C: encrypt for the host
    C->>R: UDP packet with channel number
    R->>R: look up the channel
    R->>H: same UDP packet, not decrypted
    H->>H: check and decrypt
    H->>S: IP packet via reco0
```

Answers take the same way back. reco moves complete IP packets and knows nothing about RDP.

## Which traffic uses the tunnel

The endpoint creates a virtual network card, `reco0`. The system routes only the tunnel network
`10.77.0.0/24` into it. An application uses the tunnel when it connects to a tunnel address, so
`10.77.0.1:3389` goes through reco and all other traffic stays outside.

Selecting traffic by program instead of by address is a possible later addition. It needs different
mechanisms on Linux and Windows and does not change the protocol.

## Components

```mermaid
flowchart TB
    F["Frontend, Rust (planned)"] --> RS["rust/reco"]
    RS --> SYS["rust/reco-sys"]
    SYS --> API["include/reco/reco.h"]
    EP["src/endpoint"] --> API
    RL["src/relay"] --> API
    EP --> P["src/platform"]
    RL --> P
    API --> CORE["src/core"]
```

| Component | Responsibility | Must not |
| --- | --- | --- |
| `src/core` | packets, handshakes, sessions, encryption | use sockets, files, clocks or global state |
| `src/platform` | UDP socket, TUN device, signals, log and key files of one operating system | know the protocol |
| `src/endpoint` | command line, event loop, connects TUN and UDP; `handler.c` decides what a packet means | contain cryptography, `handler.c` also no sockets |
| `src/relay` | registered endpoints, channels, forwarding; `relay.c` without sockets | hold keys of the end-to-end tunnel |
| `rust/` | safe API and later the frontend | implement the protocol a second time |

`src/core/wire` holds the packets, `src/core/crypto` holds handshake and sessions and will hold pairing. Includes start at `src`,
such as `#include "core/wire/packet.h"`.

Files that depend on an operating system end in its name, such as `udp_linux.c`. A Windows version adds
`udp_windows.c` and `tun_windows.c` next to them.

## Decisions

| Decision | Reason |
| --- | --- |
| Always use the relay | endpoints stay unknown to each other, works behind any NAT |
| End-to-end encryption between endpoints | a compromised relay cannot read the traffic |
| Tunnel IP packets (TUN), not a single port | RDP uses TCP and UDP on port 3389, both work without extra code |
| Relay is not trusted | a server can be taken over |
| Pairing with a code (CPace) | no key to copy, and the relay cannot get in between |
| UDP as transport | TCP inside TCP gets very slow after packet loss, because both layers repeat data |
| No own retransmission | TCP inside the tunnel already does that |
| MTU of 1280 inside the tunnel | see below |

The price of the relay is latency: every packet travels client to relay to host. The relay should be
close to both endpoints, and its bandwidth limits the tunnel.

### Why an MTU of 1280

| Part | Bytes |
| --- | --- |
| IP packet from the tunnel | 1280 |
| reco header | 16 |
| Authentication tag | 16 |
| UDP header | 8 |
| Outer IP header, IPv6 is the larger one | 40 |
| **Sum** | **1360** |

This stays below the usual 1500 and leaves room for DSL and mobile networks. 1280 is also the smallest
MTU that IPv6 allows. `--mtu` accepts up to 1420, which fills the 1500 completely. The relay does not make packets longer.

## Implementation notes

### Event loop

`tunnel_run()` in `src/endpoint/tunnel_linux.c` waits with `epoll`. The complete loop handles:

| Ready | Action |
| --- | --- |
| `reco0` | read one IP packet, encrypt it, send it to the relay |
| UDP socket | receive one packet, check and decrypt it, write it to `reco0` |
| `signalfd` | leave the loop on SIGINT or SIGTERM |

Each descriptor is read until `EAGAIN`, because one event can stand for many packets.

### TUN device on Linux

`tun_open()` in `src/platform/tun_linux.c` needs `CAP_NET_ADMIN`, which the install script gives to the program.
`tun_drop_privileges()` removes it right after the device exists. The calls:

1. `open("/dev/net/tun", O_RDWR | O_NONBLOCK | O_CLOEXEC)`
2. `ioctl(TUNSETIFF)` with `IFF_TUN | IFF_NO_PI` and the device name
3. On any `AF_INET` socket: `SIOCSIFADDR`, `SIOCSIFNETMASK`, `SIOCSIFMTU`, then `SIOCGIFFLAGS` and
   `SIOCSIFFLAGS` to add `IFF_UP`

Each `read()` then returns one IP packet and each `write()` delivers one. See `man 7 netdevice` and the
[kernel documentation](https://docs.kernel.org/networking/tuntap.html).

## Open questions

- [ ] Is the first RDP host Linux or Windows? Windows needs a TUN driver such as Wintun.
- [ ] Where does the relay run?
- [ ] IPv6 as outer transport from the start, or later?
