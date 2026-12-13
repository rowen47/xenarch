# Architecture

```mermaid
flowchart LR
    ELF[Static RV64 ELF] --> Loader[ELF loader]
    Loader --> Machine[CPU state and guest memory]
    Machine --> Fetch[Checked fetch]
    Fetch --> Decode[RV64 decoder]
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
| Execution backends | `run(Machine&, RunOptions)` selects the interpreter, portable blocks, or opt-in native x86-64. It synchronously owns execution on the supplied machine. Callers provide exclusive access for the duration. The persistent machine state can be inspected or reused between calls. |
| Linux adapter | `linux_call` uses each profile's syscall registers. The freestanding ABI captures bounded output and handles exit. The opt-in process ABI adds an initial stack, guest-owned inputs, and bounded data mappings. |
| Faults and limits | `RunResult` reports exit, fault, or exhausted budget, plus retired count and captured output. A fault preserves PC, and prior instructions remain committed. Effects within the faulting instruction follow its ISA, including AArch64 STP's possible first-element store. A handled exit retires. |
| Observability | Optional trace records the attempted instruction index, PC, raw word when available, and next PC or fault cause and value. CPU registers and memory are inspectable at run boundaries. One-instruction budgets provide controlled stepping. |
| Verification | Tests exercise ELF loading, architectural state and CLI behavior, and compare the backends. Python arbitrary-precision arithmetic, LLVM MC and optional QEMU user-mode provide independent checks at different layers. |

## Translation and precise state

The step backend fetches and lowers one instruction per retirement attempt. The block backend caches up to 256 entries, each containing up to 16 contiguous lowered instructions. A branch, jump, environment effect or fetch/decode fault ends a block. A discovered fault is stored as a deferred result and becomes observable only if execution reaches it with budget remaining. Each executed IR operation goes through the same checked semantic executor and trace path. Block cache storage is scoped to one call to `run`. Fixed executable permissions prevent guest modification of code. Mapping syscalls end the block and changes to data regions invalidate the complete cache before the next block can run.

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

## Implementation boundaries

Keep decode, semantic IR, execution state, memory policy, and fault timing inside Xenarch. These are the contracts the project investigates. The loader implements a bounded program-header subset with host ELF constants and delegates ELF inspection and fixture assembly/linking to existing tools where useful. General ELF, relocation and dynamic linking support should evaluate maintained libraries before expanding the parser.
