# ADR 0003 — Shared semantic IR for step and block execution

Status: accepted.

Decode into explicit register-machine operations. Use them immediately in the step backend and retain them in a fixed-size, execution-local block cache in the portable translator. Both backends use one executor for address checks, guest-visible effects and reporting. Cache executable bytes only through checked fetch. W^X and immutable permissions provide cache validity within a run.

Keep the instruction retirement boundary and fault path visible even in blocks. A future native backend must preserve those boundaries and pass independent lockstep tests. Preserve dispatch and frontend/backend boundaries so host machine code generation can use an existing compiler backend.
