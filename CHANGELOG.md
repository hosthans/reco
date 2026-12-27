# Changelog

Format: [Keep a Changelog](https://keepachangelog.com), versions: [SemVer](https://semver.org).

## Unreleased

### Added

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

- The relay is treated as not trusted
- `reco` takes a command instead of keys on the command line, `reco keygen` and `reco pubkey` are gone
- `--relay`, `--identity`, `--connect` and `--allow` replace `--peer`
- Source code split into `src/core`, `src/platform` and `src/endpoint`, tests into `unit` and `lab`
- Documentation split into architecture, protocol, security, guides and development

### Fixed

- `.gitignore` excluded `src/core`, so the protocol library was missing in the repository
