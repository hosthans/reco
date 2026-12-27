# Working on reco

## Before every commit

`make check` must pass. Run `make hooks` once, then git checks formatting, tests and the
core rules by itself before each commit.

## Commits

One change per commit. Start with the area, then say what the commit does:

```text
platform: open the UDP socket
core: reject packets with a wrong length
docs: decide the byte order
```

Areas: `core`, `platform`, `endpoint`, `relay`, `rust`, `tests`, `docs`, `build`.

## Branches

`main` always builds and passes its tests. Work on a branch such as `step-1-udp` and merge when
the "done when" line in [docs/roadmap.md](docs/roadmap.md) is fulfilled.

## Rules for the code

- No comments in the code. Explanations belong in `docs/`, names must speak for themselves
- Public functions: [docs/development/api-rules.md](docs/development/api-rules.md)
- A change to packets starts in [docs/protocol.md](docs/protocol.md), then comes the code
- Every bug fix comes with a test that failed before, see [docs/development/testing.md](docs/development/testing.md)
- Never commit keys, real addresses or network captures

## New version

1. Change the version in `include/reco/reco.h`, `rust/Cargo.toml` and `tests/unit/test_reco.c`.
   `make check` fails if they differ.
2. Move the entries in `CHANGELOG.md` from "Unreleased" to the new version.
3. Commit, then `git tag v0.1.0 && git push origin main v0.1.0`. Codeberg builds the installer and publishes the
   release (`.forgejo/workflows/release.yml`).
