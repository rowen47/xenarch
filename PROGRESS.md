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
- The Git checkpoint was created as `19013a6` after access was granted to the protected repository metadata.
- Outstanding at this milestone were block translation, sanitizer verification and performance measurements.

## 3. Portable translation and verification

- Added an execution-local block translator and cache. Both backends preserve fault PC, instruction budgets, output and traces. The entire core suite passed for each backend.
- Added independent QEMU comparisons and a static ELF produced by GNU RISC-V binutils. Optional tools were extracted in the checkout and stayed outside the tracked tree.
- Verified 39,664 assertions per backend, 44 CLI runs, 448 arithmetic vectors per backend, 2,539 LLVM MC decode checks on fixture words and eight QEMU process comparisons. AddressSanitizer and UndefinedBehaviorSanitizer passed with leak detection disabled due to the sandbox.
- Two optimized builds in separate build directories in this checkout produced identical CLI SHA-256 digests.
- Measured 21.65 million guest instructions/s for the interpreter and 117.58 million for portable blocks on a counting loop. The checkout including both optimized builds, sanitizer build, fixtures and local reference tools occupied about 48 MiB.
- The next milestone is independent state and fault lockstep, with an adapter for architectural tests. Native lowering, broader Linux compatibility and isolation remain future work.

## 4. RV64I architectural lockstep

- Reused the public one-step API and added a test-only JSON Lines probe. The independent reference is QEMU 8.2.2, verified by the exact binary digest.
- The 32-seed run passed 44 fixtures with 4,341 successful state comparisons, 34 exits, seven fault cases, three execution-environment policy cases, 72 ECALL boundaries and 258 observed memory-changing steps.
- QEMU closes its GDB connection for IALIGN faults and dumps CPU exception 0. The harness compares the dump's PC and registers. QEMU also exposed its debugger descriptor to a guest write in the initial test design. The harness now checks reference syscalls before stepping and uses a negative descriptor to test EBADF independently of internal FDs.
- The checkpoint 2b5562b regression suite still passes. Native translation and M remain pending at this milestone.

## 5. M extension

- Added all thirteen RV64M instructions to the existing semantic IR and shared executor. High multiplication uses unsigned limb products and explicit sign corrections. Division guards zero and signed overflow before applying host arithmetic.
- The expanded 32-seed lockstep passed 76 fixtures, with 17,205 successful steps, 66 exits, seven faults, three policy cases, 136 syscall boundaries and 836 memory-changing steps.
- Both backends passed 39,742 core assertions, 48 CLI runs, all 312 independent M vectors per backend, and the original 448 I vectors per backend. ASan and UBSan passed with leak detection disabled. Native translation remains outstanding at this checkpoint.

## 6. Native x86-64 foundation

- Added an opt-in x86-64 code emitter for nonfaulting register operations and aligned direct control flow. Blocks own write-then-execute mappings. The shared checked interpreter handles other operations and precise trace or budget fallback.
- Matched the 76-fixture QEMU corpus with 2,769 actual native-generated instruction steps. The three-backend suite passed 72 CLI runs and the core and sanitizer checks passed.
- Verified native throughput of 415.03, 944.75, and 79.36 million guest instructions/s on the counting, integer-mix, and checked load/store workloads. The corresponding portable block rates were 118.20, 114.20, and 74.68 million/s.
- The checkout with local tools, fixtures and build outputs occupies about 55 MiB. Architectural certification coverage, native guest memory operations and production isolation remain unresolved.

## 7. Guarded native memory and upstream architectural coverage

- Compared real multi-instruction native exits against individually stepped QEMU state before and after extending the emitter. The extended run passed 37 cases and compared 451 native exits, including 240 multi-instruction and two dynamic guard exits. It observed nine faults, 210 scratch memory changes and 808 native memory operations.
- The native path specializes a permitted contiguous backing region and guards each effective address. A miss returns before the memory operation and resumes the checked interpreter at its precise PC and retirement count. Regression cases cover crossing adjacent regions, all-or-nothing permission failure, and misaligned access to x0.
- The RISC-V International 3.9.1 test runner matched QEMU signatures on all 63 selected RV64I/M files under each backend. The privileged instruction-alignment test was excluded. This is adapted architectural coverage.
- A workspace-local GCC 13.3 compiled the freestanding Dijkstra workload. All three backends and QEMU matched the heap-based Python oracle. All three Xenarch backends retired 18,133,134 instructions. Native handled 3,845,204 loads or stores.
- The 72-run CLI regression suite passes. Final certification limits, sanitizer results, compressed support and performance comparison are tracked at sprint freeze.

## 8. Experimental release freeze

- Added integer RV64C selected by the RVC ELF flag. The legacy RV64IM alignment and fault behavior remains in place for unflagged binaries.
- Passed 95 upstream signature cases under all three backends, including 32 compressed tests. A further 16 upstream files require unsupported Zc or privileged trap facilities.
- Passed 41 independent native block-exit runs with mixed widths. The 462 compared exits included 251 multi-instruction exits and two dynamic guard exits. The 76-fixture native instruction run compared 14,220 generated-code steps.
- Verified the freestanding shortest-path result in both ELF variants. A second build reproduced the host CLI and both guest binaries byte-for-byte.
- The regression, reference, architectural and compiled C guest checks passed on the optimized and sanitizer-instrumented release. LeakSanitizer was disabled due to the sandbox.
- The interleaved baseline comparison measured an 8.3× native gain on the checked load/store loop and a 3.1× gain on the RV64IM graph program relative to 629ab68. QEMU was faster on all five measured workloads.
- The checkout occupies about 628 MiB with source, ignored builds, locally unpacked tools, the test archive, and retained signatures. All release work stayed in the checkout.
- [Release instructions](RELEASE.md), [technical review](docs/REVIEW.md), and [prior-art assessment](PRIOR_ART.md#experimental-sprint-assessment) document the supported scope and remaining research questions.

## Private publication preparation

- Inspected every tracked path and every existing Git object before publication. Credential patterns and opaque-token checks found no suspected secrets. Workspace paths, downloaded tools, binaries and generated caches were absent from tracked history. Commit headers used the synthetic project identity.
- Extended the ignore rules for local credentials, workspace settings, and stray generated outputs. Clarified upstream test attribution and the scope of the architectural signature results. The local toolchains, testcase sources, checksums and experimental release tag were retained.
- The standard regression rerun passed 72 CLI fixture runs, the core suites, and ten QEMU process comparisons. No publication actions were taken.

## Development policy and Linux CI

- Established `develop` as the integration branch and recorded the permanent Git, GitHub, approval, and milestone reporting policy. The existing stable branch and experimental release tag are preserved.
- Added GitHub-hosted Linux regression, sanitizer, and checksum-pinned QEMU lockstep jobs. The workflow YAML parsed and each shell step passed syntax checks.
- The local GCC 13 and Python 3.12 regression and ASan/UBSan runs passed 69 CLI cases each. The optional GNU assembler/linker and process-level QEMU integration checks were skipped in those runs. Local LeakSanitizer was disabled because of the sandbox.
- The CI reference binary passed both 76-fixture instruction runs and the 41-run native block-exit suite locally. Hosted execution is tracked by GitHub Actions after an approved development push.

## v0.2 shared frontend checkpoint

- Moved decoder selection and Linux register layout into guest frontend profiles. The existing fetch, interpreter, block cache, trace, ELF validation and native guard paths remain shared. Typed integer results distinguish 64-bit, sign-extending 32-bit and zero-extending 32-bit writes.
- The RV64 build passed 69 CLI runs and the core suite. Optional process-level QEMU and GNU assembler checks were skipped by that invocation. Both pinned 76-fixture instruction suites, 41 native block-exit runs, 95 upstream architectural signatures and both compiled C fixtures passed separately.
- The checkpoint precedes AArch64 enablement.

## v0.2 dual-architecture checkpoint

- Added AArch64 ELF and a freestanding integer frontend. A64 and RV64 share
  typed execution, native guarded memory, cache, instruction budgets, fault
  dispatch and instrumentation. The Linux ABI is bounded to write and exit.
  Base update and paired memory operations, NZCV-dependent operations and
  multiply/divide currently use portable fallback.
- Both pinned QEMU models passed the step and native-exit comparisons. RV64
  architectural signatures and regressions passed. Two shared C programs
  matched Python and QEMU under both architecture profiles and all three
  backends. Main remaining performance limits are A64 fallback frequency and
  a measured RV64 native graph slowdown relative to the tag.
- Restored the previous 80-byte fetch record by compacting explicit IR
  metadata after an interpreter slowdown was observed. See BENCHMARKS.md
  for the interleaved before/after measurements.
- The compacted build passed the optimized and ASan/UBSan suites and produced
  byte-identical host binaries in two build directories. Final differential
  runs passed 24 A64 cases, 76 native RV64 fixtures and 41 RV64 block-exit cases.

## v0.2 native AArch64 conditions and indexed memory

- Recovered and pushed the initial dual-architecture checkpoint as
  `747d4d5`. Its hosted regression, sanitizer and pinned-QEMU workflow passed.
- Lowered flag-producing ALU operations, NZCV branches and selects, register
  bit tests, and guarded indexed single-register loads/stores. Shared IR
  defines NZCV condition evaluation and effective address sampling; generated
  code preserves the per-instruction alignment, bounds and retirement rules.
- Pinned A64 lockstep passed 31 cases and 131 multi-instruction native exits.
  RV64 maintained 95 architectural signatures, 76 native instruction cases,
  and 41 block-exit cases. Both compiled workloads retained their RV64 and
  A64 oracle results.
- Compared with `747d4d5`, A64 native coverage reached 97.2% for the graph and
  81.4% for the kernel workload, yielding 3.60× and 1.68× median speedups,
  respectively. Writeback and paired memory remain portable fallback.

## v0.2 native AArch64 writeback and pairs

- Native lowering implements single-register pre/post-index writeback and
  W/X pairs when both elements fit in a checked region. Baseline A64 STP
  uses ordered element writes. The portable path preserves a successful
  first store if the second faults, and both pair forms skip register
  writeback on failure.
- Pinned Cortex-A57 QEMU passed 37 cases, 143 multi-instruction exits,
  five native guards and nine faults. Regressions and ASan/UBSan passed.
  Both compiled workloads matched the previous oracle outputs.
- Pairs outside one native region fall back to checked element accesses.
  RV64 native performance and Linux process startup are the next tasks.

## v0.2 native block dispatch performance

- The AArch64 native memory checkpoint `f7e613c` passed hosted CI.
- Profiling counted 6.18 million RV64 graph native block calls, 31
  translations and no guard misses. Native dispatch now calls the generated
  leaf inline and uses precomputed memory retirement counts on full exits.
- The RV64 graph median fell from 51.13 to 34.84 ms on five interleaved
  samples. The rebuilt v0.1 tag measured 45.20 ms. The A64 graph median
  fell from 47.11 to 35.83 ms. See BENCHMARKS.md for all workloads.
- Pinned QEMU block and step regressions preserved exit state and
  retirement counts. The Linux process compatibility milestone follows.

## v0.2 bounded Linux process compatibility

- The dispatch checkpoint `dc7080e` passed hosted CI.
- Added an opt-in process ABI with initial argc, argv, envp and auxv,
  AArch64 TPIDR_EL0, immutable named inputs, checked fd operations, a bounded
  heap and anonymous data mappings. Mapping changes discard cached native
  backing pointers before the next block.
- Both static sbase 0.1 cat builds used musl 1.2.5 startup and matched
  pinned QEMU on binary copy, repeated opens, a missing file and exit status.
  The builds use a diagnostic adapter and scalar AArch64 memcpy/memset.
  An unstaged host file was inaccessible from the guest.
- The optimized and ASan/UBSan suites passed, including the application
  demo. QEMU verified 40 AArch64 state cases, 76 RV64 instruction cases
  and 41 RV64 native block cases. All 95 selected signatures and both
  compiled workload oracles matched.
- The workspace occupied about 983 MiB. A full libc application with stock
  diagnostics, static TLS segments or general file APIs is still outside
  the demonstrated profile.

## v0.2 static TLS startup

- The bounded Linux process checkpoint `62022b0` passed hosted CI.
- Both musl fixtures initially failed at the loader's `PT_TLS` rejection.
  The process loader now validates the TLS template and lets guest musl
  initialize the thread pointer and zero-filled tail.
- Malformed template regressions and both cross-built TLS fixtures passed.
  The next tests use the stock sbase diagnostics and allocation paths.

## v0.2 standard musl utility paths

- The static TLS checkpoint `de88e6f` passed hosted CI.
- Original sbase 0.1 cat, cksum, wc and lexical sort matched pinned QEMU on
  both targets and all backends. The musl probe passed calloc, realloc,
  free and formatted integer input and output. AArch64 uses generic musl
  memory routines and supports D/Q ABI transfers.
- Added checked vectored I/O, virtual descriptor seek and close, the
  nonterminal ioctl result, RV64 Zalrsc, and AArch64 W/X exclusives,
  conditional comparisons, RBIT, CLZ and EXTR.
- Optimized and sanitizer regressions and the independent reservation
  fixtures passed. AArch64 lockstep passed 44 cases, and RV64 passed 76
  instruction comparisons, 41 native block comparisons and 95 signatures.
- AArch64 sort -n stops at the compiler runtime's BTI hint. BusyBox
  allocator startup uses a fixed PROT_NONE guard in its own heap.

## v0.2 minimal BusyBox and allocator guard

- The standard musl checkpoint `c8cef6e` passed hosted CI.
- The pinned BusyBox 1.36.1 build matched QEMU on echo, cat and cksum
  across both guests and all backends. The AArch64 build selects generic
  musl memory routines. BTI and PACIASP/AUTIASP use the baseline hint
  behavior, moving the AArch64 numeric sort blocker to FMOV.
- The heap guard uses one fixed PROT_NONE page at the allocated heap base.
  Native access excludes the guard even when the backing allocation stays
  in place. Regression, sanitizer, QEMU app, and guard-fault checks passed.
- On a 256-line sbase sort the original native cache translated 276,055
  blocks on RV64 and 239,180 on AArch64 while visiting fewer than 850
  distinct block starts per guest. The next change targets that churn.

## v0.2 two-way native process cache

- The BusyBox checkpoint `11cc66e` passed hosted CI.
- Native Linux processes promote to a two-way table after 128 replacements.
  The freestanding path keeps the compact table. A regression exercises
  promotion, then changes heap permissions and revisits the cached load.
- Recovered final optimized, ASan/UBSan, and pinned QEMU runs. Both sbase
  and BusyBox matrices passed, together with static TLS, reservation,
  guard-fault, instruction-budget and compiled computation fixtures.
- In five interleaved sort samples, native medians fell from 1,365.75 to
  41.80 ms on RV64 and from 1,265.03 to 46.74 ms on AArch64. RV64
  freestanding graph time was 4% higher than `62022b0` in the same run.

## v0.2 AArch64 numeric sort

- The process cache checkpoint `a7a22d9` passed hosted CI.
- Signed integer `sbase sort -n` now matches pinned QEMU on AArch64 and
  RV64 across all backends. AArch64 gained scalar and lane bit moves,
  vector ORR, FCMP/FCMPE and bounded FP environment access to run the
  actual musl and libgcc path.
- Pinned QEMU lockstep verified 47 cases, including vector results,
  unordered comparisons, signed zero, subnormals, infinity and sticky
  invalid-operation flags. Fractional parsing still reaches unsupported
  vector initialization and arithmetic paths.

## v0.2 stock musl memory routines

- The numeric sort checkpoint `7fea7df` passed hosted CI.
- Stock musl 1.2.5 memory routines now run on both guests. AArch64 uses
  checked unaligned ordinary process accesses, D/Q vector pairs, byte
  duplication, lane extraction and the no-DC-ZVA runtime path.
- The four upstream sbase utilities and minimal BusyBox 1.36.1 echo, cat,
  cksum and wc matched pinned QEMU on all backends. New probes cover
  unaligned copies, full-page crossings and partial paired-store faults.
- The optimized and ASan/UBSan checks passed. QEMU also verified 51
  AArch64 cases, 76 RV64 instruction fixtures per tested backend, 41 RV64
  native-block runs, and 95 adapted architectural signatures.
- Stock lexical sort native medians were 42.87 ms on RV64 and 47.24 ms on
  AArch64. The paired CPU-pinned graph and kernel results and raw sample
  paths are in [BENCHMARKS.md](BENCHMARKS.md).

## v0.2 mapped musl allocation growth

- The stock-musl checkpoint `bf34f10` passed hosted CI.
- Large-to-large musl `realloc` reached unsupported syscall 216 on both
  guests. The bounded process profile now grows, shrinks and moves whole
  tracked anonymous read/write mappings. It preserves payload bytes,
  zero-fills growth and invalidates cached native windows on a change.
- Both guest runtime probes and direct remap fixtures matched pinned QEMU
  on all three backends. Regressions cover the relocated source fault,
  retirement budget and reservations. Optimized and ASan/UBSan runs,
  the selected signatures, independent lockstep, and the existing app
  matrices passed. Address-hole reuse and wider mapping operations remain
  outside the profile.

## v0.2 AArch64 fractional numeric sorting

- The mapped allocation checkpoint `95058d1` passed hosted CI.
- Unmodified sbase `sort -n` matched pinned QEMU for integers, fractions,
  scientific notation, hexadecimal, long decimal and subnormal inputs
  on both guests across all three backends.
- Added default-profile scalar FADD, FSUB, FMUL, SCVTF and UCVTF,
  including fixed-point conversion, scalar/vector constants, D-lane SHL
  and multiword ADC/SBC carry chains used by libgcc. Floating-point
  arithmetic executes through checked fallback under the native backend.
- The optimized and ASan/UBSan application suites passed. AArch64
  lockstep covered 68 cases and 208 multi-instruction exits. RV64
  instruction and block comparisons and the 95 adapted signatures passed.
- Lexical sort remained within the previous native timing ranges. The
  RV64 graph and combined kernel were 5% and 7% slower than `95058d1`
  in the paired run. The workspace occupied about 1.5 GiB. See
  [BENCHMARKS.md](BENCHMARKS.md) for raw sample paths and uncertainty.

## v0.2 additional BusyBox applets

- The fractional-sort checkpoint `271c8d5` passed hosted CI.
- The pinned BusyBox configuration now exercises `head`, `tail` and
  `grep` alongside the original applets. The added paths run with stock
  musl and the existing bounded syscall policy.
- Nine applet invocations per architecture matched pinned QEMU on all
  backends in optimized and ASan/UBSan builds. The allocator guard fault
  also matched. These comparisons remain part of the optional local
  application suite.

## Advanced applications · static Lua

- The original Lua 5.4.9 CLI runs with stock musl on RV64 and AArch64.
  The staged scripts cover recursion, tables, coroutines, numeric math,
  strings, garbage collection and read-only inputs.
- Added a deterministic realtime clock, guest-only SIGINT disposition
  and signal masks. AArch64 gained the verified default-profile scalar
  operations reached by Lua and musl. The new FP operations use checked
  execution under the native backend.
- Optimized regressions, Lua and BusyBox comparisons, 95 selected RV64
  signatures, 79 AArch64 QEMU cases and the RV64 lockstep suites passed.

## Advanced applications · SQLite in memory

- The pinned upstream SQLite 3.53.4 library and C probe match QEMU on
  both guests and all three backends for in-memory SQL and transactions.
- AArch64 reached REV and scalar-lane SCVTF in the image. Added the
  corresponding byte-reversal and signed/unsigned scalar conversions.
  Optimized and ASan/UBSan probes passed, with 84 AArch64 lockstep cases.
  The in-memory probe required no new syscalls.

## Advanced applications · native dispatch

- Matched graph profiles found identical translation and guard counts
  across checkpoints. The native hot loop now carries the reservation
  state across generated blocks and refreshes it in checked execution.
- The pinned-CPU RV64 graph median fell from 39.10 to 33.68 ms against
  `d8a89f5`. The new reservation-entry regression, application probes,
  ASan/UBSan and pinned QEMU suites passed. Lua and SQLite are still
  faster under portable blocks on the measured inputs.

## v0.2.0-experimental release candidate

- Froze implementation at `ec28af7`. The final checkpoint adds release
  documentation only and reuses the verified sprint test and benchmark results.
- The [candidate guide](docs/V0.2.md) records the compatibility matrix,
  reproduction commands, implementation walkthrough, and next milestones.

## v0.2.0-experimental final local acceptance

- Corrected Linux-process `PT_PHDR` validation and added tests for both guests.
- Optimized and ASan/UBSan regressions, cached application fixtures against
  pinned QEMU, and byte-identical workspace builds passed. The final local
  candidate includes the changelog and the owner's versioning policy.
- Ready for separately approved integration and publication. Existing
  stable refs and release tags were preserved.

## v0.3 native profiling

- Added opt-in translation counters and timing, plus a matched two-guest
  benchmark runner with a sustained Lua fixture. Core tests passed.
- RV64 SQLite attempted 27,468 compilations (93.54 ms, with 66.36 ms in
  executable setup) versus 31 (0.12 ms) for paths. Lua attempted 12,801
  compilations. Full-cache clears invalidated 16,943 SQLite native blocks
  and 8,708 Lua native blocks. Results are in `build/v03-baseline-profile.json`.
- Hardware counters are unavailable on this host.

## v0.3 adaptive execution

- Added hot-block promotion with bounded compilation and executable memory,
  guard-based demotion, selective native invalidation across data mapping
  changes, and an experimental static C++ library. The interpreter is still
  the default.
- Optimized and ASan/UBSan regressions matched across the four backends.
  Pinned QEMU verification covered adaptive exits and precise faults, retained
  reservations, 95 selected RV64 signatures, and both guests' C, sbase,
  BusyBox, Lua and SQLite fixtures.
- The matched benchmark selected 64 visits. Versus v0.2 native, adaptive
  cut RV64 Lua from 80.80 to 17.90 ms and SQLite from 163.05 to 21.11 ms.
  Paths still favors eager native. The next implementation task is to
  isolate the cost of short native exits on Paths and measure a safe reduction
  in dispatch transitions. Cache scans and portable execution remain visible
  on long-running applications. See [benchmark methodology and ranges](BENCHMARKS.md#v03-adaptive-execution).

## v0.3 native dispatch

- Carry the successor PC between native calls and publish it before observation,
  checked execution and budget returns. Use shorter flag-preserving x86-64
  immediates when the value fits in 32 unsigned bits.
- AArch64 eager graph time fell from 36.37 to 32.90 ms versus `23893ac`.
  RV64 was within the sample ranges at 33.66 versus 33.88 ms. Both still use
  one dispatcher transition per generated block.
- Optimized and ASan/UBSan suites passed on all four backends. Local leak
  detection was disabled. Pinned QEMU verification passed 76 RV64 instruction
  fixtures, 50 RV64 block-exit runs, 86 AArch64 cases and both reservation
  sequences. All 95 selected architectural signatures and both compiled C
  workload oracles matched.
- Next, prototype bounded successor dispatch against the same counter set.
  Resolve successors through the live cache, and require an explicit budget
  and dispatch exit before any slow path can evict code or change mappings.

## v0.3 successor dispatch experiment

- Tested two bounded batches with live cache lookup. Roughly 93% of eager
  graph entries bypassed the full dispatcher, but graph times increased on
  both guests. Restored the `735fa8a` executor and retained the QEMU
  replacement regression and the multi-checkpoint benchmark runner.
- The prototype passed the optimized and ASan/UBSan suites, 52 RV64
  block-exit runs, 86 AArch64 cases, 76 RV64 instruction fixtures, both
  reservation suites and 95 selected architectural signatures. Local leak
  detection was disabled.
- Proceed to final release acceptance with the verified adaptive engine.
  Future dispatch work should reduce native calls or cache probes before
  adding another batching path. See the [successor measurements](BENCHMARKS.md#bounded-successor-dispatch-experiment).

## v0.3.0-experimental release candidate

- Reviewed promotion, demotion, adaptive resource accounting, mapping
  dependencies and executable-page lifetime, PC publication, retirement,
  reservations, tracing and the C++ embedding contract. The review found no
  release-blocking defect. The executor is unchanged from `18776a5`.
- Ran the documented RV64 and AArch64 adaptive examples and compiled and ran
  the static-library stepping example. The CLI binary matches the verified
  `735fa8a` build. Reused the optimized, sanitizer, application and pinned QEMU
  results for the unchanged engine.
- Checked tracked file types, credential patterns and machine-specific
  paths. Optional toolchains and generated outputs remain under ignored
  build directories. Reviewed the project license and upstream attribution.
- Await owner approval for integration, tagging and publication. The
  [candidate guide](docs/V0.3.md) records current support and reproduction.

## v0.4 staged dynamic linking

- Both guests run their pinned upstream musl 1.2.5 interpreter from the
  staged namespace. PIE, transitive dependencies, library TLS and
  constructor/destructor order, private file mapping and upstream sbase
  `cat` matched pinned QEMU stdout, stderr and status on all four backends.
- Added range edits, bounded file mappings and RELRO protection. Executable
  edits clear decoded and native caches. Data-only edits use versioned
  native dependency checks. Tested malformed ELF, missing and incompatible
  dependencies, mapping splits and replacement at a previously cached PC.
- Optimized and ASan/UBSan core and dynamic fixtures passed. Local leak
  detection was disabled. The static release applications, 95 selected
  architectural signatures, both reservation sequences, 52 RV64 block-exit
  runs, 86 AArch64 cases and 76 RV64 native instruction fixtures passed
  against the pinned references. Reproduce with `make dynamic-app`.

## v0.4 dynamic applications and runtime loading

- Verified the recovered foundation at `3c1674a` and pushed it to
  `feature/v0.4-dynamic-linking`. Hosted Linux verification passed.
- `make dynamic-app DYNAMIC_APP_ARGS=--full` verifies four upstream sbase
  utilities, seven BusyBox applets covering nine cases, Lua 5.4.9 and SQLite
  3.53.4 as dynamic applications on RV64 and AArch64. All four engine
  backends match pinned QEMU. The original static application paths remain
  covered.
- The runtime loading fixture verifies `dlopen`, `dlsym`, `dlclose`, dynamic
  TLS, transitive dependencies, missing names and retained DSO state.
  The first blocker was syscall 283, now modeled for one guest thread.
  A cache regression checks that a data window becomes inaccessible after
  an in-run protection edit.
- Recorded static and dynamic startup measurements for `cat`, including
  the guest interpreter-to-application handoff.
- Next, provision a pinned guest glibc pair and build a minimal startup probe
  before changing the loader. The current interpreter allowlist rejects
  glibc names, and RV64 hard-float ELF flags are outside the accepted ABI.
  The policy mutations in `make dynamic-app` reproduce both rejections.
  The local packages lack guest glibc and Python runtimes.

## v0.4 Debian prebuilt compatibility probe

- Pinned Debian glibc 2.41 and coreutils 9.7 for RV64 and AArch64. The
  unmodified `true`, `echo` and `cat` pass in the pinned QEMU references.
  Production Xenarch rejects the LP64D ELF flags or AArch64 glibc
  interpreter path. Full glibc staging also exceeds the staged input cap.
- The RV64 reference loader trace reaches compressed and uncompressed FSD
  and atomic memory operations flagged by the current decoder. A scratch
  AArch64 build reached 32-bit shifted MOVI after two diagnostic ELF policy
  changes. The new verified MOVI form exposes the next unsupported
  instruction, an LD1 lane load at loader offset `0x15c28`.
- Use `make glibc-probe` and the [blocker report](docs/GLIBC_PROBE.md).
  The staged musl profile remains the v0.4 release scope. Keep the glibc
  loader policy and the RV64 floating-point and atomic work in separate
  verified milestones.

## v0.4.0-experimental release candidate

- Reject a `PT_INTERP` entry placed after a loadable segment. The
  dynamic harness exercises the malformed order on RV64 and AArch64.
  Reviewed mapping edits, W^X, generation tracking, staged descriptor
  handling, loader auxv and single-threaded runtime TLS.
- Optimized and ASan/UBSan core tests passed, as did the full optimized
  dynamic matrix, the affected sanitized dynamic fixtures and the compiled
  C workload comparisons. Local leak detection was disabled. Reused the
  previously verified static application and architecture lockstep results
  for unchanged paths. Both release demos passed. Rebuilding the startup,
  transitive dependency and runtime-loading ELFs on both guests reproduced
  all six SHA-256 hashes.
- Tracked-file hygiene and attribution were checked. GitHub reported that
  the configured origin is public. The policy at acceptance held the push
  until the owner authorized public development and formal release. See the
  [candidate guide](docs/V0.4.md).
