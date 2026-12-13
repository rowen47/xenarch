# ADR 0001 — C++20 for the initial core

Status: accepted.

GCC/G++ 13.3, GNU Make 4.3 and Python 3.12 are available. No Rust toolchain was found on PATH or in the usual per-user Rust installation directories. Rust would improve static memory safety and is a sensible option for future isolated components. C can build locally but would require manual lifetime and bounds discipline throughout. C++20 offers owned buffers, spans and value-typed results within the installed toolchain.

Use standard-library storage and explicit guest bounds checks. Avoid pointer casts from guest addresses and signed-overflow-dependent arithmetic. Use GCC sanitizers as a second check. Python generates fixtures and supports optional external oracles. No dependency installation is required.
