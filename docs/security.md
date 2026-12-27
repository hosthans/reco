# Security

> [!WARNING]
> **In effect now:** pairing with a code instead of copied keys, encryption to the relay and end to end, and a
> code from the host for every new connection. **Not in effect:** nobody but the author has reviewed the
> cryptography code, and reco has only run on one computer and in tests. Do not rely on it for anything
> important yet.

## Who can do what

| Attacker | Can | Must not be able to |
| --- | --- | --- |
| Someone on the network path | record, drop and send packets | read, change or replay content |
| The relay, or someone who controls it | see who talks to whom, drop, delay and repeat packets | read or change content, pretend to be an endpoint |
| The other endpoint | use services reachable through the tunnel | learn our network address from reco |
| Anyone on the internet | send packets to the relay | use it to reach other computers |

## Protection

| Attack | Protection |
| --- | --- |
| Read the content | ChaCha20-Poly1305, keys known only to client and host |
| Change packets | authentication tag, wrong packets are dropped silently |
| Repeat recorded packets | counter with replay window, timestamp in handshakes |
| Pretend to be an endpoint | each side knows the public key of the other, never taken from the relay |
| Put itself between client and host while pairing | CPace with a code that does not pass the relay, one guess per code |
| Redirect traffic with a recorded packet | a new address counts only with a higher counter |
| Fake Closed or Opened | can interrupt, never changes tunnel keys |
| Pretend to be the relay | endpoints know the public key of the relay |
| Connect with a stolen client key | a code from the screen of the host, 10 wrong codes lock the host |
| Decrypt old recordings with a stolen key | temporary keys per handshake |
| Use the relay without permission | list of allowed pairs of public keys |

## What is not protected

- **The relay sees metadata:** addresses of both endpoints, their public keys, times and amounts of data.
- **Someone who watches both sides of the relay** can match packets by size and time.
- **Applications can reveal addresses themselves.** reco does not change the content of the tunnel.
  Some protocols send local addresses or computer names, and RDP is one of them.
- **Availability:** without the relay there is no connection.
- **An endpoint that is taken over** has full access to the tunnel. Limit it with a firewall on `reco0`.

reco comes on top of the login and encryption of RDP. It does not replace them.

## Known gaps

| Gap | Effect |
| --- | --- |
| Private keys are not locked into memory and core dumps are not disabled | someone with access to the computer may find them |
| A host forgets timestamps when it restarts | a recorded tunnel init gets a reply, but no session and no data |
| The relay forgets timestamps when it restarts | a recorded register init gets a reply, but no session |
| Register inits with faked addresses fill the limit of the relay | new registrations are delayed while the flood lasts |
| The host writes the code to its log output | whoever can read the log while the code is valid can use it with a stolen key |
| Changes in the list file of the relay need a restart | a removed key stays allowed until then |
| Someone who guesses the ticket of an invite or pair code (20 bits) and sends a packet first | the code is used up, a new one is needed; nothing is learned |
| A joined host is removed only by editing the list file of the relay | there is no command for it yet |
| A clock that jumps far ahead and back on the client | the host refuses new handshakes until it is restarted |

## Keys

- Every endpoint and the relay create their own long-term key pair on first use.
- Keys and pairings are stored in a directory of the user (`~/.config/reco`, on the relay
  `~/.config/reco-relay`), readable only by the owner. Never copy or commit these files.
- Public keys are exchanged only by [join and pairing](protocol.md#pairing) with a code. A key from the relay
  is never accepted without a code.
- Pass a code to the other computer yourself. Someone who sees it before you use it can take your place. The
  host shows who paired, so check it.
- The code is an argument of `reco join` and `reco connect`, so other users of that computer can see it in the
  process list while the command runs. It is used up by then.
- A lost or stolen computer: run `reco unpair` on the other one, which also removes the pair on the relay.
  A taken over relay can ignore this, so the removal on the endpoint is what counts.
- Cryptography comes from libsodium. Noise and CPace are written here and checked against published test
  vectors, the key confirmation of CPace only against itself. Test vectors do not prove safety, so let a second
  person review this code before it matters.
