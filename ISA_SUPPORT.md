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

RV64 supports the Zalrsc W/D LR and SC instructions, including acquire and release encodings, in the single-threaded guest model. AMOs, CSR instructions, instruction-fetch fences, floating-point, vector and privileged instructions are outside the profile. Unsupported and malformed encodings produce an illegal-instruction fault with the fetched word. Unflagged ELF images use four-byte fetches and IALIGN=32.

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

## AArch64 integer profile

The A64 decoder handles the following encoding families. Register options,
width restrictions and reserved subencodings are checked during decoding.

| Family | Encodings |
| --- | --- |
| Arithmetic | ADD/ADDS/SUB/SUBS in immediate, shifted-register and extended-register forms. W/X ADC, ADCS, SBC and SBCS. |
| Logic and shifts | AND/ANDS, ORR, EOR including immediate masks and shifted-register forms. BIC, ORN, EON, BICS via operand inversion. LSLV, LSRV, ASRV, RORV and immediate aliases of SBFM/UBFM. |
| Bit and move operations | MOVN, MOVZ, MOVK, SBFM, BFM, UBFM, RBIT, REV16, REV32 X, REV W/X, CLZ, EXTR |
| Multiply and divide | MADD, MSUB, SMADDL, SMSUBL, UMADDL, UMSUBL, SMULH, UMULH, SDIV, UDIV |
| Conditional selection and flags | CSEL, CSINC, CSINV, CSNEG, CCMP and CCMN with a register or immediate |
| Control | B, BL, B.cond, BR, BLR, RET, CBZ/CBNZ, TBZ/TBNZ |
| Addresses and memory | ADR, ADRP, integer LDR/STR with unsigned, unscaled, register, pre- or post-index addressing, supported signed loads, integer literal loads, and W/X LDP/STP. Excludes writeback aliases with constrained results. |
| ABI register transfers | D/Q LDR and STR with unsigned, unscaled, indexed or writeback addressing, and D/Q LDP and STP with offset or writeback |
| Floating-point and SIMD subset | S/D FMOV including scalar immediates, W/S and X/D bit moves, X moves to and from the upper D lane, vector ORR and byte DUP in 8B/16B forms, D-lane UMOV, D/2D byte-mask MOVI, 2S/4S MOVI with 32-bit shifted immediates, and immediate D SHL. S/D FCMP and FCMPE accept a register or zero. S/D FADD, FSUB and FMUL use default FPCR. SCVTF and UCVTF convert W/X integer or fixed-point inputs to S/D. MRS FPCR reads zero, and MRS/MSR FPSR expose cumulative status. |
| Scalar operations used by Lua | S/D FDIV, FSQRT, FABS, FNEG, FRINTM, FRINTP, FRINTZ, FCCMP/FCCMPE, FMADD/FMSUB/FNMADD/FNMSUB. FCVTZS and FCVTZU convert S/D to the W/X general register or S/D SIMD lane forms. |
| Scalar SIMD conversions | S/D SCVTF and UCVTF accept a signed or unsigned integer from the matching S/D lane. |
| Exclusives | W/X LDXR, LDAXR, STXR and STLXR. Constrained status/data and status/base aliases are rejected. |
| Environment | NOP, BRK, SVC #0, MRS/MSR of TPIDR_EL0, CLREX and DMB ISH. BTI, PACIASP and AUTIASP use their architectural hint behavior with guarded pages and pointer authentication absent. |

A64 W writes zero-extend, and flag-setting operations update NZCV even when Rd
discards the result. A64 division by zero yields zero. The freestanding
profile requires natural data alignment. AArch64 processes permit unaligned
ordinary transfers through checked memory. SP-based accesses still require
16-byte SP alignment, and exclusives retain natural alignment. DCZID_EL0
reports DC ZVA prohibited, so stock musl uses ordinary stores.
Baseline A64 pairs perform two element accesses. LDP updates
its destination registers only after both reads complete. STP can leave its
first store visible if the second faults. Both defer base writeback until
the transfers complete. Xenarch models ordinary single-threaded RAM and
does not advertise FEAT_LSE2.
[Arm A64 reference](https://support.arm.com/documentation/ddi0596/2021-09/Base-Instructions)

Supported arithmetic and conversion use round-to-nearest-even and gradual
underflow. Scalar arithmetic, constants and conversions use the checked
execution path for all backends. [Arm floating-point reference](https://support.arm.com/documentation/ddi0487/maa/-Part-A-Arm-Architecture-Introduction-and-Overview/-Chapter-A1-Introduction-to-the-Arm-Architecture/-A1-5-Floating-point-support)

Both architectures use a per-machine reservation for one naturally aligned
operand. Checked overlapping writes and mapping changes invalidate it. A64
store-exclusive with a failed monitor skips the data access, while RV64
SC checks write permissions. Native execution resumes after the reservation
is consumed or cleared, so native stores cannot bypass the monitor. The
single-threaded model gives no inter-thread memory-ordering guarantees.
