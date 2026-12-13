# Roadmap

1. Extend the pinned instruction lockstep beyond the controlled corpus and add an adapter for the RV64I architectural certification tests and retain minimized disagreement cases.
2. Extend native verification to multi-instruction block side exits, cache eviction and larger mixed workloads. Evaluate a maintained code-generation backend when expanding native lowering to checked guest memory.
3. Add architectural features with test coverage driven by real binaries. Establish Zicsr and extension policy, then evaluate C and a defined self-modifying-code policy and translation invalidation.
4. Expand Linux compatibility from a test ABI with a standard initial stack, guarded memory mapping and a deliberate syscall policy. Integrate debugging around typed stop reasons and reproducible event streams.
5. Evaluate deterministic replay, reverse execution and profiling on a published corpus. Assess process isolation separately before accepting arbitrary untrusted guests.
