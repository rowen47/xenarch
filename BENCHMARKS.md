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
