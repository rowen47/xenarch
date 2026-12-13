# ADR 0006 — Guarded memory lowering and mixed-width instruction records

A run fixes all guest mappings, their permissions and vector backing addresses.
A native block can therefore specialize a memory instruction to the contiguous
region containing its compile-time sampled address if the entire access fits
and the required permission is present. The x86 leaf recomputes the effective
address modulo 2^64, checks natural alignment, then subtracts the guest base and
compares the unsigned difference to `region_size - width`. The mapping cannot
wrap, so passing this comparison proves that the entire access fits. The host
backing pointer is used only after the checks. Read-only and execute-only
permissions are never widened to permit a store. W^X keeps executable bytes
immutable. A cross-region transfer, changing target, or alignment miss uses
the existing interpreter semantics.

The leaf returns PC in RAX and completed instruction count in RDX under the
System V x86-64 ABI. A guard miss returns the unexecuted instruction's PC
and excludes that instruction from retirement. The dispatcher restarts the
shared executor at the matching IR index, without replaying preceding effects.
Cache entries and embedded pointers are released at run end or eviction.
Observers have read-only access and cannot re-enter execution. [System V x86-64 ABI](https://gitlab.com/x86-psABIs/x86-64-ABI)

With the ELF RVC flag set, fetch checks the first 16-bit parcel and fetches a
second parcel for a 32-bit instruction. A missing upper parcel faults at that
parcel's address and leaves PC at the instruction start. Decode maps integer
compressed operations to the existing IR. The instruction length feeds fallthrough,
relative jumps, links, and stepping. The cache key distinguishes halfword PCs
in this profile. Images without RVC retain four-byte fetch and alignment.
[RISC-V C extension](https://docs.riscv.org/reference/isa/v20240411/unpriv/c-st-ext.html)

This decision supersedes the no-native-memory restriction in ADR 0005. Guest
memory bounds and permissions are still authoritative. The current model
requires a new lifetime and invalidation contract before guest remapping,
self-modifying code, or concurrent execution can be enabled.
