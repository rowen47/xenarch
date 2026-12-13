# Roadmap

1. Broaden instruction and block-exit comparison beyond the controlled corpus. Adapt ACT4 and a pinned Sail reference where the supported execution environment allows it.
2. Stress native side exits and cache eviction with larger mixed workloads. Measure how checked memory specialization and state materialization affect throughput and translation cost.
3. Add architectural features with test coverage driven by real binaries. Establish Zicsr and extension policy, then evaluate a defined self-modifying-code policy and translation invalidation.
4. Bring up another pinned static application with its standard runtime and native diagnostics. Extend syscall and ISA support from measured blockers, with a reference test per new boundary.
5. Evaluate deterministic replay, reverse execution and profiling on a published corpus. Assess process isolation separately before accepting arbitrary untrusted guests.

The current static application profile runs unmodified integer utility paths
through a virtual input namespace. The next milestone is to run the stock
AArch64 musl memory routines, using independent tests for the needed SIMD
operations and their memory fault boundaries. Numeric formatting remains a
separate scalar floating-point and ABI objective.
