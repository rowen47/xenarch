# Progress

## 1. Environment and acceptance criteria

- Confirmed Ubuntu 24.04.5, x86-64 Linux 7.0.0-44-generic, GCC/G++ 13.3, GNU Make 4.3 and Python 3.12.
- Found LLVM shared libraries and no standalone RISC-V cross-compiler, QEMU user binary, Spike or Unicorn in the inspected paths.
- Established the freestanding guest profile, checked-memory contract and test acceptance criteria.
- Pending core implementation and tests.

## 2. RV64I interpreter and checked ELF execution

- Built the CLI and interpreter with GCC. The initial suite passed 39,664 core assertions and 17 CLI runs, including 448 arithmetic results checked against Python.
- LLVM MC 18.1 decoded 2,539 generated fixture words and rejected six malformed words. QEMU was absent from PATH in this run.
- The loader ran freestanding static ELF64 images with exit, output, BSS, stack use and a backward branch. Precise faults and execution budgets passed.
- The sandbox rejected writes to the repository's Git metadata. A normal local checkpoint requires write access to that repository metadata.
- Pending portable block translation, backend equivalence tests, sanitizer runs and measurements.
