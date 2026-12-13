# Changelog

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
