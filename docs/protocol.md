# Protocol

Goal: someone could write a second implementation from this file alone.

**Status: specified for version 0, not implemented yet.** Version 0 is for development and may still
change. Version 1 is the first version that stays compatible, and it is set when the tunnel is used
outside the lab.

## Overview

There are two layers, and both use the same handshake:

| Layer | Between | Protects |
| --- | --- | --- |
| Hop | endpoint and relay | registration and control messages |
| Tunnel | client and host | handshake and data, unreadable for the relay |

```mermaid
sequenceDiagram
    participant C as Client
    participant R as Relay
    participant H as Host
    H->>R: Register init
    R->>H: Register reply
    H->>R: Control: Ping
    R->>H: Control: Pong
    C->>R: Register init
    R->>C: Register reply
    C->>R: Control: Open (host key)
    R->>C: Control: Opened
    R->>H: Control: Opened
    C->>R: Tunnel init
    R->>H: Tunnel init
    H->>R: Tunnel reply
    R->>C: Tunnel reply
    C->>R: Data
    R->>H: Data
```

## Constants

| Name | Value |
| --- | --- |
| Version | 0 |
| Byte order of all numbers | little-endian |
| Header | 16 bytes |
| Authentication tag | 16 bytes |
| Inner IP packet | 1280 bytes by default, 1420 at most |
| Largest reco packet | 1452 bytes |
| Default UDP port | 51820, the same as WireGuard |
| Replay window | 2048 packets |

An inner packet of 1420 bytes gives exactly 1500 bytes with an outer IPv6 header. Use more than 1280 only
if the whole path supports it.

## Header

Every packet starts with these 16 bytes. One UDP packet contains exactly one reco packet.

| Offset | Size | Field | Meaning |
| --- | --- | --- | --- |
| 0 | 1 | Type | see below |
| 1 | 1 | Version | `0` |
| 2 | 2 | Key ID | which handshake the keys come from |
| 4 | 4 | Channel | given by the relay, `0` in the hop layer |
| 8 | 8 | Counter | starts at 0 for each key, always `0` in handshakes |

Example: data packet, key ID `0x1234`, channel `0xA1B2C3D4`, counter 5.

```text
06 00 34 12 d4 c3 b2 a1 05 00 00 00 00 00 00 00
```

- The side that starts a handshake chooses a random **key ID**. The reply and all packets with the
  resulting keys repeat it. During a key change it tells the receiver which key to use.
- If the key ID is already in use in the same session or channel, the receiver drops the init. The next
  attempt uses a new one.
- Both endpoints use the same **channel** number, so the relay forwards packets unchanged.

## Packet types

| Value | Name | Layer | Content after the header | Total size |
| --- | --- | --- | --- | --- |
| 1 | Register init | Hop | Noise message 1 | exactly 120 |
| 2 | Register reply | Hop | Noise message 2 | exactly 64 |
| 3 | Control | Hop | encrypted control message, tag | exactly 72 |
| 4 | Tunnel init | Tunnel | Noise message 1 | exactly 120 |
| 5 | Tunnel reply | Tunnel | Noise message 2 | exactly 64 |
| 6 | Data | Tunnel | encrypted IP packet, tag | 32 to 1452 |

A data packet of 32 bytes has no content and serves as a keep-alive.

A receiver drops a packet without an answer if the type or version is unknown, the size is wrong, the
channel does not fit the layer, or the counter of a handshake is not 0.

## Handshake

`Noise_IK_25519_ChaChaPoly_BLAKE2b`, as in the [Noise specification](https://noiseprotocol.org/noise.html).
The endpoint starts in the hop layer, the client starts in the tunnel layer.

**Message 1**, 104 bytes:

| Offset | Size | Content |
| --- | --- | --- |
| 0 | 32 | temporary public key |
| 32 | 48 | long-term public key, encrypted, with tag |
| 80 | 24 | timestamp, encrypted, with tag |

**Message 2**, 48 bytes:

| Offset | Size | Content |
| --- | --- | --- |
| 0 | 32 | temporary public key |
| 32 | 16 | tag, the payload is empty |

The timestamp has 8 bytes: milliseconds since 1970. The sender always increases it, even if its clock does
not. The receiver drops an init whose timestamp is not newer than the last valid one from the same key.

**Prologue**, 12 bytes. It ties the handshake to version, layer, key ID and channel:

| Offset | Size | Content |
| --- | --- | --- |
| 0 | 4 | `reco` in ASCII |
| 4 | 1 | version |
| 5 | 1 | layer: `1` hop, `2` tunnel |
| 6 | 2 | key ID |
| 8 | 4 | channel |

Both sides stop the handshake if an X25519 result is all zeros.

## Encryption after the handshake

Applies to control and data packets.

| Topic | Rule |
| --- | --- |
| Algorithm | ChaCha20-Poly1305 (IETF) |
| Keys | one per direction, from Noise `Split()` |
| Nonce | 4 zero bytes, then the counter in 8 bytes |
| Additional data | the complete header of 16 bytes |
| Counter | increases by 1 for each packet, never repeats for the same key |

The receiver accepts a counter once, if it is at most 2047 below the highest one received. It updates the
window only after the tag was valid.

The side that answered a handshake sends nothing with the new keys until it has received a valid packet
with them. This proves that the init was not a recording. The other side therefore sends one packet
immediately after the reply: Ping or Open in the hop layer, data or a keep-alive in the tunnel layer.
Until then the old keys stay in use.

## Control messages

Every control message has 40 bytes before encryption. Fields that are not used are zero.

| Offset | Size | Field |
| --- | --- | --- |
| 0 | 1 | Kind |
| 1 | 1 | Reason |
| 2 | 2 | Reserved, zero |
| 4 | 4 | Channel |
| 8 | 32 | Public key of the other endpoint |

| Kind | Name | Direction | Uses | Meaning |
| --- | --- | --- | --- | --- |
| 1 | Ping | endpoint to relay | | keep the NAT mapping open |
| 2 | Pong | relay to endpoint | | answer to Ping |
| 3 | Open | client to relay | public key | request a channel to this host |
| 4 | Opened | relay to both | channel, public key | the channel is ready |
| 5 | Closed | relay to endpoint | reason, channel, public key | no channel, or it is gone |

| Reason | Meaning |
| --- | --- |
| 1 | the pair is not allowed |
| 2 | the other endpoint is not registered |

If a request fails, the channel in Closed is 0. A pair has at most one channel. Open for an existing channel
is allowed: the relay sends Opened to both again, with the same number. This also replaces lost messages.

## Timers and limits

| Event | Value |
| --- | --- |
| Repeat an unanswered init, Open or Ping | after 5 seconds, plus up to 1 second at random |
| Ping | every 25 seconds |
| Endpoint registers again | after 3 unanswered Pings |
| Relay forgets an endpoint | 90 seconds without a valid control message |
| New handshake in both layers | 120 seconds after the last one |
| Keys become invalid and are deleted | 180 seconds after their handshake |
| Highest counter | 2^60, then no more packets with this key |
| Keep-alive in the tunnel | received data, but sent nothing for 10 seconds |
| Client starts a new tunnel handshake | sent data, but received nothing for 15 seconds |
| Register inits accepted by the relay | 10 per second and IPv4 address or IPv6 /64, 1000 in total |

A repeated init is a new one, with a new temporary key, key ID and timestamp.

## Relay behaviour

1. The relay has a list of allowed pairs of public keys. It ignores register inits from other keys.
2. It finds the session of a control packet by source address, port and key ID.
3. It stores the address of an endpoint only after a valid control message with the new keys. A recorded
   register init sent from elsewhere therefore cannot redirect traffic.
4. It opens a channel when a client asks for it, the pair is allowed and both are registered. The number is
   random, not 0 and not in use.
5. For types 4 to 6 it checks the size, that the channel exists, and that the packet comes from the stored
   address and port of one of the two endpoints. It sends the packet unchanged to the other one.
6. It never puts the address of one endpoint into a message to the other.
7. A channel belongs to the public keys. It survives a new registration and a new address, and closes when
   the relay forgets one of the endpoints. The other one then receives Closed.

The relay does not authenticate each data packet. Someone who fakes a source address and guesses the
channel can make it forward garbage, which the receiving endpoint drops.

## Endpoint behaviour

1. It accepts packets only from the address of the relay.
2. The client sends Open after every registration, after Closed, and with every repeated tunnel init.
3. An endpoint ignores Opened if it is not configured for the public key in it.
4. The host accepts a tunnel init only if the long-term key in it belongs to the channel.
5. A new channel number replaces the old channel and its keys.
6. It drops an inner packet if its source is not the tunnel address of the other endpoint.
7. After a change of network it registers again. The tunnel keys stay valid.

## Reasons

| Decision | Reason |
| --- | --- |
| Little-endian | the same order as the nonce in Noise ChaChaPoly |
| Fixed sizes | simple checks, few ways to make mistakes in the parser |
| Replies not larger than requests | the relay cannot amplify an attack with faked addresses |
| Key ID in the header | no guessing between old and new keys |
| Same channel for both endpoints | the header stays unchanged and is authenticated end to end |

## Not in version 0

- **Padding:** packet sizes stay visible, to save bandwidth.
- **Cookies against floods of register inits:** the limits above protect the processor of the relay, but a
  flood with faked addresses can still block new registrations. Check this before running a public relay.
- **Several hosts behind one endpoint.**
