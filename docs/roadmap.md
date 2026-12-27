# Roadmap

Two rules: no internet before encryption, and each step ends with a test.

| Step | Result | State |
| --- | --- | --- |
| 1 | UDP between two computers | in progress |
| 2 | Packet format | done |
| 3 | Relay | |
| 4 | TUN device | |
| 5 | Encryption | |
| 6 | RDP between real computers | |
| 7 | Frontend and Windows | |

## 1. UDP between two computers

- [x] `udp_open()` in `src/platform/udp_linux.c`
- [x] `epoll` loop that receives and answers in `src/endpoint/tunnel_linux.c`
- [x] Leave the loop on SIGINT and SIGTERM with `signalfd`
- [ ] Send more than one packet and count the answers

Done when both sides exchange 10,000 packets in the lab and no sanitizer complains.

## 2. Packet format

- [x] Specify version 0 in [protocol.md](protocol.md)
- [x] `src/core/wire/bytes.h`: read and write little-endian numbers
- [x] `src/core/wire/packet.c`: read and write the header, check every length
- [x] `src/core/wire/control.c`: read and write control messages
- [x] Tests and a fuzzer for the header
- [x] Tests for control messages

Done when the fuzzer runs for an hour without a crash.

## 3. Relay

- [ ] `src/relay/`: registration, channels and forwarding, first without encryption
- [ ] Second program `reco-relay` in the Makefile
- [ ] `--relay` replaces `--peer`, so that an endpoint cannot be given the address of the other
- [ ] Third computer in `tests/lab/lab.sh`, with client and host in separate networks

Done when client and host exchange packets in the lab although neither can reach the other directly.

## 4. TUN device, lab only

- [ ] `tun_open()` in `src/platform/tun_linux.c`, see [architecture.md](architecture.md#tun-device-on-linux)
- [ ] Loop: `reco0` to the relay, and the relay to `reco0`

Done when `make lab-check` reports ok for ping, port 3389 and memory errors.

## 5. Encryption

- [ ] Create key pairs, store the private key with permissions `0600`
- [ ] `src/core/crypto/noise.c`: handshake, checked against published Noise test vectors
- [ ] `src/core/crypto/session.c`: counter, replay window, new keys every 2 minutes
- [ ] Hop layer: the relay accepts only allowed keys
- [ ] Tunnel layer: end to end between client and host

Done when `make lab-check` says the content is not readable, also on the relay, and changed, repeated or
foreign packets are dropped in tests.

## 6. RDP between real computers

- [ ] Relay on a server, with a limit for unknown senders
- [ ] Timers from [protocol.md](protocol.md#timers-and-limits): Ping, register again after an interruption
- [ ] Real RDP session, see [guides/rdp.md](guides/rdp.md)

Done when an RDP session over a mobile hotspot runs for an hour.

## 7. Frontend and Windows

- [ ] Endpoint functions in the safe Rust API, `rust/reco`
- [ ] Frontend in Rust as a new crate in `rust/`: connect, disconnect, status, keys
- [ ] Windows: `udp_windows.c` and `tun_windows.c` with Wintun

Done when RDP to a Windows computer works with a few clicks.

## Later

Several hosts per client, choosing traffic by program, several relays, Raspberry Pi as gateway for a home
network.

A direct connection between endpoints is not planned: it would reveal their addresses to each other.
