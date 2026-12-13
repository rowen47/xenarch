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
