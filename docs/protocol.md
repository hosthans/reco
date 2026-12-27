# Protocol

Goal: someone could write a second implementation from this file alone.

**Status: specified for version 0.** Implemented are the packet header, the control messages of kinds 1 to 6,
the relay logic, the **hop layer** between endpoint and relay and the **tunnel layer** between client and host,
both with their handshake, join, pairing and the code per connection. Version 0 is for
development and may still change. Version 1 is the first version that stays compatible, and it is set when the
tunnel is used outside the lab.

## Trust

The relay is **not trusted**. Assume that someone else controls it. Then it may drop, delay, repeat and
invent packets, and it sees addresses, public keys, times and sizes. It must still not be able to read or
change tunnel content or to act as one of the endpoints. Every rule below follows from this:

- An endpoint takes the public key of the other endpoint **only from its own storage**, filled by
  [pairing](#pairing). A key in a message from the relay only selects a stored key.
- Data flows only after a tunnel handshake between client and host. There is no unencrypted fallback.
- Messages from the relay, such as Opened or Closed, never create, change or replace tunnel keys.

## Overview

Once paired, there are two layers, and both use the same handshake:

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
| Pairing tag | 64 bytes |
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
| 4 | 4 | Channel | given by the relay, `0` in the hop layer, the code number in join and pair packets |
| 8 | 8 | Counter | starts at 0 for each key, `0` in handshakes, join and pair packets. Register init, Join start and Pair start carry the [cookie](#cookies) here |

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
| 7 | Join start | Join | see [pairing](#pairing) | exactly 176 |
| 8 | Join reply | Join | see pairing | exactly 176 |
| 9 | Join confirm | Join | see pairing | exactly 80 |
| 10 | Pair start | Pair | see pairing | exactly 176 |
| 11 | Pair reply | Pair | see pairing | exactly 176 |
| 12 | Pair confirm | Pair | see pairing | exactly 80 |
| 13 | Cookie | relay to endpoint | none, the cookie is in the counter field | exactly 16 |

Join is between a new host and the relay. Pair is between host and a new client, forwarded by the relay.

A data packet of 32 bytes has no content and serves as a keep-alive.

A receiver drops a packet without an answer if the type or version is unknown, the size is wrong, the
channel does not fit the layer, or the counter is not 0 in types 2, 4, 5, 8, 9, 11 and 12. The channel
must be 0 in types 1 to 3 and must not be 0 in types 4 to 12. A Cookie repeats key ID and channel of the
request, and its counter is not 0.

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

## Cookies

Register init, Join start and Pair start can come from anyone, with a faked address. The relay processes 20
of them per second without proof. After that it answers with a Cookie packet, which is not larger than the
request and needs no memory in the relay. The endpoint stores the cookie and sends the request again with the
cookie in the counter field, and puts it into later requests too. Only the real owner of an address receives
the cookie, so requests with a valid cookie are limited per address, and faked senders cannot use up that
limit.

The cookie is the first 8 bytes of BLAKE2b with a random key of the relay over IPv4 address, port and the
number of the current 2 minutes. The relay also accepts the one of the 2 minutes before. It sets the counter
field to 0 before it processes or forwards the request.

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
| 6 | Close | endpoint to relay | channel, public key | end this channel |
| 7 | Allow | host to relay | public key | admit this client |
| 8 | Allowed | relay to host | public key | the client can register and use Open |
| 9 | Revoke | endpoint to relay | public key | remove the pair, close its channel, answered with Closed reason 1 |
| 10 | Offer | host to relay | | request a ticket for pairing |
| 11 | Slot | relay to host | channel | the ticket, valid for 5 minutes |

| Reason | Meaning |
| --- | --- |
| 1 | the pair is not allowed |
| 2 | the other endpoint is not registered |
| 3 | the other endpoint closed the channel |
| 4 | the relay forgot the other endpoint |

If a request fails, the channel in Closed is 0. A pair has at most one channel. Open for an existing channel
is allowed: the relay sends Opened to both again, with the same number. This also replaces lost messages.

## Closing

1. Either endpoint sends Close with the channel number and the public key of the other one. An endpoint
   also does this when the user stops it.
2. The relay checks that the sender belongs to this channel. It deletes the channel and sends Closed with
   reason 3 to **both**. For the sender this is the confirmation. If the channel no longer exists, the
   sender gets the same answer.
3. The sender deletes its tunnel keys **before** it sends Close, and sends Close up to 4 times until
   Closed arrives. The other endpoint deletes its tunnel keys when Closed arrives.
4. The next connection starts with Open, gets a new channel number and needs a new tunnel handshake.

A relay that keeps the channel anyway gains nothing: the sender has no keys for it anymore.

## Pairing

Pairing replaces copying keys by hand. A short code, passed on by the user, is turned into a shared secret
with **CPace** ([draft-irtf-cfrg-cpace-21](https://datatracker.ietf.org/doc/draft-irtf-cfrg-cpace/), suite
CPACE-RISTR255-SHA512, initiator-responder). An attacker gets **one guess per code** and cannot test
guesses against a recording.

Only the host is registered at the relay by its owner. A client is admitted by the host that it pairs with.

| Step | Command | Result |
| --- | --- | --- |
| Invite | `reco-relay invite` on the relay | a code for one new host, valid for 10 minutes |
| Join | `reco join <relay ip:port> <code>` on the host | host and relay store the public key of each other |
| First connection | `reco host` on the host | shows a pair code, valid for 5 minutes |
| | `reco connect <relay ip:port> <code>` on the client | client and host store each other's key, the host sends Allow, the client connects |
| Later | `reco host` and `reco connect` | see [code per connection](#code-per-connection) |

### Code

`TTTT-XXXX-XXXX`, such as `R8F2-K7QM-4TXR`.

- The **ticket** `TTTT` is public: 20 random bits, chosen by the relay, never 0. It is the channel field of the
  join or pair packets and tells the relay which offer is meant.
- The 8 **characters** are secret, 40 random bits in Crockford Base32. They are chosen by the side that
  shows the code and never sent. For pairing, the relay does not know them.
- Input is normalized: upper case, hyphens removed, `O` read as `0`, `I` and `L` read as `1`.

### Messages

The side that types the code starts.

| Packet | Offset after header | Size | Content |
| --- | --- | --- | --- |
| Start, 176 bytes | 0 | 16 | session id, random |
| | 16 | 32 | Ya |
| | 48 | 32 | ADa, long-term public key of the initiator |
| | 80 | 80 | zero, so that the reply is not larger |
| Reply, 176 bytes | 0 | 32 | Yb |
| | 32 | 64 | ADb: public key of the responder, then public key of the relay |
| | 96 | 64 | tag Tb |
| Confirm, 80 bytes | 0 | 64 | tag Ta |

In a join the relay is the responder and both keys in ADb are its own. In a pairing the host is the responder:
so the client learns the relay key from the host, authenticated by the code.

### Computation

| Value | Definition |
| --- | --- |
| PRS | the 8 normalized characters, ASCII |
| CI | `reco`, version (1 byte), purpose (1 byte: `1` join, `2` pair), ticket (4 bytes) |
| sid | the session id from Start |
| g, ya, Ya, yb, Yb, K, ISK | as in the CPace draft |
| mac_key | SHA-512(`CPaceMac` \|\| sid \|\| ISK) |
| Ta | HMAC-SHA-512(mac_key, lv_cat(Ya, ADa)) |
| Tb | HMAC-SHA-512(mac_key, lv_cat(Yb, ADb)) |

libsodium provides `crypto_core_ristretto255_from_hash`, `crypto_core_ristretto255_scalar_random`,
`crypto_scalarmult_ristretto255`, `crypto_hash_sha512` and `crypto_auth_hmacsha512`. The implementation is
checked against the test vectors in appendix B.3 of the draft.

### Rules

1. Abort if Ya or Yb is not a valid element or K is the neutral element.
2. Compare tags in constant time. Store a key only after the tag of the other side was valid.
3. A code is **used up** as soon as its owner has answered one Start, whether it succeeds or not. A repeated,
   identical Start gets the identical reply, so that lost packets do not break pairing.
4. Never use a scalar twice. Delete code, scalar, K, ISK and mac_key afterwards.
5. A stored key is never replaced silently. Pairing again with a known name needs an explicit removal first.
6. After success the host sends Allow with the key of the client. The relay then accepts register inits from
   this key and Open from this client to this host. It accepts Offer and Allow only from joined hosts.
7. The initiator of a join or pairing has no other acknowledgement than its registration: it sends Confirm
   again before every register init until the relay answers, at most 12 times.
8. A client that finds a wrong tag in the reply stops at once and accepts no second reply. It sends a Confirm
   of zeros, so that the host shows a new code right away.
9. A host gives up after 3 failed or expired pair codes in a row. It ignores Slot while a code is open.
10. A host stores the new client when Allowed arrives. A client stores the host when it is registered.

A join code is checked by the relay, so only invited hosts can register. A pair code is checked by
the two endpoints, so the relay cannot put its own key in between without guessing the code.

Pair packets are not protected by the hop layer. The relay forwards a Pair start from an unknown sender only
if its ticket belongs to an open offer, and only once. Someone who guesses a ticket can use up the offer, but
learns nothing and is not admitted without Allow from the host.

### Allowing the client

The right code is not enough: the host shows the fingerprint of the new client, the first 8 bytes of its
public key, and a person has to allow it. Only then the host stores the key and sends Allow. No answer within
45 seconds means no. A rejected client counts as a failed pairing.

## Code per connection

The stored key proves **which computer** asks. A code shown by the host proves that someone who sees the host
wants this connection **now**. It travels inside the encrypted tunnel, so the relay never sees it.

Inside the tunnel, a message that starts with the byte `0` is a message of reco. IP packets start with `4` or
`6` in the upper half of the first byte.

| Byte 0 | Byte 1 | Content after byte 2 | From | Meaning |
| --- | --- | --- | --- | --- |
| 0 | 1 | 6 ASCII digits | client | this is the code |
| 0 | 2 | 32 bytes token | host | accepted |
| 0 | 3 | 1 byte: attempts left | host | wrong code |
| 0 | 4 | 32 bytes token | client | continue after new keys |
| 0 | 5 | | host | a code is needed, the host shows one |

1. With new tunnel keys the client sends Continue with its token, or 32 zero bytes if it has none for this
   channel. Without an answer it repeats this after 5 seconds.
2. The host accepts the right token. Otherwise it answers Needed, creates 6 random digits for this channel and
   shows them. Until then it drops all other content.
3. A code is valid for 5 minutes and 3 attempts. After that the host sends Close. The next channel gets a new
   code.
4. After 10 wrong codes in a row, over all connections, the host creates no more codes until it is restarted.
   A stolen long-term key therefore gives 10 attempts against 1,000,000 codes.
5. With Accepted the host hands out a random token of 32 bytes. Both keep it only in memory, together with the
   channel number.
6. Every new pair of tunnel keys starts unaccepted. A stolen long-term key is therefore not enough to take
   over a running connection.
7. Close, Closed or a restart of either program delete the token.
8. The first connection within 60 seconds after pairing is accepted without a second code.

## Stored data

| Who | What | Notes |
| --- | --- | --- |
| Endpoint | own key pair | created on first use, permissions `0600` |
| Endpoint | relay address and relay public key | from join |
| Endpoint | name, public key and role of each paired endpoint | from pairing, permissions `0600` |
| Relay | own key pair | permissions `0600` |
| Relay | public keys of hosts and their clients, allowed pairs | from join and Allow |
| Relay | the open invite code | deleted as soon as a join start was answered |

## Timers and limits

| Event | Value |
| --- | --- |
| Repeat an unanswered init, Open or Ping | after 5 seconds, plus up to 1 second at random |
| Ping | every 25 seconds |
| Client gives up a first tunnel handshake | after 3 unanswered tunnel inits |
| Repeat an unanswered Close | after 1 second, 4 times in total |
| Endpoint registers again | after 3 unanswered Pings |
| Relay forgets an endpoint | 90 seconds without a valid control message |
| New handshake in both layers | 120 seconds after the last one |
| Keys become invalid and are deleted | 180 seconds after their handshake |
| Highest counter | 2^60, then no more packets with this key |
| Keep-alive in the tunnel | sent nothing for 10 seconds |
| Client starts a new tunnel handshake | received nothing for 25 seconds |
| Register inits accepted by the relay | 20 per second without a cookie; with one, 10 per second and IPv4 address, 1000 in total |
| Ping at once, not after 25 seconds | the local network changed, or data got no answer for 5 seconds |
| Join code becomes invalid | 10 minutes |
| Pair code becomes invalid | 5 minutes |
| Join or pair start accepted by the relay | the same limit as for register inits |

A repeated init is a new one, with a new temporary key, key ID and timestamp.

## Relay behaviour

1. The relay has a list of joined public keys and a list of allowed pairs. It ignores register inits from
   other keys. It fills both lists through join and Allow and stores them in a file with the lines
   `host <public key>`, `client <public key>` and `pair <client key> <host key>`. A pair has a direction.
2. It finds the session of a control packet by **key ID and a valid tag**, not by address. If several
   sessions use the same key ID, it tries each of them.
3. It takes over the source address and port of a control packet only if the tag is valid and the counter is
   **higher than every counter before** in this session. This covers the first packet after the handshake
   and a later change of address. A recorded or delayed packet therefore cannot redirect traffic.
4. It opens a channel when a client asks for it, the pair is allowed and both are registered. The number is
   random, not 0 and not in use.
   A host can have at most 4 clients.
5. For types 4 to 6 it checks the size, that the channel exists, and that the packet comes from the stored
   address and port of one of the two endpoints. It sends the packet unchanged to the other one. These
   packets never change a stored address.
6. It never puts the address of one endpoint into a message to the other.
7. A channel belongs to the public keys. It survives a new registration and a new address. It ends with
   Close, with Revoke, or when the relay forgets one of the endpoints. The other one then receives Closed.

The relay does not authenticate each data packet. Someone who fakes a source address and guesses the
channel can make it forward garbage, which the receiving endpoint drops.

After a change of address, data packets from the new address are dropped until the next Ping arrived.

A host or client that is removed by command gets Closed with reason 1 for its open channels, as does the other
side. Its sessions are deleted at once.

## Endpoint behaviour

1. It accepts packets only from the address of the relay.
2. It registers once. Then it sends Ping every 25 seconds and registers again only after 3 unanswered Pings.
3. The client sends Open after every registration, after Closed with reason 4, and with every repeated
   tunnel init. After Closed with reason 2 it tries again
   after 5 seconds. After Close or Closed with reason 3 it sends Open only when the user connects again.
4. An endpoint ignores Opened if it is not paired with the public key in it.
5. Host and client accept a tunnel handshake only with the **stored** key of the other side. The host also
   checks that this key belongs to the channel.
6. A new channel number replaces the old channel and its keys.
7. It drops an inner packet unless one end is the tunnel address of the client and the other the tunnel
   address of the host or a network that was given with `--route`. Both sides check this.
8. After a change of network it sends Ping at once. The tunnel keys stay valid.

## Reasons

| Decision | Reason |
| --- | --- |
| Little-endian | the same order as the nonce in Noise ChaChaPoly |
| Fixed sizes | simple checks, few ways to make mistakes in the parser |
| Replies not larger than requests | the relay cannot amplify an attack with faked addresses |
| Key ID in the header | no guessing between old and new keys |
| Same channel for both endpoints | the header stays unchanged and is authenticated end to end |
| Relay is not trusted | a server can be taken over without the owners noticing |
| CPace for pairing | a short code is enough, libsodium has the building blocks, test vectors exist |
| Sessions found by key ID and tag | an endpoint keeps its session when its address changes |

## Not in version 0

- **Padding:** packet sizes stay visible, to save bandwidth.
- **Several hosts behind one endpoint.**
