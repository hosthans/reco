# reco

reco is an open source project for **encrypted tunnels between two computers through a relay server**.
Neither side learns the IP address of the other, and the relay cannot read the traffic. Use it for Remote
Desktop, file shares and other programs, also for devices in the network of the host.

> Early version for Linux, macOS and Windows. No second person has reviewed the cryptography.
> Build for Windows and macOS was built with LLMs and was reviewed by hosthans. 

## Install

Download the `.run` file from the releases and start it:

```bash
sh reco-0.2.0-linux-x86_64.run                    # computer: a window guides you
sh reco-0.2.0-linux-x86_64.run relay my-server    # server: needs UDP port 51820 open
sh reco-0.2.0-linux-x86_64.run uninstall
```

## Use

1. On the server: `sudo reco-relay invite office` prints a link for the host.
2. On the host: open reco, tab **Host**, enter the link, then **Open connection**.
3. On the client: open reco, tab **Client**, enter the link of the host.
4. On the host: allow the client. Later connections need the code that the host shows.

The host is `10.77.0.1`, the client `10.77.0.2`. `sudo reco-relay help` lists the server commands.

## macOS

Host and client work as on Linux. The server (relay) needs Linux.

Open `reco-VERSION-macos-arm64.dmg` and then **Install reco**. Under **Customize** you can let the client reach
devices in the network of a host (later: `sudo reco-share on|off|status`). Start reco from the Applications
folder. **Uninstall reco** in the same disk image removes it, keys stay.

If the macOS firewall runs in stealth mode, a Mac host answers no ping from the client and forwards none.
Other connections work.

The package is not signed by Apple yet: after a download, allow it in System Settings, Privacy & Security.

To build it: `brew install libsodium pkg-config librsvg`, then

```bash
make pkg
```

## Windows

Host and client work as on Linux, on 64-bit Windows 10 or 11. The server (relay) needs Linux.

Run `reco-VERSION-windows-x86_64-setup.exe`. It installs the programs, the tunnel driver Wintun and the reco
service, which creates the tunnel so that the window needs no administrator rights. Under components you can
let the client reach devices in the network of a host (later, as administrator: `reco share on|off|status`).
Sharing uses Windows NAT, which not every edition has. It follows the computer into other networks.

Keys stay in `%ProgramData%\reco`. The service creates them, so `--state` there names a set of keys and does not
move them into that directory. Besides administrators, only the user who installed reco may use it.

The installer is not signed: Windows SmartScreen asks before it starts.

## Develop

Needs a C compiler, libsodium, pkg-config and Rust.

| Command | Does |
| --- | --- |
| `make` | build the programs |
| `make check` | run the tests |
| `make lab-check` | test the tunnel between virtual computers |
| `make portable` | build the installer in an Ubuntu system |

How it works: [protocol](docs/protocol.md). Rules for changes: [CONTRIBUTING.md](CONTRIBUTING.md).
