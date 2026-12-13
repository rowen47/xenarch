# ADR 0004 — Pinned QEMU user-mode lockstep

Use Ubuntu QEMU user-mode 8.2.2, package `1:8.2.2+ds-0ubuntu1.20`, with the binary SHA-256 pinned in `tests/qemu_gdb.py`. Use the RV64 CPU with compressed instructions disabled and a private Unix-domain GDB connection. No TCP port or guest-provided debugger input is needed. The core-facing probe uses the public one-instruction execution budget and snapshots public state.

The fixture initializes SP before comparing it because QEMU sets up an actual Linux initial stack. Thereafter compare all 32 registers, PC and each byte of the 512-byte scratch range at every observable step. QEMU does not expose instruction retirement counters here. Successful completion is inferred from a single-step stop and state comparison. For terminating ECALLs, the GDB exit response and process output replace the unavailable post-exit CPU snapshot.

Trap observations use QEMU user-mode signals or its CPU exception dump for instruction alignment. Trap payloads without a debugger observation use separately specified directed operands. QEMU can perform misaligned data transfers and return Linux ENOSYS. Deliberate Xenarch policy differences have separate assertions. Select reference write descriptors carefully because QEMU exposes host FDs, including debugger transport FDs. The harness checks the reference PC and allowlists each ECALL before stepping.
