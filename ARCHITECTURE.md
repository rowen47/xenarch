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
    Step --> Semantics[Shared instruction executor]
    Blocks --> Semantics
    Semantics --> Machine
    Semantics --> Env[Linux syscall adapter]
    Semantics --> Observe[Trace, stop reason, and fault]
```

| Component | Interface and contract |
| --- | --- |
| Image loader | `load_elf(span)` returns a complete `Machine` or a `LoadError`. File fields use explicit little-endian reads and range arithmetic. Supports at most 128 program headers, a 16 MiB input and 64 MiB of mapped bytes including the stack. The entry must name a full aligned, executable, file-backed instruction. |
| Address space | `Memory` owns sparse, disjoint sorted regions. Permissions apply to byte ranges. A transfer can span adjacent regions if every byte is mapped with the requested permission. Reads and writes validate the entire range before copying. Ranges use exclusive ends and reject address overflow. |
| CPU state | `Cpu` holds PC and 32 integer registers. Writes to x0 are discarded. Guest arithmetic wraps modulo 2^64 before word-result sign extension where specified. |
| Decode and IR | `rv64::decode(word)` returns one `ir::Operation` or rejection. IR carries operands, widths, predicates and side effects without guest opcode fields. The runtime currently supplies RV64 register semantics, instruction length, address alignment, byte order and the initial Linux environment. |
| Execution backends | `run(Machine&, RunOptions)` selects the interpreter or portable block translator. It synchronously owns execution on the supplied machine. Callers provide exclusive access for the duration. The persistent machine state can be inspected or reused between calls. |
| Linux adapter | `linux_call` contains RV64 Linux register and syscall conventions. Writes validate and copy into bounded output records. The CLI replays captured output to the designated descriptor after execution. |
| Faults and limits | `RunResult` reports exit, fault, or exhausted budget, plus retired count and captured output. A fault preserves PC and the faulting instruction's destination or memory. Prior instructions remain committed. A terminating handled ECALL counts as retired. Host allocation and stream errors use host error reporting. |
| Observability | Optional trace records the attempted instruction index, PC, raw word when available, and next PC or fault cause and value. CPU registers and memory are inspectable at run boundaries. One-instruction budgets provide controlled stepping. |
| Verification | Tests exercise ELF loading, architectural state and CLI behavior, and compare the backends. Python arbitrary-precision arithmetic, LLVM MC and optional QEMU user-mode provide independent checks at different layers. |

## Translation and precise state

The step backend fetches and lowers one instruction per retirement attempt. The block backend caches up to 256 entries, each containing up to 16 contiguous lowered instructions. A branch, jump, environment effect or fetch/decode fault ends a block. A discovered fault is stored as a deferred result and becomes observable only if execution reaches it with budget remaining. Each executed IR operation goes through the same checked semantic executor and trace path. Block cache storage is scoped to one call to `run`. Guest execution cannot change executable bytes because W^X is enforced and permissions are fixed.

A native backend should lower these operations to a mature compiler backend and retain the same guest-state commit points. It needs checked memory and syscall slow paths, explicit side exits that materialize registers and PC, and a strategy for budget and trace parity. Future executable-memory mutation will require a generation or invalidation contract before translation entries can be reused.

## Implementation boundaries

Keep decode, semantic IR, execution state, memory policy, and fault timing inside Xenarch. These are the contracts the project investigates. The loader implements a bounded program-header subset with host ELF constants and delegates ELF inspection and fixture assembly/linking to existing tools where useful. General ELF, relocation and dynamic linking support should evaluate maintained libraries before expanding the parser.
