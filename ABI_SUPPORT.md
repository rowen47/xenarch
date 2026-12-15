# Supported Linux user-mode ABI

| Profile | ELF | Stack slot | Syscall number | Arguments and result |
| --- | --- | --- | --- | --- |
| RV64IM / RV64IMC | RISC-V ELF64 LE soft-float ET_EXEC, optional RVC flag | x2 | x17 | x10–x15, result in x10 |
| AArch64 integer subset | AArch64 ELF64 LE ET_EXEC, flags zero | SP | x8 | x0–x5, result in x0 |

The default freestanding mode provides an empty aligned stack, `write` to
fd 1/2, and `exit` / `exit_group`. RV64 uses ECALL and A64 uses SVC #0.

## Opt-in static process profile

`--linux` or `load_elf(file, ProcessConfig)` creates a process. Its aligned
initial stack contains `argc`, null-terminated `argv` and `envp` tables,
and auxv. The CLI supplies the executable basename as `argv[0]`, passes
the arguments after the ELF, and copies only explicit `--env NAME=VALUE`
settings. Each vector is capped at 256 strings, and the complete initial
frame must fit in the 64 KiB stack. Auxv includes the mapped program header
table, entry, 4 KiB page size, synthetic UID/GID 1000, zero hardware feature
bits and a public deterministic 16-byte `AT_RANDOM` payload. The latter is
for reproducible startup and carries no entropy guarantee. A declared
`PT_PHDR` must precede load segments and match the program header table
in the file and in readable guest memory. ELF GNU_RELRO
metadata is accepted with the segment's original permissions.
One static `PT_TLS` template is supported, with a maximum of 1 MiB and a
power-of-two alignment up to 4 KiB. The loader validates the initialized
bytes against the file-backed readable mapping. The guest C runtime builds
the initial thread's TLS and zero-fills its uninitialized data. The runtime
sets RV64 `tp` or AArch64 `TPIDR_EL0`.

The AArch64 process profile allows unaligned ordinary integer and supported
vector data transfers through checked guest memory. Exclusive accesses
retain natural alignment and SP-based addressing retains the independent
16-byte stack-pointer check.

| Additional call | Policy |
| --- | --- |
| `openat` 56 | `AT_FDCWD` and read-only flags, including the guest's `O_LARGEFILE` and `O_CLOEXEC`. Exact matches against explicitly supplied guest names. |
| `read` 63 and `close` 57 | Immutable input bytes and independent descriptor offsets. fd 0 yields EOF. Reads into invalid or read-only guest memory return EFAULT without advancing. |
| `lseek` 62 | Signed offsets with SET, CUR and END on open staged files. Standard streams are nonseekable. |
| `readv` 65 and `writev` 66 | At most 64 checked 16-byte guest vectors per call. Output is captured on fd 1/2 within the ordinary cap. A bad vector returns an error without a partially applied transfer. |
| `ioctl` 29 | Open virtual descriptors report ENOTTY. This includes musl's terminal-size probe. |
| `set_tid_address` 96 | Returns a fixed single-thread TID of 1 for runtime startup. |
| `clock_gettime` 113 | `CLOCK_REALTIME` returns a deterministic 2000-01-01 UTC timestamp. Other clock IDs return `EINVAL`. |
| `rt_sigaction` 134 and `rt_sigprocmask` 135 | Guest-local SIGINT disposition and 64-bit signal mask for the single guest thread. Supports `SA_RESTART` and the AArch64 restorer field. Guest buffers are checked. The engine supplies no signal delivery or signal-frame execution. |
| `brk` 214 | Up to 1 MiB of page-rounded read/write heap after the image. Failure returns the existing break. |
| `mmap` 222 and `munmap` 215 | Private anonymous mappings from one bounded 16 MiB address arena, with optional read/write permissions and whole-mapping removal. A fixed mapping is allowed solely to replace the first allocated heap page with a one-page `PROT_NONE` guard for musl mallocng. Executable and file-backed mappings are rejected. |
| `mremap` 216 | Whole tracked anonymous read/write mappings only. The page-rounded sizes must be positive. Flags are zero or `MREMAP_MAYMOVE`. A move preserves the existing bytes, clears the original range and zero-fills newly mapped bytes. Mapping changes invalidate translations and reservations. The arena allocates increasing addresses and leaves reclaimed holes unused. |

Up to 16 immutable named inputs can be preloaded, with 1 MiB total. Names
are opaque and the guest cannot resolve them through the host filesystem.
Unlisted syscall numbers still fault explicitly. Threads, signal delivery
and general libc compatibility are outside this profile. The verified
static musl profile runs four unmodified sbase utilities,
including their original formatted diagnostics. [Application matrix](docs/STATIC_APP.md)

## v0.4 staged dynamic profile

Opt-in Linux processes may load an ET_EXEC or PIE with a `PT_INTERP` naming
`/lib/ld-musl-riscv64-sf.so.1` or `/lib/ld-musl-aarch64.so.1`, matching the
guest profile. The interpreter header must precede every loadable segment.
Stage the interpreter by that exact guest name. PIE and
interpreter load biases are fixed at `0x100000000` and `0x200000000`.
The loader maps disjoint page-rounded segments and starts at the interpreter's
entry, with `AT_BASE` identifying its bias and the remaining ELF auxv fields
describing the main program. The guest loader performs relocations, TLS and
symbol resolution. The static entry and syscall paths retain their policy.

Dynamic processes gain `F_GETFD`, `F_SETFD` and `fstat` for staged descriptors.
They also support the single-threaded private expedited `membarrier` query,
registration and barrier used by musl's runtime TLS path. An unregistered
barrier returns `EPERM`.
Private file mappings copy staged bytes into guest-owned storage. The last
partial page is zero-filled and later pages are inaccessible until replaced.
Executable file mappings require a compatible staged ELF64 shared image.
Fixed replacements and partial unmaps are confined to already mapped ranges
in the bounded arena, except for the existing malloc heap guard. `mprotect`
narrows existing permissions, including sealing relocations. W|X mappings
remain prohibited.
The dynamic profile currently supports neither address-hole reuse nor
general `MAP_FIXED_NOREPLACE`; `mremap` retains whole anonymous mapping
semantics. An edited anonymous extent may lose its whole-mapping tracking.

Run `make dynamic-app` with the pinned local tools and archives from the
[application setup](docs/STATIC_APP.md). The fixture stages the guest loader
and the exact dependency names. It checks PIE startup, calls, transitive
dependencies, global data, constructors, destructors, TLS and the mapping ABI
against pinned QEMU. The four sbase programs include lexical and numeric
sort, missing-file diagnostics and standard formatted output.

`make dynamic-app DYNAMIC_APP_ARGS=--full` also builds the seven configured
BusyBox applets, Lua 5.4.9 and the SQLite 3.53.4 in-memory probe. The builds
use unmodified upstream sources and the same guest musl. BusyBox uses the
existing minimal applet configuration with dynamic linkage enabled. Both
guests match pinned QEMU stdout, stderr and status across all four
backends for the tested scenarios.

The runtime loader fixture exercises `dlopen`, `dlsym` and `dlclose`,
including transitive dependencies, writable globals, function pointers,
dynamic TLS and missing names. Musl 1.2.5 retains the loaded libraries
after `dlclose`. A second open sees the same data, and destructors run at
process exit. Independent mapping regressions exercise actual removal and
replacement of executable pages.
