# Protocol

Version 0, may still change. Exact layouts are in `src/core`.

## Parts

Client and host both connect to the relay over UDP (port 51820 unless the relay is set to another one), never to each other. The relay is **not
trusted**: it forwards packets, but cannot read or change the tunnel.

| Layer | Between | Protects |
| --- | --- | --- |
| Hop | endpoint and relay | registration and control messages |
| Tunnel | client and host | IP packets, end to end |

## Packets

A header of 16 bytes: type, version, key ID, channel, counter. All numbers are little-endian.

| Type | Packet |
| --- | --- |
| 1, 2 | register: handshake with the relay |
| 3 | control: ping, open and close channels, manage pairs |
| 4, 5 | handshake between client and host |
| 6 | data: one encrypted IP packet |
| 7 to 9 | join: a new host and the relay |
| 10 to 12 | pair: a new client and the host |
| 13 | cookie: proof of the sender address |

## Encryption

- Handshake: `Noise_IK_25519_ChaChaPoly_BLAKE2b`, in both layers, new keys every 2 minutes.
- Packets: ChaCha20-Poly1305. The header is authenticated, a replay window rejects repeated packets.
- The public key of the other side comes only from pairing, never from the relay.

## Pairing

A code `TTTT-XXXX-XXXX` is passed on by the user. `TTTT` tells the relay which offer is meant, the rest is
secret. CPace turns it into a shared key, so an attacker gets one guess per code.

1. `reco-relay invite` creates a code for a new host (10 minutes).
2. The host creates a code for a new client (5 minutes). A person on the host has to allow the client.
3. Every later connection needs a 6 digit code, sent inside the tunnel: the one shown by the host, or, if set up
   on the host, that of an authenticator app (RFC 6238, SHA-1, 30 seconds, each step only once).

## Connection

1. Both register and ping the relay.
2. The client opens a channel to the host, the relay gives it a number.
3. Client and host do their handshake through the channel, then exchange data.

The relay forwards data unchanged and never tells one side the address of the other.

Only the client opens connections. Of the packets from the other side it accepts TCP that belongs to an
existing connection, UDP answers to what it sent in the last 5 minutes, and ICMP echo replies and errors.

## Limits

The relay sees addresses, public keys, times and sizes. Programs inside the tunnel may send local addresses
or computer names themselves.
