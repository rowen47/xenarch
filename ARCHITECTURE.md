# Architecture

```mermaid
flowchart LR
    ELF[Static RV64 or AArch64 ELF] --> Loader[ELF loader]
    Loader --> Machine[CPU state and guest memory]
    Machine --> Fetch[Checked fetch]
    Fetch --> Decode[Guest decoder]
    Decode --> IR[Semantic IR]
    IR --> Step[Step interpreter]
    IR --> Blocks[Portable block translator]
    Blocks --> JIT[Native x86-64 prefix]
    JIT --> Machine
    Step --> Semantics[Shared instruction executor]
    Blocks --> Semantics
    Semantics --> Machine
    Semantics --> Env[Linux syscall adapter]
    Semantics --> Observe[Trace, stop reason, and fault]
```

| Component | Interface and contract |
| --- | --- |
| Image loader | `load_elf(span)` returns a complete `Machine` or a `LoadError`. File fields use explicit little-endian reads and range arithmetic. Supports at most 128 program headers, a 16 MiB input and 64 MiB of mapped bytes including the stack. The entry must name a complete aligned instruction in executable file-backed bytes. The RVC ELF flag selects halfword fetch and alignment; unflagged images retain IALIGN=32. |
| Address space | `Memory` owns sparse, disjoint sorted regions. Permissions apply to byte ranges. A transfer can span adjacent regions if every byte is mapped with the requested permission. Reads and writes validate the entire range before copying. Ranges use exclusive ends and reject address overflow. |
| CPU state | `Cpu` holds PC, a shared integer bank, NZCV and the AArch64 thread pointer. Slot zero discards writes and reads as zero. Guest profiles map their architectural register names and define narrow result behavior. |
| Decode and IR | Each guest frontend yields one `ir::Operation` or rejection. IR carries operands, widths, predicates and side effects without guest opcode fields. The decoded record carries instruction length. |
| Execution backends | `run(Machine&, RunOptions)` selects the interpreter, portable blocks, eager native, or adaptive. Native code generation targets Linux x86-64. Execution owns the supplied machine during the call. Callers can inspect or resume its state at a run boundary. |
| Linux adapter | `linux_call` uses each profile's syscall registers. The freestanding ABI captures bounded output and handles exit. The opt-in process ABI adds an initial stack, guest-owned inputs, and bounded data mappings. |
| Faults and limits | `RunResult` reports exit, fault, or exhausted budget, plus retired count and captured output. A fault preserves PC, and prior instructions remain committed. Effects within the faulting instruction follow its ISA, including AArch64 STP's possible first-element store. A handled exit retires. |
| Observability | Optional trace records the attempted instruction index, PC, raw word when available, and next PC or fault cause and value. CPU registers and memory are inspectable at run boundaries. One-instruction budgets provide controlled stepping. |
| Verification | Tests exercise ELF loading, architectural state and CLI behavior, and compare the backends. Python arbitrary-precision arithmetic, LLVM MC and optional QEMU user-mode provide independent checks at different layers. |

## Translation and precise state

The step backend fetches and lowers one instruction per retirement attempt. Each cached block contains up to 16 lowered instructions. The per-run cache starts with 256 direct-mapped entries. A Linux process running in eager native or adaptive mode can promote to a two-way table with 2,048 entries after sustained collisions. A branch, jump, environment effect or fetch/decode fault ends a block. Deferred faults become observable only if execution reaches them with budget remaining.

Mapping syscalls end the block. Any addition, replacement, removal or
permission edit involving executable memory clears the run-local decoded
and native caches before the next fetch. Each native prefix records the base and version of data regions whose
host pointers it embeds. A change in the address space causes the dispatcher
to check those dependencies before its next dispatch. Removal makes the
recorded region absent. Growth, shrinkage, relocation, guard changes and a
new mapping at the same base receive a new version. This protects pointers,
range checks and permissions while keeping decoded IR and unaffected native
prefixes in the cache across data-only changes. Region edits prepare new
boundary pieces before replacing the old nodes, and every affected backing
gets a fresh version. The scan still has a cost proportional to cache size
when a mapping changes.

The native backend lowers a prefix of each block. A leaf function returns
successor PC and completed instruction count. It either completes the prefix or
stops before a memory operation whose alignment or range guard fails. A native
load or store uses a host backing pointer only after checking the effective
address against the immutable permitted region sampled by the compiler. The
dispatcher commits PC and retirement before continuing through the shared
executor from the exact fallback instruction. Tracing uses the shared executor,
as does a budget too small for the cached prefix. The block-exit observer
provides read-only access after state is materialized. See the [native
guard and mixed-width decision](docs/adr/0006-guarded-memory-rvc.md).

Adaptive mode starts with portable execution. A cached block becomes eligible
for promotion on its 64th visit, subject to the reservation and instruction
budget checks. Each run caps attempts at 4,096 and cumulatively charges mapped
code pages against 8 MiB. A failed compilation suppresses retries for that
cache entry. Three consecutive guard exits before half the native prefix
retires demote it. Cache replacement resets the visit history. Changes to a
native prefix's memory dependencies permit a fresh lowering against the new
mapping state. Tracing follows checked execution throughout.

## Experimental embedding

Build with `make lib` and link a C++20 program using
`g++ -std=c++20 -Iinclude driver.cpp build/libxenarch.a -o build/driver`.
Load a trusted byte span with `xenarch::load_elf` from
`xenarch/elf.hpp`. Pass a `ProcessConfig` to opt into the restricted
Linux process model and select explicit arguments, environment and staged
files. On success the result owns a `Machine`.

Call `xenarch::run(machine, options)` with a backend, instruction budget and
output limit. The result includes retirement, ordered output and a typed stop
reason. Inspect `machine.cpu` and use checked reads on `machine.memory`
between calls. A one-instruction budget provides stepping. Reuse the machine
after a budget stop to resume; each call starts with a new translation cache
and fresh budgets. Trace and native-exit observation run synchronously. The
caller must provide exclusive access and must avoid mutating the machine
inside an observer. This source-level interface is experimental.

## Implementation boundaries

Keep decode, semantic IR, execution state, memory policy, and fault timing inside Xenarch. These are the contracts the project investigates. The loader implements a bounded program-header subset with host ELF constants and delegates ELF inspection and fixture assembly/linking to existing tools where useful. General ELF, relocation and dynamic linking support should evaluate maintained libraries before expanding the parser.
