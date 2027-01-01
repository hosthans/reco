<p align="center">
  <img src="packaging/icons/reco.png" alt="reco logo" width="128">
</p>

<p align="center">
  <a href="mailto:me@hannes-weber.de?subject=Pre-Release%20Test%20Access">
    Contact me for test access
  </a>
  to try the pre-release version.
</p>

<h1 align="center">reco</h1>

reco is an open source project for **encrypted tunnels between two computers through a relay server**.
Neither side learns the IP address of the other, and the relay cannot read the traffic. Use it for Remote
Desktop, file shares and other programs, also for devices in the network of the host.

> Early version for Linux, macOS and Windows. No second person has reviewed the cryptography, see the [disclaimer](#disclaimer).
> Build for Windows and macOS was built with LLMs and was reviewed by hosthans. 

## Install

Download the file for your system from [Releases](https://github.com/hosthans/reco/releases). The installers
bring everything reco needs.

| System | File | Requirements |
| --- | --- | --- |
| Linux | `reco-VERSION-linux-x86_64.run` | x86_64, glibc 2.35 or newer, systemd |
| macOS | `reco-VERSION-macos-arm64.dmg` | macOS 12 or newer, Apple Silicon |
| Windows | `reco-VERSION-windows-x86_64-setup.exe` | Windows 10 or 11, 64-bit |

The server (relay) runs on Linux only.

### Linux

```bash
sh reco-0.2.1-linux-x86_64.run                    # computer: a window guides you
sh reco-0.2.1-linux-x86_64.run relay my-server    # server: needs UDP port 51820 open
sh reco-0.2.1-linux-x86_64.run relay my-server 40000  # or another port, 1024 to 65535
sh reco-0.2.1-linux-x86_64.run uninstall
```

### macOS

Open the disk image and then **Install reco**. The package is not signed by Apple: after a download, allow it
in System Settings, Privacy & Security. Start reco from the Applications folder. **Uninstall reco** in the same
disk image removes it.

- Under **Customize** you can let the client reach devices in the network of a host (later:
  `sudo reco-share on|off|status`).
- With the firewall in stealth mode, a Mac host answers no ping from the client and forwards none. Other
  connections work.

### Windows

Run the setup file. It is not signed, so SmartScreen asks first (**More info**, **Run anyway**). It installs
the programs, the tunnel driver Wintun and the reco service, which creates the tunnel so that the window needs
no administrator rights. Remove reco under Installed apps.

- Under components you can let the client reach devices in the network of a host (later, as administrator:
  `reco share on|off|status`). This uses Windows NAT, which not every edition has.
- Keys lie in `%ProgramData%\reco`. The service creates them, so `--state` names a set of keys there and does
  not move them. Besides administrators, only the user who installed reco may use it.

Uninstalling removes everything on all three systems: programs, keys, settings, pairings and the entries
in the keyring, on a server also the data of the relay. To connect again, you have to pair again. Installing a
newer version over an old one keeps them.

## Use

1. On the server: `sudo reco-relay invite office` prints a link for the host.
2. On the host: open reco, tab **Host**, enter the link, then **Open connection**.
3. On the client: open reco, tab **Client**, enter the link of the host.
4. On the host: allow the client. Later connections need the code that the host shows.

The host is `10.77.0.1`, the client `10.77.0.2`. Only the client opens connections: it drops what the host
sends unasked, so programs on the client cannot be reached through the tunnel. `sudo reco-relay help` lists the server commands.

The relay uses UDP port 51820. `sudo reco-relay port 40000` changes it: restart the relay with
`sudo systemctl restart reco-relay` and open the port in the firewall. Invites and links carry the port.
Hosts and clients that are already paired keep the old one, so pair them again.

The icon in the task bar or menu bar opens and minimizes the window. Closing the window only minimizes it, the
connection stays; **Quit** in the menu of the icon ends reco. A Linux desktop without support for such icons
shows none, and closing ends reco.

### Several hosts

On the tab **Client**, **Add a host** pairs another one and gives it a name. Up to 8 are kept, each with its own
keys, and one of them is connected at a time.

### What the client reaches

The host itself, and only the devices or networks that you add under **Settings**. All ports are open
unless you limit them: **All ports** on an entry, also on the one of the host, takes a list such as `22, 3389`.
The host checks this, a client cannot get around it. Ping stays possible. A service that lets you log in, such
as SSH, can forward to other ports and computers by itself. In a terminal:
`reco host --route 10.77.0.1:22 --route 192.168.1.50:3389+445`.

### Without someone at the host

On the tab **Host**, under **Settings**, you can set up an authenticator app (TOTP): scan the QR code once, then the client types the
code of the app or the one that the host shows. Any app for time based codes works
(TOTP, SHA-1, 6 digits), for example Aegis, 2FAS, Ente Auth, FreeOTP, Google Authenticator, Microsoft
Authenticator, 1Password, Bitwarden or Apple Passwords. In a terminal: `reco authenticator new`, then
`reco authenticator confirm <code>`. After 10 wrong codes in a row, codes are locked for an hour, and twice as long each
further time. Keep the app on your phone, not on the client.

**Open this host when I sign in** opens the host by itself. It starts when you sign in, not when
the computer boots: after a restart, the host cannot be reached until someone has signed in. On Linux without a
keyring, the password is still asked first.

## Stored data

Host and client encrypt everything they store (XChaCha20-Poly1305): identity key, relay, paired computer,
shared networks and the secret of an authenticator app. Files of older versions are encrypted at the first start and cannot be read by older versions
afterwards.

| System | Where the encryption key lies |
| --- | --- |
| Windows | protected by Windows (DPAPI) for the account of the reco service |
| macOS | login keychain |
| Linux | keyring of the desktop (`secret-tool`), without one your password |

On Linux without a keyring you set a password during the installation. The window asks for it at every start,
`reco` in a terminal for every command (or set `RECO_PASSWORD`). It cannot be recovered: without it, delete
`~/.config/reco*` and pair again. This protects copied files and backups, not against programs that run as you or as
administrator. The relay does not encrypt its files, only file permissions protect them.

## Release notes

| Version | Date | Changes |
| --- | --- | --- |
| 0.2.1 | 2026-12-29 | New logo, icon in the task bar or menu bar, encrypted keys and settings, status messages in the window, authenticator app, start at sign in, port limits on the host, several hosts on the client |
| 0.2.0 | 2026-12-28 | Host and client for Windows and macOS, installers for all three systems |
| 0.1.0 | 2026-12-27 | First release: encrypted tunnel through a relay, Linux |

Details: [CHANGELOG.md](CHANGELOG.md).

## Support

reco is maintained in spare time. There is **no guaranteed support**: no promised answer or fix, no schedule
for releases and no commitment to keep older versions working. Issues and pull requests are welcome, they may
stay unanswered or be declined.

Report vulnerabilities privately, see [SECURITY.md](SECURITY.md).

## License

[Apache License 2.0](LICENSE). Wintun, part of the Windows installer, has its
[own license](https://www.wintun.net/). The licenses of the other software in the installers are in
[packaging/notices](packaging/notices), one list per system, shown by the installers and installed with reco.
After a change of dependencies, run `python3 packaging/third-party.py`.

## Disclaimer

Apart from the terms of the license: reco is provided "as is", without warranty of any kind. You use it at your own risk. The authors are not
liable for any damage, data loss or security incident that results from its use, as far as the law permits.
The cryptography has not been independently reviewed: do not rely on reco to protect critical systems or
sensitive data. Only connect computers and networks that you are allowed to access.

## Develop

Needs a C compiler, libsodium, pkg-config and Rust.

| Command | Does |
| --- | --- |
| `make` | build the programs |
| `make check` | run the tests |
| `make lab-check` | test the tunnel between virtual computers |
| `make portable` | build the installer in an Ubuntu system |
| `make pkg` | build the macOS installer (needs `brew install libsodium pkg-config`) |

How it works: [protocol](docs/protocol.md). Rules for changes: [CONTRIBUTING.md](CONTRIBUTING.md).
