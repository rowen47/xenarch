# Roadmap

1. Extend the pinned instruction lockstep beyond the controlled corpus and add an adapter for the RV64I architectural certification tests and retain minimized disagreement cases.
2. Establish a native backend contract with the same lockstep checks for state materialization, instructions retired, trace and memory traps. Prototype integer-only lowering through LLVM ORC or Cranelift behind that contract.
3. Add architectural features with test coverage driven by real binaries. Establish Zicsr and extension policy, then evaluate C and a defined self-modifying-code policy and translation invalidation.
4. Expand Linux compatibility from a test ABI with a standard initial stack, guarded memory mapping and a deliberate syscall policy. Integrate debugging around typed stop reasons and reproducible event streams.
5. Evaluate deterministic replay, reverse execution and profiling on a published corpus. Assess process isolation separately before accepting arbitrary untrusted guests.
