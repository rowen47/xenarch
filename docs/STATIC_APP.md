# Static application demonstration

## Lua

`make lua-app` builds the original Lua 5.4.9 CLI with stock static musl
and pinned GCC libraries. Place `lua-5.4.9.tar.gz` under `APP_ARCHIVES`
alongside the musl archive. The runner checks the upstream SHA-256 and
builds the generic Lua configuration without readline, POSIX `popen` or
dynamic C modules. Third-party source and executables stay in ignored
directories. [Lua releases and checksums](https://www.lua.org/ftp/)

The RV64 and AArch64 builds match pinned QEMU for staged Lua scripts,
arithmetic and math, recursion, tables, strings, coroutines, garbage
collection and read-only file I/O. Fixed seeds and sorted output avoid
reference differences from real time and string hash ordering. The probe
also compares signal disposition and signal mask round trips. Xenarch
checks that unstaged reads, output-file creation, dynamic module loading
and subprocess calls cannot reach the host. Interactive terminal behavior,
OS signal delivery, wall-clock accuracy and writable files are outside
this profile. [Verification details](../TEST_REPORT.md)

## SQLite in-memory library probe

`make sqlite-app` builds the upstream SQLite 3.53.4 amalgamation with
stock static musl and a small C client. Place `sqlite-amalgamation-3530400.zip`
under `APP_ARCHIVES`. The runner verifies the upstream SHA3-256 and builds
with `SQLITE_THREADSAFE=0`, `SQLITE_OMIT_LOAD_EXTENSION` and
`SQLITE_TEMP_STORE=3`. These select a single-threaded library with memory
temporary storage and no dynamically loaded extensions.

The client opens `:memory:` and checks table creation, inserts, filtered
and ordered selects, count/sum/average, commit and rollback. Both guest
architectures match pinned QEMU across all backends. File-backed databases,
WAL, concurrent connections and the SQLite CLI remain outside this probe.
[SQLite downloads and checksums](https://www.sqlite.org/download.html)

## Upstream sbase utilities

`make runtime-app` builds original sbase 0.1 sources with musl 1.2.5 and
pinned GCC libraries. Both architectures use standard libc startup and
original diagnostics. AArch64 uses musl's stock `memcpy` and `memset`.
The emulator's virtual DCZID_EL0 selects the stock store loop for large
zero fills. No application or libc source is changed.

| Program and tested path | RV64 | AArch64 |
| --- | --- | --- |
| `cat -u`, binary inputs, missing-file diagnostic | Pass | Pass |
| `cksum`, multiple input files and missing file | Pass | Pass |
| `wc -lwc`, multiple text files and missing file | Pass | Pass |
| `sort -ru` and `sort -c`, lexical sort and disorder diagnostic | Pass | Pass |
| `sort -n`, signed decimal integer fixture | Pass | Pass |
| `sort -n`, fractional, hexadecimal, long-decimal and subnormal fixtures | Pass | Pass |
| `musl-runtime.c`, calloc/realloc/free, mapped-object growth and integer fscanf/printf | Pass | Pass |
| Stock `memcpy` and `memset`, 26 lengths at 16 offsets | Pass | Pass |
| Anonymous `mremap`, failure preservation, shrink and in-place regrowth | Pass | Pass |

Pass means all three Xenarch backends match pinned QEMU on stderr, stdout
and status. The table covers the listed invocations. Musl and libgcc
provide the software quad-precision operations. Xenarch executes the
integer carry chains and the required binary32 and binary64 instructions.

The optional target expects `rv-compiler.deb` and `arm-libgcc.deb` under
`build-tools/runtime` (`RUNTIME_PACKAGES` overrides it). The runner verifies
the Ubuntu package checksums before extracting the needed `libgcc.a`.
The RV package supplies the rv64imac/lp64 multilib.
[RV64 compiler runtime](https://packages.ubuntu.com/noble/gcc-riscv64-unknown-elf) ·
[AArch64 compiler runtime](https://packages.ubuntu.com/noble-updates/libgcc-13-dev-arm64-cross)

## Minimal static BusyBox

BusyBox 1.36.1 builds from original source and links stock musl. The
shell and networking applets are disabled. The following invocations
match pinned QEMU on RV64 and AArch64 using each Xenarch backend.

| Applet | Verified behavior |
| --- | --- |
| `echo` | Emits a literal argument |
| `cat`, `cksum` | Reads multiple named inputs including binary data |
| `wc -lwc` | Counts lines, words and bytes across named inputs |
| `head -n 2`, `tail -n 2` | Selects the first or last two lines from a staged file |
| `grep -n` | Matches a basic regex, reports no match and diagnoses malformed regex syntax |

`make busybox-app` also checks the allocator guard. After one heap page is
replaced by a fixed anonymous `PROT_NONE` mapping, the adjacent page remains
writable. A write into the guard triggers SIGSEGV under QEMU and the
corresponding store fault under Xenarch. A cached-block regression checks the
same permission change at the original guest PC.

Place the following additional archives in `RUNTIME_PACKAGES`, normally
`build-tools/runtime`. The script verifies their SHA-256 digests.

| Local filename | Source |
| --- | --- |
| `busybox-1.36.1.tar.bz2` | [BusyBox release](https://busybox.net/downloads/busybox-1.36.1.tar.bz2) |
| `rv-uapi.deb` | [Ubuntu RISC-V Linux UAPI headers](https://archive.ubuntu.com/ubuntu/pool/main/c/cross-toolchain-base/linux-libc-dev-riscv64-cross_6.8.0-25.25cross1_all.deb) |
| `arm-uapi.deb` | [Ubuntu AArch64 Linux UAPI headers](https://archive.ubuntu.com/ubuntu/pool/main/c/cross-toolchain-base/linux-libc-dev-arm64-cross_6.8.0-25.25cross1_all.deb) |

`make busybox-app BUSYBOX_ARGS=--stock-arm` runs the AArch64 BusyBox
verification only. The earlier `DUP V0.16B,W1` blocker was at the entry
of musl's AArch64 `memset`. Its byte fill and pair stores are now covered.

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

## Third-party source and licenses

Xenarch's MIT license covers its own source and fixtures. These optional
builds use separate upstream archives and runtime packages kept outside
Git. Preserve the applicable upstream notices when redistributing any
such source or built guest program. The source archives provide musl's
`COPYRIGHT`, sbase's `LICENSE`, BusyBox's `LICENSE`, and Lua's license
in `doc/readme.html`. The SQLite amalgamation carries its public-domain
notice. Consult the packaged GCC runtime notices for linked compiler
runtime objects.
