# Roadmap

Two rules: no internet before encryption, and each step ends with a test.

## 1. UDP between two computers

- [ ] `udp_open()` in `src/app/udp_linux.c`
- [ ] `epoll` loop with `signalfd` in `src/app/tunnel_linux.c`

Done when both sides exchange 10,000 packets in the lab and no sanitizer complains.

## 2. Tunnel without encryption, lab only

- [ ] `tun_open()` in `src/app/tun_linux.c`
- [ ] Loop: `reco0` to UDP, and UDP to `reco0`

Done when `make lab-check` reports ok for ping, port 3389 and memory errors.

## 3. Packet format

- [ ] Fill in [protocol.md](protocol.md)
- [ ] `src/core/packet.c`: read and write packets, check every length
- [ ] Unit tests and a fuzzer

Done when the fuzzer runs for an hour without a crash.

## 4. Encryption

- [ ] Create key pairs, store the private key with permissions 0600
- [ ] `src/core/noise.c`: handshake, checked against published Noise test vectors
- [ ] `src/core/session.c`: counter, replay window, new keys every 2 minutes
- [ ] Learn a new address of the other side only from an authentic packet

Done when `make lab-check` says the content is not readable, and changed, repeated or foreign
packets are dropped in tests.

## 5. RDP between two real computers

- [ ] Keep-alive every 25 seconds, new handshake after an interruption
- [ ] Real RDP session through the tunnel, see [tunnel.md](tunnel.md)

Done when an RDP session over a mobile hotspot runs for an hour.

## Later

Relay server, change of network without interruption, direct connection, Raspberry Pi as gateway
for the whole home network, Windows version.
