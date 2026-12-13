# Roadmap

1. Broaden instruction and block-exit comparison beyond the controlled corpus. Adapt ACT4 and a pinned Sail reference where the supported execution environment allows it.
2. Stress native side exits and cache eviction with larger mixed workloads. Measure how checked memory specialization and state materialization affect throughput and translation cost.
3. Add architectural features with test coverage driven by real binaries. Establish Zicsr and extension policy, then evaluate a defined self-modifying-code policy and translation invalidation.
4. Bring up another pinned static application with its standard runtime and native diagnostics. Extend syscall and ISA support from measured blockers, with a reference test per new boundary.
5. Evaluate deterministic replay, reverse execution and profiling on a published corpus. Assess process isolation separately before accepting arbitrary untrusted guests.

The current profile runs verified integer utility paths with stock musl.
The next AArch64 language-runtime milestone is the fractional numeric path
through musl, with independent checks for arithmetic results and exception
behavior. Expand process memory and atomic support as new workloads reach
those boundaries.
