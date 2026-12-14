# Roadmap

## v0.4 priorities

1. Expand deterministic state comparison for mapping changes, exclusive
   operations and mixed native/portable execution. Keep the v0.3 workload
   suite as the baseline for every change.
2. Select one pinned static application and measure its first unsupported ISA
   or ABI behavior. Extend the guest profile only where the application and an
   independent reference justify it.
3. Profile frequently executed portable operations on the sustained workloads.
   Evaluate lowering the most expensive supported operations or reducing
   guest register traffic. Require precise-state checks and report before and
   after performance for both architectures.

## Longer-term research

1. Broaden instruction and block-exit comparison beyond the controlled corpus. Adapt ACT4 and a pinned Sail reference where the supported execution environment allows it.
2. Stress native side exits and cache eviction with larger mixed workloads. Measure how checked memory specialization and state materialization affect throughput and translation cost.
3. Add architectural features with test coverage driven by real binaries. Establish Zicsr and extension policy, then evaluate a defined self-modifying-code policy and translation invalidation.
4. Bring up another pinned static application with its standard runtime and native diagnostics. Extend syscall and ISA support from measured blockers, with a reference test per new boundary.
5. Evaluate deterministic replay, reverse execution and profiling on a published corpus. Assess process isolation separately before accepting arbitrary untrusted guests.

The current profile runs verified integer and numeric utility paths with
stock musl. Use another application to drive the next ABI or ISA changes.
Expand process memory and atomics as new workloads reach those boundaries.
