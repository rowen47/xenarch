# Static application demonstration

## Upstream sbase utilities

`make runtime-app` builds original sbase 0.1 sources with musl 1.2.5 and
pinned GCC libraries. Both architectures use standard libc startup and
original diagnostics. AArch64 selects musl's own generic C `memcpy` and
`memset` rather than the architecture's SIMD assembly. No application
source is changed.

| Program and tested path | RV64 | AArch64 |
| --- | --- | --- |
| `cat -u`, binary inputs, missing-file diagnostic | Pass | Pass |
| `cksum`, multiple input files and missing file | Pass | Pass |
| `wc -lwc`, multiple text files and missing file | Pass | Pass |
| `sort -ru` and `sort -c`, lexical sort and disorder diagnostic | Pass | Pass |
| `sort -n`, signed decimal integers | Pass | Stops at `BTI c` (`0xd503245f`) at `__floatsitf+0` in the linked compiler runtime |
| `musl-runtime.c`, calloc/realloc/free and integer fscanf/printf | Pass | Pass |

Pass means all three Xenarch backends match pinned QEMU on stderr, stdout
and status. The table covers the listed invocations. Reproduce the AArch64
numeric path with `build/xenarch --linux --file numbers.txt build/runtime-app/aarch64/numbers.txt build/runtime-app/aarch64/sort.elf -n numbers.txt`.

The optional target expects `rv-compiler.deb` and `arm-libgcc.deb` under
`build-tools/runtime` (`RUNTIME_PACKAGES` overrides it). The runner verifies
the Ubuntu package checksums before extracting the needed `libgcc.a`.
The RV package supplies the rv64imac/lp64 multilib.
[RV64 compiler runtime](https://packages.ubuntu.com/noble/gcc-riscv64-unknown-elf) ·
[AArch64 compiler runtime](https://packages.ubuntu.com/noble-updates/libgcc-13-dev-arm64-cross)

## Original adapted cat and TLS regression

The demonstration builds sbase 0.1 `cat.c`, `concat.c` and `writeall.c`
from the upstream archive and links them with musl 1.2.5 startup and libc.
The RV64 build uses the soft-float ABI. The AArch64 build links musl's
generic C `memcpy` and `memset` in place of the SIMD routines. The original
diagnostic module pulled in quad-precision formatting helpers that were
unavailable in the workspace RV64 soft-float link. The test supplies minimal
error reporting for this build. The upstream program parses options, opens
named files, copies binary chunks, closes descriptors and returns its own status.

Keep both verified source archives in `build-tools/apps` or override the
directory with `APP_ARCHIVES`. The test checks each archive's SHA-256
before extraction. The archives, licenses and generated outputs remain in
ignored build directories. [sbase archive and checksum](https://dl.suckless.org/sbase/) · [musl 1.2.5 source](https://musl.libc.org/releases/musl-1.2.5.tar.gz)

Use the workspace-local GCC 13 cross-toolchains and pinned QEMU used by
the [dual-architecture workload target](V0.2.md). Run:

```sh
make static-app
build/xenarch --backend native --linux \
  --file input.bin build/static-app/aarch64/input.bin \
  build/static-app/aarch64/cat.elf -u input.bin
```

The test checks output and exit status on all three Xenarch backends and
pinned QEMU for both architectures. Its successful run concatenates a
binary input larger than one read buffer, a second file and the first file
again. The failure case checks the diagnostic, nonzero status and continued
copying of a later input. Xenarch also tests an existing host path that the
caller has not staged.

QEMU uses the real Linux file and process environment. Xenarch returns a
synthetic thread ID and supplies only staged files. File I/O and the
program's output and status are compared using equivalent inputs. The real
musl entry path and AArch64 TPIDR_EL0 are exercised. The demonstrated build
does not require guest `brk` or `mmap`. Their policy, permissions and cache
invalidation are covered by repository tests.
