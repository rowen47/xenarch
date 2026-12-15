# Benchmarks

The controlled RV64I counting loop executes 40,000,005 guest instructions, including setup and exit. `make benchmark` measures wall-clock time for the CLI including launch, ELF loading and cache construction. Each timed run asserts the retired count and exit status. Each backend has one warm-up and five timed samples. The backend order alternates. Tracing is disabled.

Host was an Intel Core i7-14700HX with Ubuntu 24.04.5 and kernel 7.0.0-44-generic. GCC 13.3 built the measured CLI with `-O2 -g`. Measurements used ordinary system scheduling.

| Backend | Samples (seconds) | Median (seconds) | Median throughput |
| --- | --- | ---: | ---: |
| Interpreter | 1.8480, 1.9594, 1.8321, 1.8529, 1.8392 | 1.8480 | 21.65 million guest instructions/s |
| Portable blocks | 0.3457, 0.3480, 0.3354, 0.3402, 0.3353 | 0.3402 | 117.58 million guest instructions/s |

The block backend was about 5.4 times faster on this workload. The loop repeatedly visits the same small block and does very little guest memory work. These measurements characterize hot-block dispatch for this fixture.

## Native backend comparison

Measured on the same host and compiler with the RV64IM and x86-64 code generator
enabled. Each backend ran one warm-up and five timed samples per fixture. The
benchmark checks exit status, stdout, retired count, and nonzero native coverage
when requested. Each median is end-to-end CLI wall time.

| Workload | Guest instructions | Native guest instructions | Interpreter | Portable blocks | Native |
| --- | ---: | ---: | ---: | ---: | ---: |
| Decrement and branch | 40,000,005 | 40,000,004 | 21.77 M/s (1.8374 s) | 118.20 M/s (0.3384 s) | 415.03 M/s (0.0964 s) |
| Mixed add, shift, XOR and ADDW loop | 12,000,005 | 12,000,004 | 20.34 M/s (0.5900 s) | 114.20 M/s (0.1051 s) | 944.75 M/s (0.0127 s) |
| Checked load, update, store and branch | 10,000,011 | 2,000,009 | 20.28 M/s (0.4931 s) | 74.68 M/s (0.1339 s) | 79.36 M/s (0.1260 s) |

Native was 3.51×, 8.27×, and 1.06× the portable block throughput respectively.
The load/store loop starts each iteration with a native arithmetic instruction
and executes its memory operations and remaining IR in the shared executor.
These are controlled microbenchmarks. `make benchmark` prints the individual
wall-time samples and native instruction counts.

## 0.1.0 experimental release

The release run compared the same ELF bytes and checked each exit status and
output. The graph case additionally used the Python shortest-path oracle.
The timer includes process launch, ELF loading, translation and guest execution.
Each engine had a warm-up and seven samples, with the order rotated. Launches
used ordinary scheduling on the Intel Core i7-14700HX with GCC 13.3.0 and
QEMU user-mode 8.2.2. QEMU's throughput uses the Xenarch-verified guest
instruction count as its numerator. QEMU retirement was not independently
counted during timing.

| Workload | Guest instructions | Interpreter | Portable blocks | Native | QEMU |
| --- | ---: | ---: | ---: | ---: | ---: |
| Countdown | 40,000,005 | 23.95 | 112.86 | 441.35 | 2,755.70 |
| Integer mix | 12,000,005 | 22.36 | 116.60 | 992.26 | 1,485.67 |
| Checked load/store | 10,000,011 | 21.80 | 76.02 | 645.88 | 1,509.17 |
| C shortest paths, RV64IM | 18,133,134 | 23.03 | 96.74 | 387.32 | 1,740.57 |
| C shortest paths, RV64IMC | 18,133,134 | 23.15 | 97.18 | 411.24 | 1,628.84 |

Rates are millions of guest instructions per second computed from median wall
time. The native load/store samples ranged from 14.57 to 22.93 ms with a 15.48 ms
median. Native RV64IM shortest-path samples ranged from 43.64 to 56.56 ms
with a 46.82 ms median. QEMU ranged from 3.86 to 7.25 ms and 9.77 to 15.74 ms
on those two cases, respectively. These are observed ranges, with short timed
runs especially sensitive to launch and scheduling variation. All individual
samples and generated memory counts are saved in
`build/fixtures/benchmark-results.json`.

A freshly built `629ab68` native executable was interleaved on the two
uncompressed memory workloads. The guarded release path moved the load/store
median from **128.38 ms to 15.48 ms (8.3×)** and the C graph median from
**143.96 ms to 46.82 ms (3.1×)**. The old path interpreted all memory accesses.
The release graph native path retired 3,845,204 memory instructions with zero
guard misses. These workloads favor stable mappings and hot blocks. Guard
churn, cold translation cost, and Linux application throughput require their
own measurements. QEMU was faster on all five measured workloads.

To reproduce the baseline comparison, build `629ab68` in a separate directory
inside this checkout and run `make benchmark-release 'BENCHMARK_ARGS=--baseline path/to/old/xenarch'`.

## v0.2 dual-architecture checkpoint

Median end-to-end wall time in milliseconds from five interleaved samples,
with one warm-up per engine. Each row uses the same ELF and checks output
against the Python oracle. The comparison rebuilt the experimental tag and
this branch with the same GCC on the same host. QEMU numbers use the pinned
8.2.2 Linux-user binaries. Small workload timings are sensitive to process
startup and scheduling.

| Workload | Guest | Interpreter | Portable blocks | Native | QEMU |
| --- | --- | ---: | ---: | ---: | ---: |
| Paths | RV64IMC v0.1 | 781.50 | 186.34 | 44.03 | 10.48 |
| Paths | RV64IMC v0.2 | 771.69 | 174.10 | 49.79 | 10.48 |
| Paths | AArch64 v0.2 | 733.19 | 178.93 | 170.52 | 12.72 |
| Sort, matrix, recursive checksum | RV64IMC v0.1 | 76.51 | 18.09 | 8.06 | 4.27 |
| Sort, matrix, recursive checksum | RV64IMC v0.2 | 70.38 | 16.84 | 7.03 | 4.27 |
| Sort, matrix, recursive checksum | AArch64 v0.2 | 64.72 | 18.34 | 16.92 | 5.29 |

Before packing the width, flag and address mode metadata, the RV64 fetch
record grew from 80 to 88 bytes and the graph interpreter measured 877.50 ms.
The final record is 80 bytes again. The final graph run still shows a 13%
RV64 native median regression (49.14–52.88 ms versus 43.52–49.64 ms).
Retirement and native memory coverage were unchanged for RV64. The remaining
native timing difference has not been isolated.

On AArch64, generated code accounted for 1,536,096 of 17,930,701 graph
instructions (8.6%) and 429,632 of 1,369,214 kernel instructions (31.4%).
Native memory handled 147,456 and 138,148 instructions respectively.
These workloads frequently reach unsupported native flag or addressing
operations. The shared interpreter handles those regions with checked
memory and materialized CPU state.

After building the tagged baseline and running `make multiarch-workloads`,
reproduce with `PYTHONPATH=tests python3 tools/benchmark_multiarch.py build/xenarch PATH_TO_V01_XENARCH build-tools/qemu/usr/bin/qemu-riscv64 build-tools/qemu-arm/usr/bin/qemu-aarch64 build/multiarch-workloads`.
Raw samples go to `build/multiarch-workloads/performance.json`.

## Native AArch64 conditions and indexed memory

A follow-up comparison interleaved five timed samples after one warm-up for
the same AArch64 ELFs. Both builds used GCC 13.3 on the same machine.
The baseline was the first AArch64 checkpoint, `747d4d5`. Results are median
end-to-end wall times. Every sample was checked against the Python workload
oracle.

| AArch64 workload | Baseline native | Expanded native | Native retirements before → after |
| --- | ---: | ---: | ---: |
| Shortest paths | 170.34 ms | 47.30 ms | 1,536,096 → 17,435,630 of 17,930,701 |
| Sort/matrix/recursive checksum | 20.13 ms | 11.95 ms | 429,632 → 1,114,648 of 1,369,214 |

Coverage rose from 8.6% to 97.2% and from 31.4% to 81.4%, respectively. The
new native memory retirement counts were 3,782,092 for paths and 274,322 for
kernels. In the same interleaved comparison, the RV64IMC native graph median
was 51.77 ms before and 51.33 ms after. That does not resolve the timing gap
against the v0.1 tagged build reported above. Raw sample times for the
follow-up comparison are in `build/multiarch-workloads/native-expanded.json`
for this checkout.

## Native block dispatch

An instrumented RV64IMC graph run counted 6,184,441 native block calls,
31 native compilation attempts, 244 fetches, and 330,208 portable
instructions. It retired 3,845,204 generated memory instructions with no
guard misses. The call counts point to hot dispatch overhead. Hardware
counters were unavailable under the existing perf policy, and the gprof
run yielded no timing samples for this short workload. Disassembly exposed
an out-of-line wrapper and a software population count on successful memory
blocks. Dispatch now invokes the generated leaf directly and counts a
complete block's memory instructions at translation time. Guard exits still
count only the retired prefix. Lowering, guest register mapping, cache
indexing and guard predicates were unchanged in this experiment.

Rebuilt v0.1 and current Xenarch with GCC 13.3 and ran five rotated samples
after one warm-up, pinned to the same host logical CPU. The values below
are median end-to-end milliseconds from checked output. Pinned QEMU 8.2.2
ran the same guest ELF. The previous Xenarch native build is `f7e613c`.

| Workload | Guest | Interpreter | Blocks | Native | Previous native | v0.1 native | QEMU |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Paths | RV64IMC | 767.26 | 178.28 | 34.84 | 51.13 | 45.20 | 10.54 |
| Paths | AArch64 | 735.63 | 182.65 | 35.83 | 47.11 | — | 13.19 |
| Sort/matrix/recursive checksum | RV64IMC | 69.58 | 17.68 | 5.05 | 5.92 | 5.84 | 3.49 |
| Sort/matrix/recursive checksum | AArch64 | 60.23 | 17.27 | 6.69 | 7.47 | — | 4.25 |

Current RV64 native graph samples spanned 34.65–35.75 ms, versus
51.01–51.51 ms at `f7e613c` and 44.93–45.22 ms at the rebuilt v0.1 tag.
The dispatch changes eliminate the previously observed graph regression
in this run. This measures their combined effect on these workloads.
The benchmark script accepts an optional final argument for the previous
native executable and writes individual samples to
`build/multiarch-workloads/performance.json`.

The process ABI checkpoint repeated that comparison with the same affinity
and sample count. The RV64 graph native median was 34.36 ms (34.16–35.82),
versus 50.74 ms at `f7e613c`, 44.64 ms at the v0.1 tag and 10.13 ms in QEMU.
The AArch64 graph measured 33.84 ms native (33.42–34.98), 46.39 ms at
`f7e613c` and 12.94 ms in QEMU. Native kernel medians were 4.94 ms on RV64
and 6.54 ms on AArch64. The workloads use the existing freestanding ABI.

## Application cache investigation

The first BusyBox checkpoint also measured sbase 0.1 lexical sort on 256
fixed-seed lines through the standard musl process profile. Each backend
used the same ELF and file bytes. Five CPU-pinned interleaved samples after
one warm-up checked output against Python's sorted unique byte lines.
Reported values are median wall time, including ELF loading and translation.

| Guest | Interpreter | Blocks | Native | Pinned QEMU |
| --- | ---: | ---: | ---: | ---: |
| RV64 | 245.98 ms | 147.45 ms | 1,365.82 ms | 9.49 ms |
| AArch64 | 207.33 ms | 122.21 ms | 1,258.39 ms | 10.83 ms |

The native timings ranged from 1,363.92 to 1,374.47 ms on RV64 and
1,248.02 to 1,281.43 ms on AArch64. A separate instrumented build counted
276,055 translations for 837 distinct RV64 PCs and 239,180 for 780
distinct AArch64 PCs. Replacing existing cache entries accounted for
274,922 and 238,072 translations, respectively. The cache was recompiling
hot code, despite 73.0% and 59.4% native instruction coverage. The
freestanding graph medians in the same run were 35.42 ms (RV64) and
34.22 ms (AArch64), compared with 34.44 and 33.86 ms at `62022b0`.

## Two-way native process cache

Native Linux processes start with the compact table and promote after 128
replacements. The larger table has 1,024 sets with two entries each. A
separate compact dispatch path keeps the layout check off the freestanding
hot loop. The mapping-generation check clears both layouts before the next
block. Separate instrumentation counted 1,813 translations for RV64 and
1,828 for AArch64 on the same sort. Guard misses on AArch64 increased from
55,065 to 74,046. The longer-lived translations still reroute mismatching
memory windows through checked execution.

| Guest | Interpreter | Blocks | Native at `11cc66e` | Native | Pinned QEMU |
| --- | ---: | ---: | ---: | ---: | ---: |
| RV64 | 244.04 ms | 145.84 ms | 1,365.75 ms | 41.80 ms | 9.54 ms |
| AArch64 | 205.91 ms | 122.02 ms | 1,265.03 ms | 46.74 ms | 10.88 ms |

Five interleaved samples on the same pinned CPU gave native ranges of
41.43–43.03 ms on RV64 and 46.33–46.89 ms on AArch64. Guest retirement was
unchanged. The freestanding graph measured 35.91 versus 34.50 ms on RV64
and 34.09 versus 34.01 ms on AArch64 against `62022b0`. The RV64 graph
still improved on the v0.1 tag's 44.82 ms in the same run. Combined kernel
medians were 4.97 versus 4.86 ms on RV64 and 6.69 versus 6.44 ms on
AArch64. These are end-to-end wall times.

Reproduce with `PYTHONPATH=tests taskset -c 8 python3 tools/benchmark_sbase.py
build/xenarch build-tools/qemu/usr/bin/qemu-riscv64 build-tools/qemu-arm/usr/bin/qemu-aarch64
build/runtime-app PATH_TO_PREVIOUS_XENARCH` after `make runtime-app`.
Raw samples are stored in `build/runtime-app/sort-performance.json`.

## Stock musl build and freestanding recheck

Five rotated samples after warm-up on the same pinned CPU. Times are
end-to-end milliseconds including startup and translation. The lexical
sort now uses stock musl on both guests, including AArch64 SIMD memory
routines, so the earlier generic AArch64 build is a separate data point.
QEMU 8.2.2 and all Xenarch backends ran identical binaries for each row.

| Workload | Guest | Interpreter | Blocks | Native | Native at `62022b0` | v0.1 native | QEMU |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| sbase lexical sort | RV64 | 244.36 | 147.00 | 42.87 | — | — | 9.30 |
| sbase lexical sort | AArch64 | 197.84 | 131.37 | 47.24 | — | — | 10.73 |
| Paths | RV64 | 768.31 | 180.07 | 36.52 | 34.41 | 44.80 | 10.39 |
| Paths | AArch64 | 739.80 | 193.10 | 34.03 | 34.38 | — | 13.21 |
| Sort/matrix/recursive checksum | RV64 | 69.32 | 17.93 | 5.17 | 4.97 | 5.85 | 3.62 |
| Sort/matrix/recursive checksum | AArch64 | 61.16 | 17.99 | 7.02 | 6.60 | — | 4.37 |

Native sort samples ranged from 42.66–42.89 ms on RV64 and 47.00–47.62
ms on AArch64. AArch64 retired 55.0% of sort instructions in generated code
and counted 84,995 guards taking the checked path. RV64 retired 72.9% in
generated code. The RV64 graph measured 6% slower than `62022b0`, with
ranges of 36.08–36.58 ms and 34.19–35.06 ms respectively. The AArch64 kernel
measured 6% slower with ranges of 6.76–7.12 ms and 6.49–6.76 ms. These
samples do not isolate the source of either difference. Raw freestanding
samples are in `build/multiarch-workloads/performance.json`.

## Fractional numeric compatibility checkpoint

Repeated lexical sort and both freestanding workload families with the
same CPU affinity, five rotated samples, checked output and pinned QEMU
8.2.2. Both Xenarch versions used the same guest binaries. Native at
`95058d1` is from a fresh build of that commit. Values are median wall-clock
milliseconds including startup, ELF loading and translation.

| Workload | Guest | Interpreter | Blocks | Native | Native at `95058d1` | v0.1 native | QEMU |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| sbase lexical sort | RV64 | 243.69 | 148.55 | 43.08 | 43.42 | — | 9.47 |
| sbase lexical sort | AArch64 | 203.53 | 130.94 | 47.57 | 48.47 | — | 10.83 |
| Paths | RV64 | 784.12 | 196.30 | 40.27 | 38.26 | 46.65 | 10.60 |
| Paths | AArch64 | 751.64 | 191.33 | 34.40 | 33.79 | — | 13.29 |
| Sort/matrix/recursive checksum | RV64 | 69.38 | 17.38 | 5.43 | 5.09 | 5.74 | 3.56 |
| Sort/matrix/recursive checksum | AArch64 | 61.58 | 17.43 | 7.02 | 6.69 | — | 4.16 |

Native lexical sort ranged from 42.76–45.85 ms on RV64 and 46.79–48.91 ms
on AArch64. All backends preserved retirement counts. Native coverage,
memory retirements and guard counters matched the prior native executable.
RV64 graph medians were 5% slower than `95058d1` with overlapping ranges
of 39.37–40.38 ms and 36.82–40.20 ms. RV64 kernel medians were 7% slower
with ranges of 5.16–5.60 ms and 4.98–5.12 ms. This run does not isolate the
cause. The two-way process cache improvement remains visible in lexical
sort. The lexical timings do not measure the new floating-point fallback.

## Advanced applications and native dispatch

Matched `-O2 -g` builds ran the same guest executables on pinned CPU 8.
Five interleaved samples after warm-up checked output and guest retirement
counts. Times are end-to-end milliseconds including process startup, ELF
loading and translation. The numeric Lua and SQLite inputs are the same
controlled compatibility fixtures. The QEMU 8.2.2 binaries were pinned
and checksum-verified. Raw samples are in
`build/multiarch-workloads/advanced-sprint-final-performance.json`.

| Workload | Guest | Interpreter | Blocks | Native | Native at `d8a89f5` | QEMU |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Graph | RV64 | 770.89 | 182.10 | 33.68 | 39.10 | 10.28 |
| Graph | AArch64 | 749.84 | 192.73 | 33.37 | 33.89 | 12.94 |
| Combined kernels | RV64 | 69.56 | 17.90 | 4.89 | 5.16 | 3.41 |
| Combined kernels | AArch64 | 61.16 | 18.04 | 6.79 | 6.76 | 4.08 |
| Lua numeric | RV64 | 31.19 | 25.04 | 83.94 | — | 23.03 |
| Lua numeric | AArch64 | 26.91 | 20.98 | 68.17 | — | 25.66 |
| SQLite in memory | RV64 | 28.55 | 24.98 | 166.17 | — | 41.96 |
| SQLite in memory | AArch64 | 24.53 | 21.75 | 145.39 | — | 47.73 |

The RV64 graph native medians at `62022b0` and v0.1 were 34.90 and
45.13 ms. The final build ranged from 32.87–40.18 ms versus 38.27–40.04 ms
at `d8a89f5`. An isolated build of `3a42b4c` with only the dispatch change
measured 32.91 ms versus 39.05 ms before it. The raw trial samples are in
`build/multiarch-workloads/advanced-sprint-performance.json`.

Hardware profiling was unavailable under the host's `perf_event_paranoid=4`
policy. Separate instrumented builds of `62022b0`, `d8a89f5` and `3a42b4c`
each counted 6,184,791 graph dispatches, 31 translations, no replacements,
50,071 block entries into the portable path and zero memory guard misses.
The `gprof` samples attributed 91–94% of sampled host text time to the
dispatch function with native entry inlined. The samples omit generated
machine code and do not resolve the cost of individual register transfers.
The measured change carries reservation state across consecutive native
exits and refreshes it after checked execution or an observer callback.

Lua and SQLite were faster through portable blocks on these small cases.
For example, an instrumented Lua run at `3a42b4c` translated 12,801 RV64
and 10,918 AArch64 blocks. The final application runs counted roughly
6,000–10,400 native guard exits per workload. Translation and guard costs
in these processes merit separate investigation.

## v0.3 adaptive execution

Matched GCC 13.3 `-O2 -g` builds ran the same guest ELFs on CPU 8 of an
i7-14700HX. The v0.2 binary matches the release acceptance hash. The runner
verifies both QEMU 8.2.2 hashes, checks stdout and success status against QEMU,
and checks equal guest retirement across Xenarch modes. The values below are
median milliseconds and sample ranges from seven rotated samples after warm-up.
They include startup, translation and guest execution. Timing and profiling
are separate runs. The sustained Lua script adds 6,000 iterations combining
floating-point operations, table access and branches. SQLite exercises
allocation, queries and transactions, and sort uses 256 seeded records.

| Workload | Interpreter | Blocks | Native | Adaptive | v0.2 native | QEMU |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| RV64 paths | 770.18 [762.42–777.93] | 183.74 [181.39–185.94] | 34.33 [33.98–34.96] | 39.24 [38.98–39.93] | 32.70 [32.50–34.17] | 10.07 [10.02–10.23] |
| RV64 kernels | 69.11 [68.60–69.95] | 17.74 [17.64–18.18] | 4.80 [4.57–5.93] | 4.90 [4.76–5.02] | 4.74 [4.60–4.82] | 3.15 [3.11–3.33] |
| RV64 lua | 31.43 [30.87–33.57] | 24.66 [24.33–25.45] | 55.60 [54.29–62.09] | 17.90 [17.37–18.25] | 80.80 [79.06–82.30] | 23.40 [22.85–24.01] |
| RV64 lua-sustained | 223.97 [223.49–224.45] | 106.76 [105.98–107.45] | 59.95 [59.70–60.14] | 33.05 [32.76–33.36] | 92.66 [91.57–93.05] | 23.92 [23.69–24.22] |
| RV64 sqlite | 28.03 [27.78–30.01] | 24.22 [23.89–30.17] | 129.29 [127.56–139.03] | 21.11 [20.85–21.44] | 163.05 [161.32–175.38] | 41.36 [41.09–42.41] |
| RV64 sort | 241.42 [240.21–249.38] | 148.83 [147.78–151.80] | 40.52 [40.13–42.23] | 40.10 [39.76–40.52] | 41.64 [41.04–42.97] | 9.07 [9.02–9.42] |
| AArch64 paths | 752.28 [750.03–758.17] | 191.72 [191.35–192.76] | 36.08 [35.88–36.88] | 37.73 [37.44–37.95] | 32.91 [32.64–33.65] | 12.68 [12.56–12.76] |
| AArch64 kernels | 61.27 [61.02–61.42] | 18.00 [17.93–18.40] | 6.70 [6.54–6.95] | 6.62 [6.46–6.77] | 6.44 [6.31–6.57] | 3.89 [3.80–4.00] |
| AArch64 lua | 26.90 [26.75–27.11] | 20.52 [20.36–20.75] | 42.64 [42.20–43.10] | 16.15 [15.83–16.54] | 64.42 [64.23–65.13] | 25.55 [24.81–25.96] |
| AArch64 lua-sustained | 114.50 [114.02–115.25] | 54.44 [54.20–54.93] | 55.81 [55.44–56.85] | 31.56 [31.27–31.86] | 82.74 [82.17–83.21] | 26.52 [25.98–26.79] |
| AArch64 sqlite | 24.35 [24.21–24.84] | 21.02 [20.95–21.26] | 115.12 [114.58–115.45] | 19.37 [18.89–19.59] | 145.89 [145.13–146.95] | 47.57 [46.94–47.72] |
| AArch64 sort | 202.49 [200.24–203.42] | 134.51 [133.51–135.41] | 45.08 [44.90–45.71] | 45.92 [45.62–53.40] | 45.99 [44.90–46.30] | 10.40 [10.32–10.64] |

Three-sample trials of thresholds 4, 16 and 64 favored 64 for both Lua and
SQLite and kept the kernel variation under 0.3 ms. In the final RV64 SQLite
profile, 34 mapping changes remained. Selective invalidation reduced native
entries discarded after mapping changes from 16,943 in the original cache
to 1,206 in eager native. Adaptive lowered that to two and reduced native
attempts from 27,468 in the original cache to 157. Of eager native's 73.75 ms
in compilation in the final run, 50.85 ms was in executable setup. Adaptive
spent 0.62 ms compiling and emitted 34 KB of host instructions versus 6.05 MB
eagerly. Both modes had 74,050 decoded-cache hits and 20,438 misses, including
18,229 replacements. Adaptive reduced SQLite guard exits from 9,650 to 283
and used the portable path on 89,395 entries.

The RV64 graph spent only 0.13 ms compiling and dispatched 6.18 million
generated prefixes of roughly three guest instructions apiece. A matched
dispatcher-layout experiment improved adaptive graph timing from 49.49 to
42.39 ms on RV64 and from 40.07 to 37.66 ms on AArch64. Eager native still
won on the graph and remained about 5% slower than the release on RV64 and
10% slower on AArch64 in the final run. Reduced dispatcher crossings and
lowering frequently used portable instructions remain candidates for
investigation. The sampled prefix timings include the call and the generated
body. Emitted register access counts describe static code, and do not measure
dynamic host instructions. Raw timing ranges capture this run's variation
only. They do not measure hardware-counter variation, fully warmed in-process
execution, or performance across hosts. QEMU uses a different user-mode
implementation and fewer input restrictions.

Provision the pinned tools described in [the release guide](docs/V0.2.md),
then build fixtures with `make multiarch-workloads runtime-app lua-app sqlite-app`.
Build v0.2 from its tag into a separate workspace-local directory with the
same compiler and flags. On this host the release executable was
`build-acceptance-a/xenarch`.

```sh
PYTHONPATH=tests taskset -c 8 python3 tools/benchmark_adaptive.py \
  build/xenarch build-acceptance-a/xenarch \
  build-tools/qemu/usr/bin/qemu-riscv64 build-tools/qemu-arm/usr/bin/qemu-aarch64 \
  build build/v03-adaptive-final.json --samples 7 --threshold 64
```

The optional threshold experiment used `--samples 3 --threshold 4
--threshold 16 --threshold 64`, with output in `build/v03-adaptive-trials.json`.

## v0.3 native dispatch

The same seven-sample method compared `23893ac` with the dispatch change
using `--checkpoint build/xenarch-23893ac --backends blocks native
--threshold 64`. The common guest outputs, exit status and Xenarch retirement
counts matched. Median end-to-end milliseconds follow. Raw ranges and
counter profiles are in `build/v03-dispatch-final.json`.

| Workload | v0.2 native | Native before → after | Blocks before → after | Adaptive before → after | QEMU |
| --- | ---: | ---: | ---: | ---: | ---: |
| RV64 graph | 33.24 | 33.88 → 33.66 | 180.54 → 182.03 | 38.82 → 39.47 | 10.02 |
| RV64 kernels | 4.65 | 4.68 → 4.69 | 17.59 → 17.65 | 4.78 → 4.84 | 3.13 |
| AArch64 graph | 33.87 | 36.37 → 32.90 | 196.86 → 197.92 | 39.11 → 36.60 | 12.97 |
| AArch64 kernels | 6.35 | 6.70 → 6.63 | 18.12 → 17.39 | 6.74 → 6.55 | 3.92 |

Eager graph profiles still show 6.18 million RV64 or 4.97 million AArch64
native entries, 31 compilation attempts and 31 cache misses per guest.
Mapping changes, guard misses and replacements were zero. Holding the PC in
the dispatcher removes a store and subsequent load across native calls.
Dynamic guest register transfers were outside the measurement. Static
emitted guest register access counts stayed constant and emitted code shrank
by 23% on RV64 and 21% on AArch64.

Eager native Lua, sustained Lua, SQLite and sorting medians improved by
2–6% on both guests. Adaptive AArch64 SQLite moved from 19.08 to 19.44 ms
with overlapping ranges, and adaptive RV64 graph was about 2% slower.
AArch64 eager graph ranges were 35.93–38.10 ms before and 32.27–35.48 ms
after. RV64 eager graph ranges overlapped at 33.36–33.93 ms before and
33.44–34.13 ms after. Direct chaining remains a follow-up experiment.

## Bounded successor dispatch experiment

Two prototypes entered up to 16 consecutive native blocks by probing the
live cache. Each successor still performed a cache lookup and called the
existing native function. A miss, partial block, guard failure, reservation
or exhausted budget returned control to the normal dispatcher. The second
prototype accumulated retirement across the batch. Both were dropped after
the timing runs.

On RV64 graph, 5,762,647 of 6,184,441 eager native entries bypassed the full
dispatcher. On AArch64, 4,622,840 of 4,967,833 did so. Compilation stayed at
31 attempts and about 0.1 ms per guest. The fast path kept the native calls
and cache probes and added batch bookkeeping. The first prototype raised
eager graph medians from 33.64 to 40.25
ms on RV64 and from 32.35 to 36.22 ms on AArch64. Accumulating retirement
reduced the loss, but the slowdown reproduced in the full workload run.

Median elapsed milliseconds from seven rotated samples pinned to CPU 8.
Columns with three values show portable blocks, eager native and adaptive
at 64 visits, in that order. Timings include startup. The runner verified
stdout and exit status against pinned QEMU and equal Xenarch retirement.

| Workload | v0.2 eager | `23893ac` | `735fa8a` | Batch prototype | QEMU |
| --- | ---: | --- | --- | --- | ---: |
| RV64 graph | 32.83 | 181.85 / 34.44 / 39.17 | 182.10 / 33.69 / 40.10 | 189.25 / 37.75 / 43.83 | 10.06 |
| AArch64 graph | 33.29 | 192.84 / 36.31 / 37.94 | 197.14 / 32.35 / 35.63 | 196.69 / 34.30 / 39.55 | 12.74 |
| RV64 kernels | 4.66 | 17.70 / 4.66 / 4.92 | 17.81 / 4.72 / 4.96 | 18.00 / 4.91 / 4.97 | 3.22 |
| AArch64 kernels | 6.34 | 17.96 / 6.67 / 6.66 | 17.31 / 6.51 / 6.48 | 17.95 / 6.71 / 6.70 | 3.93 |

The full run also included numeric and sustained Lua, SQLite and sort. Their
eager and adaptive medians moved at most 4% in either direction relative to
`735fa8a`. The graph eager ranges were 33.20–34.84 ms versus 37.32–40.33 ms
on RV64 and 32.15–32.98 ms versus 34.02–36.86 ms on AArch64. The sample
ranges describe this host and run. Compilation and prefix sampling were
measured in separate profiled invocations.

The local `build/v03-successor-full.json` contains raw timings and counters.
`build/v03-successor-experiment.patch` and
`build/xenarch-successor-aggregate` retain the rejected trial in the ignored
build directory. The benchmark command used
`--checkpoint build/xenarch-735fa8a --previous-checkpoint build/xenarch-23893ac
--backends blocks native --threshold 64 --samples 7`.

## v0.4 dynamic musl startup

Upstream sbase `cat` read the same 2,304-byte file in all runs. Nine rotated
wall-clock samples followed one warm-up per mode on CPU 8. The comparable
v0.3 baseline executable is the verified `735fa8a` build carried into the
v0.3 release. Figures are medians in milliseconds.

| Guest and backend | v0.3 static | v0.4 static | v0.4 dynamic | v0.4 stop at ELF entry |
| --- | ---: | ---: | ---: | ---: |
| RV64 interpreter | 2.15 | 2.05 | 4.70 | 4.50 |
| RV64 blocks | 2.22 | 2.21 | 3.84 | 3.71 |
| RV64 eager native | 3.04 | 3.09 | 8.75 | 7.36 |
| RV64 adaptive | 2.24 | 2.23 | 4.65 | 4.50 |
| RV64 pinned QEMU | 3.36 | 3.36 | 6.23 | — |
| AArch64 interpreter | 2.11 | 2.03 | 3.95 | 3.92 |
| AArch64 blocks | 2.13 | 2.17 | 3.55 | 3.28 |
| AArch64 eager native | 2.91 | 2.95 | 8.06 | 6.99 |
| AArch64 adaptive | 2.18 | 2.20 | 4.40 | 4.22 |
| AArch64 pinned QEMU | 3.88 | 3.88 | 6.99 | — |

An untimed guest trace located the first main executable instruction.
The loader retired 40,063 of 43,553 instructions on RV64 and 25,860 of
28,687 on AArch64 before that boundary. The last column times a separate
run with the instruction budget set to stop at that entry. It includes
host launch, reading staged inputs and loader execution. It excludes
application execution and post-entry CRT startup. QEMU results are
end-to-end and use a different Linux-user implementation.

```sh
PYTHONPATH=tests taskset -c 8 python3 tools/benchmark_dynamic.py \
  build/xenarch build/xenarch-735fa8a \
  build-tools/qemu/usr/bin/qemu-riscv64 build-tools/qemu-arm/usr/bin/qemu-aarch64 \
  build build/v04-dynamic-cat.json
```

Build inputs with `make runtime-app dynamic-app`. The JSON contains the
individual samples and the guest instruction counts for this short startup
workload.
