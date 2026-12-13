# RV64I support

| Group | Instructions |
| --- | --- |
| Upper immediate | LUI, AUIPC |
| Register-to-register | ADD, SUB, SLL, SLT, SLTU, XOR, SRL, SRA, OR, AND |
| Register-immediate | ADDI, SLLI, SLTI, SLTIU, XORI, SRLI, SRAI, ORI, ANDI |
| 32-bit operations | ADDW, SUBW, SLLW, SRLW, SRAW, ADDIW, SLLIW, SRLIW, SRAIW |
| Loads | LB, LH, LW, LD, LBU, LHU, LWU |
| Stores | SB, SH, SW, SD |
| Branches | BEQ, BNE, BLT, BGE, BLTU, BGEU |
| Jumps | JAL, JALR |
| Environment and ordering | ECALL, EBREAK, FENCE |

Loads and stores are little-endian and must be naturally aligned. Loads to x0 still check memory and can fault. A taken branch or jump to an unaligned address faults on the control-transfer instruction. A jump to an aligned, inaccessible address completes and the subsequent fetch faults. JALR clears target bit zero. The single-hart execution environment serializes observable effects, so FENCE has no extra runtime effect. Reserved FENCE field combinations are treated as ordinary FENCE as prescribed for a base implementation. EBREAK stops with a breakpoint fault.

Compressed, CSR, instruction-fetch fence, multiply/divide, atomic, floating-point, vector and privileged instructions are outside the profile. Unsupported and malformed encodings produce an illegal-instruction fault with the fetched word. This profile always checks a four-byte fetch, with IALIGN=32.

## Linux-style ECALLs

| Number | Operation | Semantics |
| --- | --- | --- |
| 64 | write | Capture bytes for fd 1 or 2. Guest a0 receives byte count or -EBADF, -EFAULT or -ENOSPC. Writes are all-or-nothing under the output cap. |
| 93 | exit | Stop with the low eight bits of a0. |
| 94 | exit_group | Same behavior for the single hart. |

Any other syscall stops with an unsupported-syscall fault. Arguments use a0–a2 and the syscall number uses a7. This initial ABI is for freestanding test programs.
