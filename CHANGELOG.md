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

### Changed

- Source code split into `src/core`, `src/platform` and `src/endpoint`, tests into `unit` and `lab`
- Documentation split into architecture, protocol, security, guides and development

### Fixed

- `.gitignore` excluded `src/core`, so the protocol library was missing in the repository
