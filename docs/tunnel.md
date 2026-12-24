# The tunnel

First description of what we build and why. Details of the packets belong in [protocol.md](protocol.md),
the order of work in [roadmap.md](roadmap.md).

## Goal

Two computers in different places behave as if a network cable connected them. Remote Desktop (RDP),
SSH or file sharing run through that connection without being changed. Nobody on the way can read or
alter the content.

| Role | Who | Address in the tunnel |
| --- | --- | --- |
| host | the computer you want to control, runs the RDP server | `10.77.0.1` |
| client | the computer you sit at, runs the RDP client | `10.77.0.2` |

After the start both sides are equal: each can send at any time. The roles only decide who calls first.

## How it works

```text
 client                                                       host
+------------------+                                 +------------------+
| RDP client       |                                 | RDP server :3389 |
|   | TCP          |                                 |   ^ TCP          |
|   v              |                                 |   |              |
| reco0 10.77.0.2  |                                 | reco0 10.77.0.1  |
|   | IP packet    |                                 |   ^ IP packet    |
|   v              |                                 |   |              |
| reco: encrypt    |                                 | reco: decrypt    |
|   | UDP          |            Internet             |   ^ UDP          |
|   +--------------+---------------------------------+---+              |
+------------------+   sees only encrypted UDP       +------------------+
```

1. The RDP client connects to `10.77.0.1`. The system routes that to the virtual network card `reco0`.
2. `reco` reads the complete IP packet from `reco0`, encrypts it and sends it to the other computer over UDP.
3. There `reco` checks and decrypts it and writes the IP packet into its own `reco0`.
4. The system delivers it to the RDP server as if it came from the local network. Answers take the same way back.

`reco` does not know anything about RDP. It moves IP packets, so every other program works too.

## Decisions

| Decision | Reason |
| --- | --- |
| Tunnel IP packets (TUN), not a single port | RDP uses TCP and UDP on port 3389, both work without extra code |
| UDP as transport | TCP inside TCP gets very slow after packet loss, because both layers repeat data |
| No own retransmission | TCP inside the tunnel already does that |
| MTU 1280 inside the tunnel | see below |
| Encryption in the C core, sockets outside | the same core works for Linux, Windows and Rust |

### Why MTU 1280

Every packet gets longer on its way. With an assumed header of 16 bytes:

| Part | Bytes |
| --- | --- |
| IP packet from the tunnel | 1280 |
| reco header (type, receiver, counter) | 16 |
| authentication tag | 16 |
| UDP header | 8 |
| outer IP header, IPv6 is the larger one | 40 |
| **Sum** | **1360** |

That leaves room below the usual 1500, also for DSL and mobile networks. 1280 is also the smallest value
that IPv6 allows, so a smaller one would rule out IPv6 inside the tunnel.

## Security

What an attacker on the way must not be able to do, from step 4 on:

| Attack | Protection |
| --- | --- |
| Read the content | ChaCha20-Poly1305 with fresh keys per session |
| Change packets | authentication tag, wrong packets are dropped silently |
| Send recorded packets again | counter and replay window |
| Pretend to be one of the computers | each side knows the public key of the other |
| Decrypt old recordings with a stolen key | temporary keys per handshake |

Not hidden: that both computers talk to each other, when, and how much.

> **Until step 4 the tunnel is not encrypted. Use it in the test lab only, never over the internet.**

RDP keeps its own login and encryption. The tunnel comes on top, it does not replace them.

## RDP through the tunnel

This works as soon as step 2 is done in the lab, and between real computers after step 4.

**On the host**

- Windows: Remote Desktop needs the Pro edition or higher. Home cannot be an RDP server.
- Linux with GNOME: Settings, System, Remote Desktop.
- Allow port 3389 in the firewall only for the tunnel, not for the internet. Do not forward 3389 in the router.
- Keep Network Level Authentication switched on, and use a strong password.

**On the client** (Arch: package `freerdp`)

```bash
nc -zv 10.77.0.1 3389                       # does the port answer?
xfreerdp3 /v:10.77.0.1 /u:NAME /dynamic-resolution
```

**If it does not work**

| Symptom | Look at |
| --- | --- |
| `ping 10.77.0.1` fails | tunnel is down, or UDP 51820 is blocked at the host |
| ping works, port 3389 does not | RDP server is off, or the firewall blocks it on `reco0` |
| connects, then the picture freezes | MTU, try `--mtu 1200` for a test (IPv4 only) |

## Which computer runs reco

| Where is the RDP server? | Where does reco run? | Needs |
| --- | --- | --- |
| Linux computer | on that computer | steps 1 to 4 |
| Windows computer, a Raspberry Pi in the same network | on the Pi, it forwards to Windows | steps 1 to 4, and forwarding |
| Windows computer alone | on Windows | Windows version with Wintun |

## Reaching the host

One side must be reachable for the first packet. At home that means:

- **For now:** a port forwarding for UDP 51820 to the host. Many mobile and some fixed connections
  have no public IPv4 address, then this is not possible.
- **Later:** both sides call a small relay server, no port forwarding needed. It only passes on
  encrypted packets and has no keys.

## Open questions

- [ ] Is the RDP host Linux or Windows? This decides the table above.
- [ ] Does the home connection have a public IPv4 address?
- [ ] IPv6 as outer transport from the start, or later?
