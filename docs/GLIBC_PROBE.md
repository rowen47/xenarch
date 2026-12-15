# Debian glibc and prebuilt executables

The production loader still supports the staged musl profile. This probe
establishes the next blockers with genuine Debian binaries. It runs GNU
coreutils `true`, `echo` and `cat` with glibc 2.41 on pinned QEMU, then
checks the current Xenarch rejection on all four backends.

## Reproduce

Place these four Debian packages in `build-tools/glibc-debian`. The harness
verifies the SHA-256 values before extracting only the loader, guest
`libc.so.6` and three executables. It uses an isolated reference prefix
with controlled input and empty loader-cache and preload files. No package
installation is needed.

| Package | Debian checksum source |
| --- | --- |
| `libc6_2.41-12+deb13u6_arm64.deb` | [Debian arm64 libc6](https://packages.debian.org/en/trixie/arm64/libc6/download) |
| `libc6_2.41-12+deb13u6_riscv64.deb` | [Debian riscv64 libc6](https://packages.debian.org/en/trixie/riscv64/libc6/download) |
| `coreutils_9.7-3_arm64.deb` | [Debian arm64 coreutils](https://packages.debian.org/en/trixie/arm64/coreutils/download) |
| `coreutils_9.7-3_riscv64.deb` | [Debian riscv64 coreutils](https://packages.debian.org/it/trixie/riscv64/coreutils/download) |

```sh
mkdir -p build-tools/glibc-debian
cd build-tools/glibc-debian
for arch in arm64 riscv64; do
  curl -fLO "https://security.debian.org/debian-security/pool/updates/main/g/glibc/libc6_2.41-12+deb13u6_${arch}.deb"
  curl -fLO "https://deb.debian.org/debian/pool/main/c/coreutils/coreutils_9.7-3_${arch}.deb"
done
cd ../..
make glibc-probe
```

See `build/glibc-probe/results.json` for outcomes and the per-guest
`*.readelf`, `*.qemu-strace` and `true.qemu-instructions` files for ELF,
syscall and loader instruction evidence.

## Observed boundaries

- **RV64**. `PT_INTERP` is `/lib/ld-linux-riscv64-lp64d.so.1`. The
  executable and runtime headers carry RVC and double-float flags
  (`0x5`). Production rejects the ABI before interpreter lookup.
  On the QEMU `true` run, the first translated encoding rejected by the
  existing decoder was `0xb920` at loader offset `0x14c48`
  (`c.fsd fs0,112(a0)`). The trace also contains uncompressed FSD,
  AMOADD.W and AMOSWAP.W.RL. LP64D needs a floating-point register and
  calling-convention contract. CSR, rounding, exception and conversion
  support still require their own architecture tests.
  [RISC-V psABI](https://docs.riscv.org/reference/abi/riscv-cc-procedure-calling-convention.html)
- **AArch64**. Production rejects `/lib/ld-linux-aarch64.so.1` at the
  interpreter allowlist. In a scratch checkout, admitting just that name
  exposed `PT_GNU_PROPERTY` as the next rejection. Allowing that segment
  through the existing metadata-range check in the scratch build reached
  loader offset `0x17090` and faulted on `MOVI V31.4S,#0`. The independently
  tested 32-bit shifted MOVI form advances the scratch build to offset
  `0x15c28`, word `0x4d40845f` (`LD1 {V31.D}[1],[X2]`), after 1,049
  retirements. The production ELF policy retains its original restrictions.
  [Arm instruction reference](https://documentation-service.arm.com/static/6245c734b059dc5ff9a8bdab#page=1384)
- **Staging and Linux ABI**. Staging the complete runtime hits the 1 MiB
  input cap before ELF parsing. The libc files alone are 1,417,376 bytes
  on RV64 and 1,716,616 bytes on AArch64. Both libc files carry TLS
  templates and thread-pointer and indirect-relative relocations. AArch64
  also has packed RELR entries. The prebuilt programs require
  `__libc_start_main@GLIBC_2.34`. QEMU records startup paths including
  `faccessat`, `MAP_DENYWRITE`, `set_robust_list` and `prlimit64`.
  These traces describe the guest runtime's behavior under QEMU.

To repeat the AArch64 diagnosis, use a scratch source tree under `build/`.
In its `src/elf.cpp`, allow the exact AArch64 interpreter name alongside the
musl name and treat AArch64 `PT_GNU_PROPERTY` like the existing bounded note
metadata. Build the scratch CLI and run it with
`--linux --trace --stats --max-instructions 250000`, stage the interpreter
from `build/glibc-probe/arm64/lib`, and run
`build/glibc-probe/arm64/bin/true`. Stage only the interpreter for this
instruction-level diagnostic. Its first instruction failure occurs before
the runtime opens libc.

The next milestone is a separately verified glibc bring-up profile. Start
with AArch64 lane loads and GNU-property policy, then isolate the loader's
memory and syscall requirements. Keep RV64 LP64D behind an independently
verified F/D and atomic foundation. The staged musl profile meets the
agreed v0.4 acceptance scope.
