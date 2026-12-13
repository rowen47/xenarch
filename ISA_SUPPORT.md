# RV64IM and integer RV64C support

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
| 64-bit multiplication | MUL, MULH, MULHSU, MULHU |
| 64-bit division and remainder | DIV, DIVU, REM, REMU |
| 32-bit multiplication, division and remainder | MULW, DIVW, DIVUW, REMW, REMUW |

Loads and stores are little-endian and must be naturally aligned. Loads to x0 still check memory and can fault. A taken branch or jump to an unaligned address faults on the control-transfer instruction. A jump to an aligned, inaccessible address completes and the subsequent fetch faults. JALR clears target bit zero. The single-hart execution environment serializes observable effects, so FENCE has no extra runtime effect. Reserved FENCE field combinations are treated as ordinary FENCE as prescribed for a base implementation. EBREAK stops with a breakpoint fault.

CSR, instruction-fetch fence, atomic, floating-point, vector and privileged instructions are outside the profile. Unsupported and malformed encodings produce an illegal-instruction fault with the fetched word. Unflagged ELF images use four-byte fetches and IALIGN=32.

## Compressed integer profile

ELF images with EF_RISCV_RVC enable IALIGN=16. Their instruction stream can
interleave 16- and 32-bit instructions, including 32-bit instructions at
halfword addresses. The upper parcel of a 32-bit instruction is permission
checked separately. Links from compressed calls advance by two bytes.

| Group | Instructions |
| --- | --- |
| Arithmetic, immediates and moves | C.NOP, C.ADDI, C.ADDIW, C.ADDI16SP, C.ADDI4SPN, C.LI, C.LUI, C.MV, C.ADD, C.ADDW, C.SUB, C.SUBW |
| Logic and shifts | C.AND, C.ANDI, C.OR, C.XOR, C.SLLI, C.SRLI, C.SRAI |
| Memory | C.LW, C.LD, C.SW, C.SD, C.LWSP, C.LDSP, C.SWSP, C.SDSP |
| Control and environment | C.J, C.JR, C.JALR, C.BEQZ, C.BNEZ, C.EBREAK |

Architectural hints have no visible effects. Reserved encodings, compressed
floating-point instructions and additional Zc encodings trap. [RISC-V C extension](https://docs.riscv.org/reference/isa/v20240411/unpriv/c-st-ext.html)

## M arithmetic

Division truncates toward zero and a nonzero signed remainder has the dividend's sign.
For a zero divisor, the quotient has every bit set and the remainder is the dividend.
Signed minimum divided by −1 returns the minimum with remainder zero. Word operations
ignore the upper 32 bits of inputs and sign-extend the low 32-bit result, including DIVUW
and REMUW. These cases retire normally. [RISC-V M extension specification](https://docs.riscv.org/reference/isa/v20240411/unpriv/m-st-ext.html)

## Linux-style ECALLs

| Number | Operation | Semantics |
| --- | --- | --- |
| 64 | write | Capture bytes for fd 1 or 2. Guest a0 receives byte count or -EBADF, -EFAULT or -ENOSPC. Writes are all-or-nothing under the output cap. |
| 93 | exit | Stop with the low eight bits of a0. |
| 94 | exit_group | Same behavior for the single hart. |

Any other syscall stops with an unsupported-syscall fault. Arguments use a0–a2 and the syscall number uses a7. This initial ABI is for freestanding test programs.
