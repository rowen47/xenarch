# Benchmarks

The controlled RV64I counting loop executes 40,000,005 guest instructions, including setup and exit. `make benchmark` measures wall-clock time for the CLI including launch, ELF loading and cache construction. Each timed run asserts the retired count and exit status. Each backend has one warm-up and five timed samples. The backend order alternates. Tracing is disabled.

Host was an Intel Core i7-14700HX with Ubuntu 24.04.5 and kernel 7.0.0-44-generic. GCC 13.3 built the measured CLI with `-O2 -g`. Measurements used ordinary system scheduling.

| Backend | Samples (seconds) | Median (seconds) | Median throughput |
| --- | --- | ---: | ---: |
| Interpreter | 1.8480, 1.9594, 1.8321, 1.8529, 1.8392 | 1.8480 | 21.65 million guest instructions/s |
| Portable blocks | 0.3457, 0.3480, 0.3354, 0.3402, 0.3353 | 0.3402 | 117.58 million guest instructions/s |

The block backend was about 5.4 times faster on this workload. The loop repeatedly visits the same small block and does very little guest memory work. These measurements characterize hot-block dispatch for this fixture.
