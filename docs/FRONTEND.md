# Guest frontend guide

Provide a `GuestFrontend` descriptor with architecture ID, instruction
alignment, Linux ABI slots and fixed-width or parcel decoders. Bind an ELF
machine and flags combination to that profile and initialize the declared
stack slot. Reject unsupported or reserved encodings before lifting. Supply
valid register slots, operand widths and alignments in each decoded operation.

Use slot 0 for constant-zero operands and discarded destinations. RV64 maps
x1–x31 directly. A64 maps x0–x30 to slots 1–31 and SP to slot 32. The A64 decoder
decides whether encoding 31 selects SP or a zero operand per instruction.
Flags are written explicitly in the IR and observed as NZCV in the probe.

Verify against architectural vectors and a pinned external model. Cover
register aliasing, invalid words, alignment, syscall conventions, and exact
instruction budgets before adding native lowering.
