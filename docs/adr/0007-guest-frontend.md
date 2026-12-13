# ADR 0007 — Guest frontend profiles and typed writeback

A guest profile supplies the architecture identifier, decoder entry points,
instruction alignment and Linux argument register layout. ELF selection
binds the profile to a machine. The fetcher owns memory permissions and
instruction lengths. Frontends return typed operations with validated slot
indexes, access widths and explicit effects. The execution dispatcher owns
the PC, commits effects and counts retirement. The native backend selects
only operations it can lower with the same semantics.

The IR keeps register state explicit in the style of TCG guest globals and
VEX guest state operations. LLVM and Cranelift demonstrate the value of
explicit operand widths. The current bounded blocks do not need SSA or a
new register allocator. A 32-bit operation declares sign or zero extension
on writeback. Linux syscall numbering is shared while the frontend supplies
its argument registers. Tracing and faults remain on the existing shared
boundaries. [QEMU TCG](https://www.qemu.org/docs/master/devel/tcg-ops.html) ·
[LLVM IR](https://llvm.org/docs/LangRef.html) ·
[Cranelift IR](https://github.com/bytecodealliance/wasmtime/blob/main/cranelift/docs/ir.md) ·
[Valgrind VEX source](https://sourceware.org/git/?p=valgrind.git;a=tree;f=VEX)

The block cache remains execution-local. A run owns one guest profile and
one immutable map layout. The same PC in another profile or address space
cannot reuse the cached block or its embedded host pointers.
