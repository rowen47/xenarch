# Xenarch

Xenarch runs controlled RV64IM, RV64IMC and AArch64 ELF programs on
x86-64 Linux, including staged musl dynamic programs. It offers a step interpreter, portable blocks, eager native
translation and adaptive execution. Native code covers selected register,
direct control-flow and guarded-memory operations. All four backends share
the same checked fallback, guest fault and syscall paths.

## Build and run

Use a C++20 compiler, GNU Make and Python 3. The verified toolchain was GCC 13.3 and Python 3.12 on Ubuntu 24.04.5. The engine links against the host C/C++ runtime. The build fetches no dependencies.

```sh
make -j4
make test
./build/xenarch --trace --stats ./build/fixtures/hello.elf
./build/xenarch --backend blocks --max-instructions 10000 ./build/fixtures/branch-and-bss.elf
./build/xenarch --backend native --stats ./build/fixtures/hello.elf
```

The hello fixture prints `hello from RV64I` and exits with status 42. Tracing and statistics go to stderr. The default backend is the interpreter. Native stats also show generated guest retirements, generated loads and stores, and guard misses. The CLI defaults to one million instructions and 64 KiB of combined guest output. `--max-instructions` sets the instruction budget, including zero. `--max-output` can lower the output cap. Status 124 signals a spent instruction budget and 125 signals a loader, guest, or host error. Guest exit statuses can collide with those values, so consult stderr or use the typed C++ API when distinguishing them matters.

`make sanitize` builds with AddressSanitizer and UndefinedBehaviorSanitizer. On hosts where LeakSanitizer cannot attach, use `ASAN_OPTIONS=detect_leaks=0 make sanitize`. `make test` uses QEMU user-mode, RISC-V GNU binutils and LLVM MC when available. It reports any skips. `make benchmark` compares the three backends on controlled counting, integer mix and load/store loops.

The opt-in `--linux` process profile provides a startup stack, static TLS,
explicit arguments and environment, bounded memory mappings, and read-only
staged inputs. The verified application matrix covers four original sbase
utilities, including numeric sort with stock musl, and seven applets from
a minimal static BusyBox build on both architectures. It also runs tested
paths in upstream Lua 5.4.9 and the SQLite 3.53.4 in-memory library. [Process ABI](ABI_SUPPORT.md) · [Application matrix](docs/STATIC_APP.md)

## v0.4.0-experimental release candidate

The candidate adds staged musl dynamic linking and runtime library loading on both guests.
`make dynamic-app DYNAMIC_APP_ARGS=--full` verifies the dynamic application
matrix with the workspace-local toolchains and pinned QEMU. [Release guide](docs/V0.4.md)

## Adaptive execution and embedding

`--backend adaptive` starts with portable blocks and promotes frequently visited
blocks to native code on Linux x86-64. Use `--hot-threshold N` to override the
64-visit default, or add `--profile` for cache and compilation counters on
stderr. The interpreter remains the default. See the [matched v0.2 comparison](BENCHMARKS.md#v03-adaptive-execution).

`make lib` builds the experimental static C++ library. The
[v0.3 candidate guide](docs/V0.3.md) includes a runnable C++ example,
adaptive demonstrations on both guest architectures and the verified
compatibility profile.

## Earlier releases

Start with the [v0.2 release guide](docs/V0.2.md) for the
compatibility matrix, dual-architecture demos, static Lua and SQLite,
and a walkthrough of the execution engine. The [v0.1 release notes](RELEASE.md)
retain the original baseline and toolchain setup.

## Project references

- [Changelog](CHANGELOG.md)
- [Architecture and contracts](ARCHITECTURE.md)
- [ISA support](ISA_SUPPORT.md) and [ABI support](ABI_SUPPORT.md)
- [Shared IR](docs/IR.md), [frontend guide](docs/FRONTEND.md), and [host backend guide](docs/HOST_BACKEND.md)
- [Threat model](SECURITY.md) and [known limitations](KNOWN_LIMITATIONS.md)
- [Continuous integration](docs/CI.md)
- [Requirements](REQUIREMENTS.md), [test report](TEST_REPORT.md), and [benchmarks](BENCHMARKS.md)
- [Prior art](PRIOR_ART.md), [roadmap](ROADMAP.md), and [progress](PROGRESS.md)

Only run locally generated or explicitly trusted inputs. The project is MIT-licensed. See [LICENSE](LICENSE).

## Instruction lockstep

Run `make lockstep` for the pinned QEMU instruction-level checks. Its default
reference path is `build-tools/qemu/usr/bin/qemu-riscv64`. Set `QEMU_REFERENCE`
to another path to the same binary. The test uses a private Unix-domain socket
inside the build directory and requires local socket IPC. Configure the sequence
range with `LOCKSTEP_ARGS='--seed 0x58454e01 --seeds 12'`. The harness writes
`verified.json` on success and a JSON mismatch report and runnable minimized
ELF on disagreement. Select actual native single-step execution with
`LOCKSTEP_ARGS='--backend native --seeds 32'`. [Reference contract](docs/adr/0004-qemu-lockstep.md)
