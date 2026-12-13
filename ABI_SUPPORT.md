# Supported Linux user-mode ABI

| Profile | ELF | Stack slot | Syscall number | Arguments and result |
| --- | --- | --- | --- | --- |
| RV64IM / RV64IMC | RISC-V ELF64 LE soft-float ET_EXEC, optional RVC flag | x2 | x17 | x10–x12; result in x10 |
| AArch64 integer subset | AArch64 ELF64 LE ET_EXEC, flags zero | SP | x8 | x0–x2; result in x0 |

Both profiles initialize an empty aligned stack and accept controlled
freestanding executables. The syscall effects are `write` to fd 1/2
and `exit` / `exit_group`. RV64 uses ECALL. A64 uses SVC #0.
Filesystem access, a libc startup stack, dynamic linking, threads, signals
and vector state are outside the supported execution profile.
