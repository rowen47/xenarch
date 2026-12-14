# Verification report

Environment was Ubuntu 24.04.5 on x86-64 Linux 7.0.0-44-generic, with GCC 13.3.0 and Python 3.12.3. Independent tools were LLVM MC 18.1.3 (Ubuntu `libllvm18`), QEMU user-mode 8.2.2 (Ubuntu `1:8.2.2+ds-0ubuntu1.20`), and GNU RISC-V assembler and linker 2.42 (Ubuntu `2.42-4ubuntu2.11`).

| Check | Result |
| --- | --- |
| Core assertions | 39,664 passed per backend, covering integer instructions, x0, control flow, faults, memory permissions and segment/ELF failures. |
| Seeded properties | The core run included 50,000 decoder inputs and 5,000 ELF mutation inputs. |
| CLI and backend parity | 44 runs passed across interpreter and blocks. Cases cover exit, fd 1/2 output, errno, malformed ELF, precise faults, exact budgets and deterministic tracing. |
| Arithmetic oracle | 448 independently computed result vectors passed per backend. Python models 64- and 32-bit integer operations and guest byte order. |
| LLVM MC | Decoded 2,539 generated fixture words at the expected width and rejected six malformed words. |
| QEMU user-mode | Eight trusted ELF fixtures matched on status and captured stdout/stderr. Cases include hello, a backward branch with BSS and stack use, both output descriptors, four arithmetic fixtures, and the GNU-assembled/linked fixture. |
| GNU toolchain fixture | An RV64I/LP64 static ET_EXEC from GNU as and ld printed `assembled RV64I` and exited with status 23 under both backends and QEMU. |
| Sanitizers | The same suite passed under AddressSanitizer and UndefinedBehaviorSanitizer. LeakSanitizer could not attach in the workspace sandbox and was disabled for the passing run. |

Reproduce the baseline with `make test` and the instrumented suite with `ASAN_OPTIONS=detect_leaks=0 make sanitize` in this sandbox. With the locally unpacked reference tools used here, prefix either command with these process-local settings:

```sh
PATH="$PWD/build-tools/qemu/usr/bin:$PWD/build-tools/binutils/usr/bin:$PATH" \
  LD_LIBRARY_PATH="$PWD/build-tools/binutils/usr/lib/x86_64-linux-gnu" \
  make test
```

The reference packages are optional test inputs and are not vendored. The regular suite generates ELF fixtures with Python, so a RISC-V C cross-compiler is unnecessary. No RISC-V C cross-compiler was installed or used. QEMU comparisons cover process outcomes, LLVM MC checks decoding, and neither run substitutes for state lockstep or certification tests.

An independent optimized build in a second build directory in the same checkout produced the same CLI SHA-256 as the first build, `306af23052457cbd557aefa02609da9bbcd7a6f40f49cc22b131f886b9b7b39a`.

## Independent RV64I lockstep

`make lockstep LOCKSTEP_ARGS='--seeds 32'` passed 44 fixtures against the pinned QEMU 8.2.2 binary. It recorded 4,341 successful step comparisons, 34 process exits, seven faults, three classified environment-policy differences, 72 syscall boundaries and 258 memory-changing steps. The comparison covers all 32 GPRs, PC and a 512-byte writable region at every observable step. It uses explicit trap fixtures for illegal instructions, breakpoints, misaligned jumps and branches, fetch/load faults and stores to RX pages. See the [reference contract](docs/adr/0004-qemu-lockstep.md) for observation limits and the distinction between traps and Linux-user policy.

## RV64M

The RV64IM lockstep run with 32 seeds passed 76 fixtures, with 17,205 successful comparisons, 66 exits, seven trap cases, three policy cases, 136 syscall boundaries and 836 memory-changing steps. The suite covered all M encodings, discarded destinations, same-register operands, zero divisors, signed minimum divided by −1 and low-word operand truncation. The ordinary and ASan/UBSan suites passed 39,742 assertions per backend and 48 CLI runs, including 448 RV64I and 312 RV64M Python-oracle vectors per backend. LLVM MC decoded 4,431 fixture words and rejected six malformed words. Ten process-level QEMU comparisons passed.

## Native x86-64

`make lockstep LOCKSTEP_ARGS='--backend native --seeds 32'` passed the same 76
fixtures, including 2,769 steps that executed generated host code. Its 17,205
successful steps, 66 exits, seven faults, three policy cases, 136 syscall
boundaries and 836 memory-changing steps agreed with the independent reference.

The optimized and ASan/UBSan suites each passed 39,743 assertions for the
interpreter and portable blocks, 39,744 for native, and 72 CLI runs across all
three backends. LLVM MC and QEMU process oracle counts were unchanged from
RV64M. A cached two-instruction native loop ran under a 17-instruction budget
and reported 16 native retirements, one portable retirement, and the expected
PC and register state. Trace fallback reported zero native retirements while
matching interpreter traces. Leak detection stayed disabled due to the sandbox.

A synthetic mismatch check exercised the reducer independently of QEMU. It
preserved the original PC and differing register while reducing 12 candidate
words to two active words in 18 trials. A competing failure on another register
was not accepted as a reproduction.

## 0.1.0 freeze verification

| Coverage | Result |
| --- | --- |
| Core regression | 39,773 assertions each for the interpreter and portable blocks, 39,777 for native. The suite includes 50,000 decoder inputs, 5,000 ELF mutations, cross-region guard misses and mixed-width fetch/entry faults. |
| CLI regression | 72 backend runs, including the prior I/M Python arithmetic oracles, deterministic trace and ten QEMU process outcome comparisons. |
| Pinned QEMU native instruction lockstep | 76 fixtures, 17,205 successful state comparisons, 14,220 generated-code steps, seven fault cases, three policy cases, 136 syscall boundaries and 836 memory-changing steps. |
| Multi-instruction native exits | 41 runs, 462 native exits, 251 multi-instruction exits, nine faults and two dynamic guard exits. QEMU state independently confirmed 820 native memory operations and 221 memory-changing steps. Mixed-width cases and ten budget cutoffs were included. |
| RISC-V International architectural signatures | All 95 selected test files matched QEMU byte-for-byte on all three backends. They comprise 50 I, 13 M, and 32 C cases. Sixteen files requiring privileged trap setup or unsupported Zc extensions were excluded and are listed in `build/architectural/results.json`. |
| Freestanding C | GCC 13.3.0 cross-compiled a 96-node weighted directed graph workload which computes shortest paths for 256 sources. Both static ELF variants retired 18,133,134 instructions under all Xenarch backends. All four engines agreed with a heap-based Python oracle on digest `fa6c1b1522572930`. The compressed build's .text was 530 bytes versus 704 bytes for RV64IM. |

The architectural test input is [upstream 3.9.1](https://github.com/riscv/riscv-arch-test/tree/3.9.1)
with the archive digest pinned in the runner. The upstream instruction bodies
were left intact. The Linux adapter emits raw signatures, and the RV64IM
harness uses four-byte alignment padding. The reference is QEMU Linux-user,
with the same LP64 soft-float ELF files and an explicit C setting for
both profiles. This is subset architectural coverage using a signature oracle.
Current ACT certification and formal verification were outside the sprint scope.

The same core, CLI, architectural, C guest, native instruction-lockstep and
native block-exit suites passed under ASan/UBSan. LeakSanitizer remained disabled
because the sandbox blocks its attach operation. Sanitizers covered the host
C++ paths. Generated code was exercised by the differential and architectural
checks.

Repeated optimized builds in separate directories in the same checkout were
byte-identical for the host CLI and both guest ELFs. The SHA-256 digests were
`ed9940c26deb398aab734df76c067073d2af8c7aec3002396b8778061ac434f9` for the CLI,
`311de29dd96797d50b5130e4aebfd2da90bf232f1ecdcbc274f3ab9b3a4d22f4` for the
RV64IM guest and `60500c4e8ef6086a6b6b649b71410d0c94a6d3ab6d0efc546e9da68f3eee9a9c`
for the RV64IMC guest.

## v0.2 dual-architecture experimental checkpoint

- RV64 retained the 72 CLI fixture runs, 95 upstream signatures, both
  76-fixture pinned-QEMU step suites and 41 native block-exit comparisons.
- A64 passed the independent Python arithmetic vectors and five fault cases
  across all backends. Pinned QEMU passed 24 cases, 1,437 retirements,
  80 multi-instruction native exits, five faults and one dynamic write guard
  exit. Reference comparisons sampled PC, all 32 integer registers including
  SP, NZCV and a 512-byte guest data region.
- The graph and the sort/matrix/recursive checksum programs cross-compiled
  for RV64IMC and AArch64. Both QEMU references and all Xenarch backends
  agreed with the Python oracles. The results were `fa6c1b1522572930` and
  `f1ed313522d13c25`, respectively.
- ASan/UBSan covered the regression and compiled workload runs. Local leak
  detection was disabled due to the sandbox. Debugger inspection of the
  AArch64 vector fixture showed an emitted x86-64 leaf with register-slot
  loads and stores, integer additions, and a materialized guest PC and
  retirement count. This was in-memory code observed at execution.

## Native AArch64 NZCV and indexed accesses

- The 31-case pinned AArch64 comparison verified 1,504 retirements, 556
  generated instructions, 183 generated memory accesses, 131
  multi-instruction exits, two guard exits and six faults. Directed cases
  cover fully native flag production and consumption, signed and unsigned
  indices, SP-based indexed loads, and a changed index that faults on store.
- The core tests verify that a naturally aligned SP-based access fails if SP
  violates its 16-byte alignment requirement and that a faulting pair store
  preserves both its writable half and the base register.
- RV64 continued to pass 95 adapted architectural signatures, 76 native
  instruction-lockstep cases, and 41 native block-exit comparisons. The 72
  CLI cases and both dual-architecture compiled workloads passed.
- The regression and dual-architecture workload suites also passed under
  ASan/UBSan with local leak detection disabled due to the sandbox.

## AArch64 native writeback and paired memory

Pinned Cortex-A57 QEMU passed 37 cases and 1,575 retirements, including
623 generated instructions, 198 generated memory accesses and 143
multi-instruction exits. The comparison observed five native guard exits
and nine faults. The page-boundary cases compare the visible first STP
store, unchanged LDP destination registers, base writeback and the faulting
PC. Xenarch also checks the failing element's address. The local core,
CLI and ASan/UBSan regressions passed. Local leak detection and RV64 CLI
tool discovery checks were skipped in those invocations. Separate runs
passed both dual-architecture C workloads against pinned QEMU.

## Bounded Linux process profile

- The core suite passed 40,067 assertions each for interpreter and blocks
  and 40,073 for native. New tests inspect stack words and guest strings on
  both profiles, input flags and file offsets, read faults, heap growth and
  shrink, mapping permissions, and a native revisit after heap unmapping.
- Pinned QEMU passed 40 AArch64 cases, including 146 multi-instruction
  native exits and nine faults. MRS/MSR of TPIDR_EL0 is observed through
  general-register results, with a discarded read and a write from XZR.
  RV64 passed 76 instruction cases, 41 native block comparisons and 95
  selected architectural signatures.
- The 72 CLI runs, 10 process-level QEMU comparisons and both C workload
  oracles passed. The static sbase cat builds matched QEMU on output and
  status in both input scenarios, and Xenarch rejected an unstaged host
  file. Both the core and static app suites passed under ASan/UBSan.
  Local leak detection was disabled due to the sandbox.

## Static TLS

The loader tests accept a mapped template with an unbacked zero-fill tail
and reject malformed sizes, alignment and file mappings. The cross-built
musl fixture tests initialized data, a 64-byte-aligned zero-filled array,
mutation, and exit on RV64 and AArch64. Its TLS allocation uses anonymous
`mmap`. Both fixtures matched pinned QEMU and all three Xenarch backends
via `make static-app`.

## Standard musl utility paths

- Pinned QEMU matched the four upstream utilities and the musl runtime
  probe on both architectures. The probe exercises allocation, a 192 KiB
  reallocation, deallocation, and integer formatted file input and output.
  Tests compare stdout, stderr, and exit status on all three backends.
- The 44 AArch64 debugger cases include 150 multi-instruction exits and
  10 faults. They cover register and immediate conditional compare, bit
  transforms, extract boundaries and D/Q transfer results. Complete
  reservation sequences are checked outside debugger single-step because
  QEMU AArch64 clears the monitor at a single-step boundary.
- RV64 passed 76 instruction cases, 41 native exit runs, and 95 adapted
  signatures. Regressions passed in optimized and ASan/UBSan builds.
  The local sanitizer commands disabled leak detection.

## BusyBox and the mallocng guard page

The minimal BusyBox 1.36.1 build matched QEMU for echo, binary cat and
cksum on both guests and all backends. Musl's single fixed PROT_NONE heap
page passed end-to-end checks for adjacent access and the expected fault.
The core suite checks that modifying permissions invalidates an already
translated heap access. Optimized and ASan/UBSan runs passed. A deliberate
stock AArch64 build stopped at the first SIMD instruction in musl memset.
The AArch64 lockstep suite compared 44 cases, 1,651 retirements and
151 multi-instruction exits, including baseline BTI and PAuth hint behavior.

## Two-way native process cache

Optimized and ASan/UBSan suites passed, including the collision and heap
permission regression, static TLS, both application matrices, and the
independent reservation and guard-fault probes. Local leak detection was
disabled. Pinned QEMU passed 44 AArch64 cases, 76 RV64 instruction cases
on both the interpreter and native backends, and 41 RV64 native block runs.
The 72 CLI runs, 95 adapted signatures and both compiled workloads passed.

## AArch64 numeric sort

The original sbase numeric sort matched QEMU for the signed integer file on
both targets. AArch64 stepped through 47 cases and verified 155 multi-step
native exits. The scalar FP fixture exposes vector values through checked
stores and cumulative FPSR through register moves. It covers quiet and
signaling NaNs, signed zero, subnormals, infinity, and both scalar widths.

## Stock musl memory routines

- Optimized and ASan/UBSan runs passed 40,224 assertions each on the
  interpreter and portable blocks and 40,232 on native. Both builds
  passed 72 CLI fixtures and 10 QEMU exit/output comparisons. Local leak
  detection was disabled.
- All four unmodified sbase utilities and the musl runtime probe passed
  on both guests and all three backends. The stock libc memory probe
  checks `memset` and `memcpy` for 26 sizes at 16 alignments with boundary
  sentinels, including page crossings. The four selected BusyBox applets
  and the expected allocator guard fault matched QEMU on both guests.
- AArch64 lockstep passed 51 cases with 1,754 retirements, 159
  multi-instruction exits, five guard exits and 11 faults, including
  first-element visibility on a faulting second paired store. The core
  suite checks destination and base preservation on a faulting paired
  load. RV64 lockstep passed 76 instruction fixtures each on the
  interpreter and native backends, and 41 native block runs. The 95
  adapted architectural signatures and both compiled workloads passed.
  The independent reservation sequences passed on both guests.

## Whole anonymous mapping resize and relocation

- A second musl `realloc` grew an existing mapped allocation from 192
  KiB to 384 KiB. Pinned QEMU traced syscall 216 on both targets. Xenarch
  previously stopped at that syscall. The updated fixture checks payload
  preservation, deallocation, formatted output and exit status.
- The direct guest fixture verifies failed resizing preserves bytes and
  that shrinking and regrowing clears the truncated pages. Pinned QEMU
  RV64 reported `ENOMEM` for zero requested size. Xenarch's bounded
  profile returns `EINVAL` for that input. The cross-engine test compares
  failure and unchanged memory, and the core test checks the exact local
  error policy.
- Core tests force relocation with adjacent mappings. They cover
  permissions, accounting, invalid arguments, invalidation and preserved
  data, plus a repeat native access to the unmapped old address at the
  same guest PC. Optimized and ASan/UBSan runs passed 40,351 assertions
  each on the interpreter and portable blocks and 40,360 on native.

## Fractional numeric sorting

- The original sbase utility matched pinned QEMU on signed integers,
  fractional and exponential values, hexadecimal values, long decimal
  strings and subnormals in optimized and ASan/UBSan builds. Local leak
  detection was disabled. All three backends and both guests passed.
- AArch64 compared 68 pinned QEMU cases, 3,530 retirements, 208 multi-step
  native exits, five guards and 12 faults. Independent vectors cover byte
  mask constants, scalar upper-lane clearing, carry and borrow, inexact
  rounding, exact and tiny-before-rounding subnormals, signed zero,
  overflow, signaling-NaN priority, cancellation, and scaled conversion
  validity. Generated tests compare result bytes and cumulative FPSR.
  A separate native CLI run used `floating_generated` with seeds
  `0x7210`–`0x728f` at each width. All 4,096 result/FPSR pairs matched QEMU.
- RV64 retained 76 instruction comparisons per tested backend, 41
  native block cases and 95 adapted architectural signatures. Both
  compiled workload oracles, reservation sequences and existing applet
  scenarios passed.

## Additional BusyBox applets

The expanded BusyBox 1.36.1 build matched pinned QEMU on stdout, stderr
and status for nine scenarios on RV64 and AArch64, across all backends in
optimized and ASan/UBSan builds. The new cases cover first and last lines,
line-numbered basic regex matches, no match, and malformed regex syntax.
The allocator guard fault comparison also passed on both guests.

## Static Lua 5.4.9

- `make lua-app` passed for both guests and all three backends in optimized
  and ASan/UBSan builds. It compares the CLI, staged scripts, formatted
  numeric output, nonzero exit status, and signal-state probes against
  pinned QEMU and checked expectations. The local ASan run disabled leak
  detection. Separate Xenarch-only cases verify the file and subprocess
  restrictions without running those denial probes under QEMU.
- AArch64 lockstep passed 79 cases, 4,836 retirements, and 234 multi-step
  native exits. The new vectors include division exceptional results,
  subnormal and halfway rounding, signed zero, fused cancellation and
  NaN priority, saturation after conversion, and conditional FP compare.
- RV64 lockstep passed 76 fixtures per tested backend and 41 native block
  runs. All 95 selected architectural signatures, both compiled workload
  oracles, 72 CLI fixtures, and the existing utility regressions passed.

## SQLite in-memory SQL

`make sqlite-app` matched pinned QEMU stdout, stderr and exit status on
both guests in optimized and ASan/UBSan builds, across all backends. A64
lockstep passed 84 cases and 243 multi-instruction exits, including REV16,
REV32, REV, the unallocated W variant, and both widths of SIMD-lane SCVTF
and UCVTF. The LLVM fixture and 72 CLI and 10 QEMU process comparisons
passed again. The local sanitizer run disabled leak detection.

## v0.2 final local acceptance

The Linux-process loader now validates declared program-header metadata
independently of TLS. RV64 and AArch64 regressions verify correct
declarations, incorrect offsets, sizes and addresses, duplicate and late
declarations, and a valid image with multiple readable table mappings.
The freestanding load path and instruction execution are unchanged.
[ELF program-header specification](https://gabi.xinuos.com/elf/08-pheader.html)

- Optimized and ASan/UBSan core/CLI suites passed with 40,483 assertions
  each on the interpreter and portable-block runners and 40,492 on native.
  Each suite ran 72 CLI fixtures, 10 QEMU process comparisons and 13 AArch64
  fault cases. Local LeakSanitizer was disabled.
- Previously built graph and kernel workloads, sbase utilities, all seven
  BusyBox applets, Lua scenarios and SQLite matched pinned QEMU again on
  RV64 and AArch64 across all three backends.
- Two independent workspace build directories produced byte-identical
  CLI binaries. The final SHA-256 was
  `da4ffc14034afc3cc676b93bd1f45b58b855c34cddccca11e7ca5e0c3d22d57d`.
- The unchanged instruction and block paths reuse the baseline QEMU
  lockstep and 95 architectural signature results. Benchmarks also use
  baseline measurements. Hosted CI for this local candidate is pending
  the separately authorized push.

## v0.3 adaptive execution

- Optimized and ASan/UBSan suites each passed 40,495 interpreter, 40,497
  portable-block, 40,509 native and 40,524 adaptive assertions. Each ran 96
  CLI fixtures, 10 QEMU process comparisons and 13 AArch64 fault cases.
  LeakSanitizer was disabled locally.
- The pinned QEMU suites checked 17,205 RV64 native single steps, 50 RV64
  block-exit runs and 86 AArch64 cases. Adaptive cases checked compressed
  instruction PCs, seeded RV64 M loops, memory writes, budget boundaries
  and an RV64 guard exit before an unmapped load fault.
- All four backends matched 95 signatures from the pinned RV64 architectural
  test suite. The current ISA profile excludes 16 of the supplied cases.
  Both architectures matched pinned QEMU for reservation and exclusive
  operations and the dual-target C workload results.
- Previously built upstream sbase utilities, all seven configured BusyBox
  applets, Lua and SQLite in-memory fixtures matched pinned QEMU on both
  guests and all four backends in optimized and sanitized builds. See the
  [application matrix](docs/STATIC_APP.md) for invocation limits.
