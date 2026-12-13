# Roadmap

1. Broaden instruction and block-exit comparison beyond the controlled corpus. Adapt ACT4 and a pinned Sail reference where the supported execution environment allows it.
2. Stress native side exits and cache eviction with larger mixed workloads. Measure how checked memory specialization and state materialization affect throughput and translation cost.
3. Add architectural features with test coverage driven by real binaries. Establish Zicsr and extension policy, then evaluate a defined self-modifying-code policy and translation invalidation.
4. Expand Linux compatibility from a test ABI with a standard initial stack, guarded memory mapping and a deliberate syscall policy. Integrate debugging around typed stop reasons and reproducible event streams.
5. Evaluate deterministic replay, reverse execution and profiling on a published corpus. Assess process isolation separately before accepting arbitrary untrusted guests.

The next v0.2 development milestone is to lower checked AArch64 writeback
and paired memory. Verify atomic register and memory recovery on faults
and compare cache behavior on larger compiled workloads before adding
another guest architecture.
