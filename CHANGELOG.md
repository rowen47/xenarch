# Changelog

## v0.4.0-experimental release candidate

- Run stock staged musl dynamic loaders for RV64 soft-float and AArch64
  ET_EXEC and PIE programs, with guest relocation, symbols and TLS.
- Add private staged file mappings, bounded mapping replacement and partial
  removal, RELRO protection, and cache invalidation after executable edits.
- Verify runtime library loading and the static and dynamic sbase, BusyBox,
  Lua and SQLite scenarios on both guests across all four backends.
- Cover AArch64 shifted vector MOVI. Record Debian glibc and RV64 LP64D
  blockers and add a regression for an interpreter header placed after PT_LOAD.

[Release guide](docs/V0.4.md) · [Debian probe](docs/GLIBC_PROBE.md)

## v0.3.0-experimental release candidate

- Added adaptive execution with a configurable hot-block threshold,
  per-run compilation and executable-memory budgets, and guard-based
  demotion. The existing interpreter, portable blocks and eager native modes
  remain available.
- Added selective native invalidation for changed data mappings. Decoded
  blocks and native code with valid backing regions remain cached.
- Reduced native PC publication and shortened x86-64 immediate encodings.
  Added opt-in translation counters and matched benchmark tooling.
- Added an experimental static C++ library for controlled loading, bounded
  execution, state inspection and stepping.
- Verified the existing application scenarios on all four backends. Removed
  two successor-dispatch prototypes after both slowed the graph workloads.

See the [v0.3 candidate guide](docs/V0.3.md) for reproduction steps,
performance results and remaining limitations.

## v0.2.0-experimental

- Added a bounded AArch64 guest profile alongside RV64IM and RV64IMC.
  Both guests use the shared typed IR, checked execution, portable blocks,
  and eligible x86-64 native lowering.
- Added opt-in static Linux process startup, static TLS, staged read-only
  files, bounded anonymous memory, a deterministic realtime clock, and
  guest-local signal state.
- Verified upstream sbase utilities, seven minimal BusyBox applets, staged
  Lua 5.4.9 scripts, and SQLite 3.53.4 in-memory queries and transactions
  on both guest architectures.
- Improved native process cache reuse and RV64 graph dispatch. Portable
  blocks remained faster on the measured Lua and SQLite examples.
- Tightened Linux-process ELF loading to reject invalid, duplicate, late,
  and inconsistently mapped `PT_PHDR` declarations independently of TLS.

See the [release candidate guide](docs/V0.2.md), [compatibility scenarios](docs/STATIC_APP.md),
[known limitations](KNOWN_LIMITATIONS.md), and [benchmark report](BENCHMARKS.md).

## v0.1.0-experimental

Initial experimental RV64 release. See the [v0.1 release notes](RELEASE.md).
