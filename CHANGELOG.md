# Changelog

Format: [Keep a Changelog](https://keepachangelog.com), versions: [SemVer](https://semver.org).

## Unreleased

## 0.2.1 - 2026-12-29

### Added

- The window shows how fast the relay answers and says what keeps a connection from working
- Floating messages in the corner of the window: connected, disconnected, pairing requests and errors
- The host can also take codes of an authenticator app, so that nobody has to read a code there
- Start at sign in that opens the host by itself; only one reco window runs at a time
- The window shows only what is needed, everything to set up is under Settings
- New look: the font of the system, clearer status, light and dark colours
- The client can keep up to 8 hosts with names and switch between them
- The host can limit what the client reaches to certain ports, for itself and for every shared
  device or network
- License Apache 2.0
- Icon in the task bar or menu bar that opens and minimizes the window; closing the window minimizes it
- The UDP port of the relay can be changed: `reco-relay port`
- Host and client encrypt their stored files; the key lies in the keystore of the system
- On Linux without a keyring a password, set during the installation, protects these files
- Uninstalling also deletes keys, settings, pairings and keyring entries

### Changed

- Host and Client are tabs at the top of the window, the content is arranged more clearly
- Addresses of devices and networks are entered in a form that names mistakes; links and codes are checked better
- New logo as app icon on Linux, macOS and Windows and in the window
- Only the client opens connections through the tunnel, the host and the devices behind it can only answer

### Fixed

- The uninstallers on macOS and Linux also end a running reco
- A running relay no longer deletes a new invite after the first host has joined
- The window shows the networks that a link brings and asks before it sends them to the host

## 0.2.0 - 2026-12-28

### Added

- Windows: host and client with a service, Wintun, sharing and an installer
- Releases hold installers for Linux, macOS and Windows
- The Linux installer also installs what the window needs
- macOS: host and client with network device `utun`, sharing with `reco-share`, installer package (`make pkg`)

## 0.1.0 - 2026-12-27

### Added

- Tunnel for applications: network device `reco0` on Linux, only packets between the two tunnel addresses
  pass, keep-alive and new handshake after silence
- The host asks before it pairs a new client
- Window `reco-gui` for host and client, pairing with a `reco://` link
- The window shows relay, other computer, duration and traffic; `reco` logs changes instead of retries
- Portable build inside Ubuntu 22.04 (`make portable`)
- Installer in one file (`make installer`) with a window and a terminal wizard, also to remove reco
- Devices and networks behind the host: `--route`, `reco-share`, list in the window
- Management of the running relay: `reco-relay list`, `status`, `rename`, `remove`, `address`, names for
  hosts, and invites as one `reco-join://` link
- `reco status`, `--events`, `--test`, `--peer-address`; the relay may be a host name
- Install script, systemd service for the relay, `make dist`
- Cookies against faked addresses, fuzzers for relay and endpoint

- Project setup: C library, Linux program, Rust crates, tests and test lab
- Command line of the tunnel program
- First description of the tunnel, roadmap and rules for the API
- UDP socket and event loop that exchanges a test packet
- Design of the relay: both endpoints connect only to a server that forwards encrypted packets
- Specification of protocol version 0
- Tests and a fuzzer for the packet header, and the status `RECO_ERR_MALFORMED`
- Relay program `reco-relay` and endpoint that connects through it, without encryption
- Logging to standard error, more with `RECO_LOG=debug`
- Specification of closing, of pairing with a code and of changing addresses
- Ping, timeouts and closing of channels, and a test lab with three computers
- End-to-end encryption between client and host: Noise IK handshake, sessions with replay protection, new keys
  every 2 minutes, key files with `reco keygen` and `--identity`; `--connect` and `--allow` take public keys
- Encryption between endpoint and relay: only listed keys can register, a list of allowed pairs, a new
  address counts only with a new packet, limit for register inits
- Code per connection: the host shows 6 digits that the client has to type; a token keeps the connection
  through new keys; 10 wrong codes lock the host
- Join and pairing with a code (CPace): `reco-relay invite`, `reco join`, `reco host`, `reco connect`,
  `reco unpair`; keys and pairings are stored in the directory of the user

### Changed

- `reco` needs the right to create a network device and gives it up right after that
- The test lab runs without root
- The relay is treated as not trusted
- `reco` takes a command instead of keys on the command line, `reco keygen` and `reco pubkey` are gone
- `--relay`, `--identity`, `--connect` and `--allow` replace `--peer`
- Source code split into `src/core`, `src/platform` and `src/endpoint`, tests into `unit` and `lab`
- Documentation split into architecture, protocol, security, guides and development

### Fixed

- A flood of packets could keep relay and endpoint from handling signals and timers
- A relay could replace the pair code of a host
- A host could fill the lists of the relay
- `.gitignore` excluded `src/core`, so the protocol library was missing in the repository
