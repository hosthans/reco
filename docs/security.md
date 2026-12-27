# Security

> [!WARNING]
> This describes the target. Until the encryption step of the [roadmap](roadmap.md) is done, nothing here
> is in effect. Use reco in the test lab only.

## Who can do what

| Attacker | Can | Must not be able to |
| --- | --- | --- |
| Someone on the network path | record, drop and send packets | read, change or replay content |
| The relay, or someone who controls it | see who talks to whom, block traffic | read or change content, pretend to be an endpoint |
| The other endpoint | use services reachable through the tunnel | learn our network address from reco |
| Anyone on the internet | send packets to the relay | use it to reach other computers |

## Protection

| Attack | Protection |
| --- | --- |
| Read the content | ChaCha20-Poly1305, keys known only to client and host |
| Change packets | authentication tag, wrong packets are dropped silently |
| Repeat recorded packets | counter with replay window, timestamp in handshakes |
| Pretend to be an endpoint | each side knows the public key of the other |
| Pretend to be the relay | endpoints know the public key of the relay |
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

## Keys

- Every endpoint and the relay have one long-term key pair.
- Private keys stay on the computer, in a file with permissions `0600`. Never commit them.
- Exchange public keys over a channel you trust, not through the relay.
- Cryptography comes from libsodium. The Noise handshake is checked against published test vectors.
