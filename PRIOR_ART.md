# Prior art and engineering direction

| Project or specification | Relevance for Xenarch |
| --- | --- |
| [QEMU TCG](https://www.qemu.org/docs/master/devel/index-tcg.html) and [translator internals](https://www.qemu.org/docs/master/devel/tcg.html) | Established multi-ISA IR, translation-block dispatch and fault/state recovery. QEMU user-mode is already useful as a process-level differential reference. |
| [FEX](https://github.com/FEX-Emu/FEX) | Production-oriented x86 and x86-64 Linux user-mode emulation on AArch64. Study ABI compatibility and host/runtime integration as Linux support grows. |
| [Box64](https://github.com/ptitSeb/box64) | x86-64 Linux user-space execution with dynamic recompilation on supported hosts and native-library wrapping. Useful precedent for compatibility and performance tradeoffs when cross-architecture code interacts with host libraries. |
| [Unicorn](https://www.unicorn-engine.org/) | Existing embeddable multi-ISA CPU emulation, including RISC-V and fine-grained instrumentation. Evaluate as a test-only reference when instruction hooks are useful and review its GPLv2 terms before integrating. |
| [LLVM ORC](https://llvm.org/docs/ORCv2.html) | Mature native compilation and JIT infrastructure. LLVM MC already provides an independent RV64 decoding check through the installed shared library. Evaluate ORC once fault and state materialization contracts have lockstep coverage. |
| [Cranelift](https://cranelift.dev/) | Embeddable code generator with x86-64 support and a Rust ecosystem. Compare compilation cost, integration and side-exit implementation against LLVM using the same corpus. |
| [RISC-V Unprivileged ISA](https://docs.riscv.org/reference/isa/v20240411/unpriv/rv64.html) and [RISC-V ELF psABI](https://riscv-non-isa.github.io/riscv-elf-psabi-doc/) | Normative instruction and binary conventions. Use the base integer descriptions and independently validate immediate fields, W operations, alignment and ELF flags. |
| [RISC-V Architectural Certification Tests](https://github.com/riscv/riscv-arch-test) | Upstream architecture coverage corpus. Adopt an execution-environment adapter and pin the suite and reference configuration before claiming results. |
| [Spike](https://github.com/riscv-software-src/riscv-isa-sim) and [Sail RISC-V](https://github.com/riscv/sail-riscv) | Independent instruction-level reference candidates for register and memory state comparisons. Sail also provides a formal ISA model. |
| [System V ELF program headers](https://gabi.xinuos.com/elf/07-pheader.html) and [Linux syscall numbers](https://github.com/torvalds/linux/blob/master/include/uapi/asm-generic/unistd.h) | Baseline semantics for the narrow loader and environment adapter. |

The technical direction is a backend comparison framework built around instruction-level state deltas, faults, bounded replay and trace comparison. A publishable contribution would require identifying concrete correctness differences or measuring the cost of precise observation across backends on a shared corpus. Emulation, IRs, translation-block caching, differential execution and reverse execution are established techniques.

Use external tools for reference execution, assembling, linking and eventually host code generation. Keep guest-visible semantics and the observability contract internal so each backend can be tested against the same boundaries. Current repository code and fixture assembly are original to this project, with the linked specifications and implementations used as references. External packages used in verification are unmodified and are excluded from version control.

## Experimental sprint assessment

Xenarch's evidence is strongest at the boundary between guest semantics and
backend verification. The same small IR powers separate step, portable-block
and native paths. The project can compare observable state after actual native
block exits with an independent single-step reference and reproduce seeded
failures. QEMU TCG already has mature translation blocks and precise state
recovery. Unicorn already provides fine-grained instrumentation. FEX and
Box64 address application compatibility and translation performance at a
different scale. The sprint establishes a small, inspectable test subject.
Those mechanisms and goals have substantial prior art.

A focused research question is how checked memory specialization and
instruction-observable recovery trade off against throughput. Add a
workload with frequent region changes, measure guard hit and miss rates, and
compare code-generation cost, steady-state cost, and state recovery with a
backend using explicit helper calls. Then test the cost of recording and
replaying guest-visible memory and syscall effects at different observation
granularities. Keep the instruction reference and workload fixed and publish
the minimized divergences and measurement spread. Broader guest or Linux
coverage is a separate engineering track.
