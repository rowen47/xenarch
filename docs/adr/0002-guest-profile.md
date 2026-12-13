# ADR 0002 — Fixed, freestanding guest profile

Status: accepted.

Use a single RV64I hart, IALIGN=32, naturally aligned data access, and byte-granular guest regions. Enforce disjoint regions and W^X. Reject dynamic linking, relocatable images and extension ABI flags. Provide a zeroed stack and initialized PC; startup code must be freestanding. Capture output by descriptor and support exit with an eight-bit status.

Keep loading, mapping, execution, environment, and CLI failure reporting separate. Bound initial file bytes, mapped bytes and program headers. Reject invalid or unsupported inputs before execution.
