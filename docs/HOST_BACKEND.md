# Host backend guide

The Linux x86-64 emitter implements a bounded prefix of shared IR. Lower a
new operation only when its width, operand modifiers, flags and fault behavior
are preserved. The emitter can decline any operation and let the dispatcher
resume through the checked interpreter. Native trace requests use the shared
per-instruction path.

A leaf receives pointers to the integer bank and NZCV, and returns the guest
PC and completed instruction count in the System V ABI. Native flag producers
materialize NZCV before any exit. Native condition consumers consult that
guest value rather than carrying host flags across instructions. Guarded memory uses only a
sampled permitted contiguous backing region after an alignment and range
check. Supported index operands use the same scaling and sign/zero-extension
as the interpreter. SP-based access also checks the original SP alignment.
A guard failure must precede all effects of the attempted instruction.
Writeback uses a scratch register until memory completes. A native pair
checks both elements against one region before either access. A guard
exit resumes at the pair so the portable path can report the failing
element and preserve an earlier successful STP transfer.

Each cache belongs to one execution and profile. A guest mapping syscall ends
its block and invalidates cached leaves when it changes any data mapping.
This prevents reuse of pointers into removed or resized backing storage.
Code pages transition from writable to executable before being called, and
the cache owns their lifetime. A persistent cache would require explicit
architecture, mapping identity and executable-content invalidation.
