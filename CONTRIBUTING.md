# Contributing

- `make check` must pass, `make hooks` checks this before every commit.
- Commits: `area: what`, for example `relay: list connections`.
- No comments in the code. A change to packets also updates [docs/protocol.md](docs/protocol.md).
- Never commit keys, real addresses or network captures.

New version: change it in `include/reco/reco.h`, `rust/Cargo.toml` and `tests/unit/test_reco.c`, update
`CHANGELOG.md`, commit, then `git tag v0.2.0 && git push origin main v0.2.0`. The tag builds the release.
