# Working on reco

## Before every commit

`make check` must pass. Run `make hooks` once, then git checks formatting, tests and the
core rules by itself before each commit.

## Commits

One change per commit. Start with the area, then say what the commit does:

```text
app: open the UDP socket
core: reject packets with a wrong length
docs: decide the byte order
```

Areas: `core`, `app`, `rust`, `tests`, `docs`, `build`.

## Branches

`main` always builds and passes its tests. Work on a branch such as `step-1-udp` and merge when
the "done when" line in [docs/roadmap.md](docs/roadmap.md) is fulfilled.

## Rules for the code

- Public functions: [docs/api-rules.md](docs/api-rules.md)
- A change to packets starts in [docs/protocol.md](docs/protocol.md), then comes the code
- Every bug fix comes with a test that failed before
- Never commit keys, real addresses or network captures

## New version

1. Change the version in `include/reco/reco.h`, `rust/Cargo.toml` and `tests/test_reco.c`.
   `make check` fails if they differ.
2. Move the entries in `CHANGELOG.md` from "Unreleased" to the new version.
3. `git tag v0.1.0`
