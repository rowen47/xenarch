# Host backend guide

The Linux x86-64 emitter implements a bounded prefix of shared IR. Lower a
new operation only when its width, operand modifiers, flags and fault behavior
are preserved. The emitter can decline any operation and let the dispatcher
resume through the checked interpreter. Native trace requests use the shared
per-instruction path.

A leaf receives the integer bank pointer and returns the guest PC and number
of completed instructions in the System V ABI. Guarded memory uses only a
sampled permitted contiguous backing region after an alignment and range
check. A guard failure must precede all effects of the attempted instruction.

Each cache belongs to one execution and profile. Mappings are immutable
during a run. Code pages transition from writable to executable before being
called, and the cache owns their lifetime. A persistent cache would require
explicit architecture, mapping identity and executable-content invalidation.
