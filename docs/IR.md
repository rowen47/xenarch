# Shared execution IR

A frontend decodes one instruction into a typed operation and its length.
Register operands name slots in the machine's integer bank. Slot 0 always reads
zero and drops writes. Other slots carry 64-bit values. The frontend resolves
architectural register encodings, such as A64 SP and ZR, before lowering.

| Operation family | Shared semantics |
| --- | --- |
| Integer and multiply/divide | Explicit 64-bit, sign-extending 32-bit or zero-extending 32-bit writeback. Optional operand shift, extension or inversion. Flag writes and division-by-zero results are explicit. |
| Register fields and PC-relative values | Insert or extract selected bits, or add an offset to a masked guest PC. |
| Memory | Little-endian width and sign are explicit. Address forms can use an index, PC-relative base, or base update. Baseline A64 pairs perform ordered element transfers and commit register results and writeback after both. |
| Branch, select and jump | Compare registers, test a mask, or evaluate NZCV. A jump declares its link slot, base, target mask and target-fault boundary. |
| Environment effects | Fence, breakpoint, syscall and thread pointer access. The machine profile selects the syscall registers. |

The executor commits PC and retirement only after an instruction succeeds.
The native emitter lowers a supported prefix from the same instruction records.
A memory guard exit materializes the first unexecuted PC and the completed
count. Fault and trace reporting use the shared dispatcher.
