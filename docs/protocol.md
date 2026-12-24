# Protocol

Status: draft. Fill this in during step 3, before writing `src/core/packet.c`.
Goal: someone could write a second implementation from this file alone.

## Decided

- Transport: UDP, one tunnel packet per UDP packet
- Content of a data packet: one complete IP packet, at most 1280 bytes
- Handshake: `Noise_IK_25519_ChaChaPoly_BLAKE2b`
- The packet counter is the nonce, the header is authenticated as additional data

## Open

| Question | Decision |
| --- | --- |
| Byte order of numbers | |
| Size of the receiver ID | |
| Size of the counter | |
| How does a version change look on the wire? | |
| Largest packet | |
| What happens with an unknown packet type? | |

## Packet types

| Value | Name | Sent when |
| --- | --- | --- |
| | Handshake 1 | |
| | Handshake 2 | |
| | Data | |
| | Server message | |

## Layout

One table per packet type.

| Offset | Size | Field | Meaning |
| --- | --- | --- | --- |
| 0 | | | |
