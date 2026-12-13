# Xenarch 0.1.0 experimental

This is the freeze point for the first Xenarch sprint. The supported workload is a
controlled, freestanding, static Linux-style RV64IM or RV64IMC executable using
the soft-float ABI. The interpreter, portable blocks and Linux x86-64 native
backend share guest state and a restricted environment. The native backend
emits host instructions for integer register operations, direct control flow,
and guarded loads and stores. See [ISA support](ISA_SUPPORT.md), [limitations](KNOWN_LIMITATIONS.md)
and the [threat model](SECURITY.md).

## Offline build and baseline checks

GCC 13.3.0, GNU Make 4.3 and Python 3.12.3 were used on Ubuntu 24.04.5. The
baseline commands use the host C/C++ runtime and require no downloads.

```sh
make -j4
make test
./build/xenarch --backend native --stats build/fixtures/hello.elf
```

The hello example exits with status 42. For a second clean build in the same
checkout, run `make BUILD=build-repro -j4` and compare the CLI binaries with
`sha256sum`. The checked-in guest and test inputs control every guest operation
used by the release checks.

## Optional local tools

The extended checks used Ubuntu packages `qemu-user=1:8.2.2+ds-0ubuntu1.20`,
`binutils-riscv64-linux-gnu=2.42-4ubuntu2.11`, and
`gcc-13-riscv64-linux-gnu`, `cpp-13-riscv64-linux-gnu` and
`gcc-13-riscv64-linux-gnu-base` at `13.3.0-6ubuntu2~24.04.1cross1`.
Retrieve these packages with `apt-get download` from a directory inside this
checkout when the versions are available. Extract the cross-compiler packages
with `dpkg-deb -x` into `build-tools/cross`, and binutils into
`build-tools/binutils`. From the QEMU package extract `./usr/bin/qemu-riscv64`
under `build-tools/qemu` using `dpkg-deb --fsys-tarfile` and `tar`. The GCC
driver produces assembly. GNU as and ld then assemble and link the freestanding
guest without a guest libc or sysroot. Paths can be overridden through
`QEMU_REFERENCE`, `RISCV_GCC` and `RISCV_BINUTILS`.

Use the [upstream 3.9.1 archive](https://codeload.github.com/riscv/riscv-arch-test/tar.gz/refs/tags/3.9.1)
as `build-tools/downloads/act-3.9.1.tar.gz`, or set `ACT_ARCHIVE`.
The runners verify the QEMU binary and archive digests before use. The Git
tree contains the Xenarch adapter and fixture generators under [MIT](LICENSE).
The runner reads upstream instruction bodies from the local archive, supplies
Linux write/exit hooks, and selects mode-appropriate alignment padding. The
archive carries the upstream copyright notices and license files. Follow the
applicable upstream notices if redistributing test sources, binaries, or
toolchain packages. Generated fixtures and local reference tools stay in
ignored build directories.

```sh
make architectural
make freestanding
make block-lockstep
make lockstep LOCKSTEP_ARGS='--seeds 32'
make lockstep LOCKSTEP_ARGS='--backend native --seeds 32'
make benchmark-release
```

The lockstep commands need private Unix-domain socket IPC. In a sandbox that
blocks that IPC, run the two approved local reference commands with a permission
profile that allows it. No TCP port is used. The legacy architectural runner
compares signatures against pinned QEMU. It is adapted architectural coverage
with current ACT certification and formal proof outside its scope.

For the full sanitizer run, set the optional reference tools on PATH for the
general CLI suite. LeakSanitizer was disabled in the sprint sandbox because
its attach operation was blocked.

```sh
export PATH="$PWD/build-tools/qemu/usr/bin:$PWD/build-tools/binutils/usr/bin:$PATH"
export LD_LIBRARY_PATH="$PWD/build-tools/binutils/usr/lib/x86_64-linux-gnu"
ASAN_OPTIONS=detect_leaks=0 make -j4 sanitize \
  SANITIZE_TARGETS='test architectural freestanding build-sanitize/lockstep-probe'
ASAN_OPTIONS=detect_leaks=0 make block-lockstep BUILD=build-sanitize
ASAN_OPTIONS=detect_leaks=0 make lockstep BUILD=build-sanitize \
  LOCKSTEP_ARGS='--backend native --seeds 32'
```

[Results](TEST_REPORT.md) · [Benchmarks](BENCHMARKS.md) · [Technical review](docs/REVIEW.md) ·
[Research assessment](PRIOR_ART.md#experimental-sprint-assessment) · [Roadmap](ROADMAP.md)

Development of the shared guest infrastructure and AArch64 profile is
documented separately in [the v0.2 checkpoint guide](docs/V0.2.md).
