# Roadmap

## Independent priorities after v0.4

- AArch64 glibc startup, beginning with the recorded lane-load and loader-policy blockers.
- RV64 F/D execution and LP64D ABI validation with independent architectural tests.
- Additional atomic operations with explicit ordering and reservation tests.
- Configurable guest-input limits with separate file-count and byte budgets.
- Threading, synchronization and process semantics with explicit ownership and syscall contracts.
- Broader prebuilt Linux applications, using pinned binaries and staged dependencies to drive compatibility work.

Use the [Debian probes](docs/GLIBC_PROBE.md) to reproduce startup blockers and
the v0.4 musl matrix as the regression baseline.

## Longer-term research

1. Broaden instruction and block-exit comparison beyond the controlled corpus. Adapt ACT4 and a pinned Sail reference where the supported execution environment allows it.
2. Stress native side exits and cache eviction with larger mixed workloads. Measure how checked memory specialization and state materialization affect throughput and translation cost.
3. Add architectural features with test coverage driven by real binaries. Establish Zicsr and extension policy, then evaluate a defined self-modifying-code policy and translation invalidation.
4. Bring up another pinned static application with its standard runtime and native diagnostics. Extend syscall and ISA support from measured blockers, with a reference test per new boundary.
5. Evaluate deterministic replay, reverse execution and profiling on a published corpus. Assess process isolation separately before accepting arbitrary untrusted guests.

The current profile runs verified integer and numeric utility paths with
stock musl. Use another application to drive the next ABI or ISA changes.
Expand process memory and atomics as new workloads reach those boundaries.
