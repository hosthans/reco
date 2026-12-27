# C API

These rules keep the C library easy to use from Rust, and testable without a network.

## Reference

The public API is `include/reco/reco.h`. The endpoint, the relay and the Rust crates use the library only
through this file.

| Function | Behaviour |
| --- | --- |
| `reco_init()` | Call once before anything else. Calling it again is harmless. |
| `reco_version()` | Version of the library that is really linked, such as `0.1.0`. Never `NULL`. |
| `reco_status_text()` | Short English text for a status. Never `NULL`, also for unknown values. |

The values of `reco_status` are part of the ABI: only add new ones, never renumber.

## The core does no input or output

`src/core` never opens a socket, reads a file, looks at the clock or prints. The caller does that:

```text
 network -> app (C or Rust) -> bytes in  -> core
 network <- app (C or Rust) <- bytes out <- core
                current time, passed in -> core
```

So the Linux programs can use `epoll`, a Rust program can use Tokio, and a test can use neither.
`make core-check` finds violations.

## Function signatures

| Rule | Reason |
| --- | --- |
| Every public name starts with `reco_` or `RECO_` | C has no namespaces |
| Return `reco_status`, results go through pointers | maps to `Result` in Rust |
| Always pass a buffer together with its length | maps to `&[u8]` and `&mut [u8]` |
| Structs with state stay hidden: `typedef struct reco_session reco_session;` | the layout can change without breaking Rust |
| Each `reco_x_new` has a `reco_x_free`, and free accepts `NULL` | maps to `Drop` |
| Fixed sizes such as `uint32_t`, never `long` or bit fields | same layout everywhere |
| No global state and no callbacks | maps to `Send`, and avoids unwinding through C |
| No function-like macros and no variadic functions in `reco.h` | Rust cannot call macros |

## Adding a function

1. Declare it in `include/reco/reco.h` and describe it in the reference above, including who owns which
   memory.
2. Write a test in `tests/unit/test_<name>.c` and watch it fail.
3. Write the code in a folder of `src/core`, such as `src/core/wire/<name>.c`. The Makefile finds new files by itself.
4. Wrap it in `rust/reco/src/lib.rs`. All `unsafe` code stays in that crate.
5. Run `make check`.

## Bytes on the wire

Never send a struct directly. Write every field on its own, in a fixed byte order.
Check every length before reading. The layout is in [protocol.md](../protocol.md).

## Internal functions

Functions in `src/platform` and `src/endpoint` return a descriptor or 0 on success and a negative value on
error, usually `-errno`. Descriptors are non-blocking.
