# Known limitations

- ELF accepts only ELF64 little-endian, static RISC-V ET_EXEC with base ABI flags. The loader rejects dynamic/interpreter and TLS headers, writable-executable or overlapping load regions, and executable stacks. Section headers and ISA attribute contents are outside loader validation. Instruction support is checked as execution reaches each word.
- Memory is region-based and byte-granular. It does not model Linux page rounding, demand paging, mappings that change permissions or self-modifying code. It deliberately traps misaligned data access.
- The stack is a fixed zeroed region with a 16-byte-aligned SP. There is no Linux startup vector, auxv, dynamic linker, libc startup support, process/thread model, signal handling or time/input source.
- Trace exposes PC, instruction word, next PC or fault. Automated register/memory delta capture and debugger integration are future work.
- The block backend caches portable semantic operations. Native code generation, eviction policies beyond direct mapping, block chaining and multi-architecture runtime profiles remain future work.
- QEMU checks compare full captured output and exit status for covered guests. They do not establish instruction-by-instruction equivalence or formal ISA compliance. Architectural certification tests, general-purpose fuzzing and security audits remain pending.
