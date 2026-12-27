# Roadmap

Two rules: no internet before encryption, and each step ends with a test.

| Step | Result | State |
| --- | --- | --- |
| 1 | UDP between two computers | done |
| 2 | Packet format | done |
| 3 | Relay, lab only | in progress |
| 4 | End-to-end encryption | in progress, lab run missing |
| 5 | Encryption to the relay, changing addresses | in progress, 5d and 5g missing |
| 6 | Pairing with a code, code per connection | done, lab run missing |
| 7 | TUN device | |
| 8 | RDP between real computers | |
| 9 | Frontend and Windows | |

Until step 5 is done, reco stays in the test lab. Each box is small enough for one sitting and ends with a
commit and `make check`.

## 1. UDP between two computers

- [x] `udp_open()` in `src/platform/udp_linux.c`
- [x] `epoll` loop that receives and answers in `src/endpoint/tunnel_linux.c`
- [x] Leave the loop on SIGINT and SIGTERM with `signalfd`
- [x] Send more than one packet and count the answers

Done when both sides exchange 10,000 packets in the lab and no sanitizer complains.

## 2. Packet format

- [x] Specify version 0 in [protocol.md](protocol.md)
- [x] `src/core/wire/bytes.h`: read and write little-endian numbers
- [x] `src/core/wire/packet.c`: read and write the header, check every length
- [x] `src/core/wire/control.c`: read and write control messages
- [x] Tests and a fuzzer for the header
- [x] Tests for control messages

Done when the fuzzer runs for an hour without a crash.

## 3. Relay, lab only

First built without encryption to the relay, which step 5 adds.

- [x] Registration, channels and forwarding in `src/relay/relay.c`
- [x] Second program `reco-relay` in the Makefile
- [x] `--relay` replaces `--peer`, the protocol logic of the endpoint is in `src/endpoint/handler.c`
- [x] Ping is answered, Open leads to Opened, data packets pass the channel
- [x] **3a** `handler.c`: states *registering*, *registered*, *connected*. Register once, then Ping every 25 s,
      register again after 3 missing Pongs. The current time is passed in, so tests need no waiting
- [x] **3b** `relay.c`: `last_seen` per endpoint, forget after 90 s, send Closed with reason 4
- [x] **3c** `control.c`: kind 6 Close and reasons 3 and 4, with tests
- [x] **3d** `relay.c` and `handler.c`: [closing](protocol.md#closing), also on Ctrl+C
- [ ] **3e** `tests/lab/lab.sh`: third computer for the relay, client and host in separate networks. Written,
      `lab.sh relay-check` has not run yet

Done when client and host exchange packets in the lab although neither can reach the other directly, and a
closed connection can be opened again.

## 4. End-to-end encryption

Public keys are copied by hand in this step. Pairing follows in step 6.

- [x] **4a** `src/platform/keys_linux.c`: create a key pair, store the private key with permissions `0600`,
      commands `reco keygen` and `reco pubkey`
- [x] **4b** `src/core/crypto/noise.c`: Noise IK handshake, checked against published test vectors
- [x] **4c** `src/core/crypto/session.c`: encrypt and decrypt, counter and replay window
- [x] **4d** `handler.c`: tunnel handshake with the stored key of the other side, encrypted data
- [x] **4e** Timestamps, new keys every 2 minutes, delete keys on Close
- [x] **4f** `tests/unit/test_hostile_relay.c`: a relay that swaps keys, changes, repeats and invents packets.
      All of it must be rejected
- [x] **4g** Fuzzer for the handshake messages, `fuzz/fuzz_noise.c`
- [ ] **4h** `lab.sh relay-check` passes, and both fuzzers run for an hour

Done when the tests with the hostile relay pass and the lab shows no readable content on the relay.

## 5. Encryption to the relay, changing addresses

The public key of the relay and the lists on the relay are filled by hand until step 6.

- [x] **5a** Hop handshake between `handler.c` and `relay.c`, encrypted control messages
- [x] **5b** `relay.c`: stored list of joined keys and allowed pairs
- [x] **5c** `relay.c`: find sessions by key ID and tag, take over an address only with a higher counter
- [ ] **5d** `handler.c`: Ping at once after a change of network
- [x] **5e** Limit for register inits per address
- [x] **5f** Remove the interim format
- [ ] **5g** Lab: change the address of client and host during a connection

Done when nothing without a key gets an answer, and a connection survives a change of address.

## 6. Pairing with a code

See [pairing](protocol.md#pairing) and [code per connection](protocol.md#code-per-connection).

- [x] **6a** `src/core/crypto/cpace.c`, checked against the test vectors of the CPace draft
- [x] **6b** `src/core/crypto/code.c`: create, format and normalize codes
- [x] **6c** `packet.c`: types 7 to 12, with tests and fuzzer
- [x] **6d** `reco-relay invite` and `reco join` for the host
- [x] **6e** `control.c`: kinds 7 to 11 (Allow, Allowed, Revoke, Offer, Slot)
- [x] **6f** `reco host`, `reco connect`, `reco unpair <name>`, stored peers
- [x] **6g** Code per connection with token for new keys (`src/endpoint/access.c`)
- [x] **6h** Tests: wrong code, code used twice, expired code, hostile relay during pairing

Done when a host that joined the relay and a new client are connected with one code, and every later
connection needs the code that the host shows.

## 7. TUN device, lab only

- [ ] `tun_open()` in `src/platform/tun_linux.c`, see [architecture.md](architecture.md#tun-device-on-linux)
- [ ] Loop: `reco0` to the relay, and the relay to `reco0`

Done when `make lab-check` reports ok for ping, port 3389 and memory errors.

## 8. RDP between real computers

- [ ] Relay on a server, run as its own user without root
- [ ] Decide how long the relay keeps addresses in its log
- [ ] Review of the cryptography by a second person
- [ ] Real RDP session, see [guides/rdp.md](guides/rdp.md)

Done when an RDP session over a mobile hotspot runs for an hour.

## 9. Frontend and Windows

- [ ] Endpoint functions in the safe Rust API, `rust/reco`
- [ ] Frontend in Rust as a new crate in `rust/`: connect, disconnect, status, keys
- [ ] Windows: `udp_windows.c` and `tun_windows.c` with Wintun

Done when RDP to a Windows computer works with a few clicks.

## Later

Several hosts per client, choosing traffic by program, several relays, Raspberry Pi as gateway for a home
network.

A direct connection between endpoints is not planned: it would reveal their addresses to each other.
