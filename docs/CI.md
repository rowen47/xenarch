# Linux continuous integration

[Linux verification](../.github/workflows/linux.yml) runs on branch pushes, pull requests, and manual dispatch. It uses GitHub-hosted Ubuntu 24.04, GCC 13 and Python 3.12. Hosted image updates can change toolchain patch versions. Checkout is pinned by commit, uses the built-in read-only repository token, and leaves no persistent Git credentials in the checkout.

| Job | Coverage |
| --- | --- |
| Regression | `make test` builds and exercises the interpreter, portable blocks and native backend. It covers the built-in instruction, ELF, CLI and Python arithmetic fixtures, plus the startup ABI, virtual descriptors and mapping invalidation. |
| Sanitizers | `make sanitize` repeats the regression suite under AddressSanitizer and UndefinedBehaviorSanitizer. Leak detection stays enabled on the hosted runner. |
| QEMU lockstep | The runner extracts Ubuntu QEMU user-mode `1:8.2.2+ds-0ubuntu1.20` from a dated public Ubuntu snapshot, checks the package SHA-256, and then checks the executable SHA-256 through the existing harness. It compares RV64 and AArch64 instruction state and multi-instruction native exits over private Unix-domain sockets. AArch64 comparisons include NZCV. A missing reference or a checksum mismatch fails this job. |

Optional LLVM MC decoding, RV64 assembler/linker fixtures, and the process-level QEMU comparisons in `make test` run only when the corresponding tools are present. Those optional paths report skips. The dedicated QEMU job also compares complete exclusive instruction sequences in a separate process run. QEMU's AArch64 debugger single-step can clear the exclusive monitor between instructions.

The upstream RV64 architectural signatures, cross-compiled dual-architecture C guests, static sbase and BusyBox utility comparisons, and release benchmarks require additional local tooling. All CI guest inputs are controlled fixtures. CI uses workspace-local dependencies and requires no developer-supplied credentials. [Release tooling](../RELEASE.md#optional-local-tools) · [Static application build](STATIC_APP.md)
