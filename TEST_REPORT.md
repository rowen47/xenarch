# Verification report

Environment was Ubuntu 24.04.5 on x86-64 Linux 7.0.0-44-generic, with GCC 13.3.0 and Python 3.12.3. Independent tools were LLVM MC 18.1.3 (Ubuntu `libllvm18`), QEMU user-mode 8.2.2 (Ubuntu `1:8.2.2+ds-0ubuntu1.20`), and GNU RISC-V assembler and linker 2.42 (Ubuntu `2.42-4ubuntu2.11`).

| Check | Result |
| --- | --- |
| Core assertions | 39,664 passed per backend, covering integer instructions, x0, control flow, faults, memory permissions and segment/ELF failures. |
| Seeded properties | The core run included 50,000 decoder inputs and 5,000 ELF mutation inputs. |
| CLI and backend parity | 44 runs passed across interpreter and blocks. Cases cover exit, fd 1/2 output, errno, malformed ELF, precise faults, exact budgets and deterministic tracing. |
| Arithmetic oracle | 448 independently computed result vectors passed per backend. Python models 64- and 32-bit integer operations and guest byte order. |
| LLVM MC | Decoded 2,539 generated fixture words at the expected width and rejected six malformed words. |
| QEMU user-mode | Eight trusted ELF fixtures matched on status and captured stdout/stderr. Cases include hello, a backward branch with BSS and stack use, both output descriptors, four arithmetic fixtures, and the GNU-assembled/linked fixture. |
| GNU toolchain fixture | An RV64I/LP64 static ET_EXEC from GNU as and ld printed `assembled RV64I` and exited with status 23 under both backends and QEMU. |
| Sanitizers | The same suite passed under AddressSanitizer and UndefinedBehaviorSanitizer. LeakSanitizer could not attach in the workspace sandbox and was disabled for the passing run. |

Reproduce the baseline with `make test` and the instrumented suite with `ASAN_OPTIONS=detect_leaks=0 make sanitize` in this sandbox. With the locally unpacked reference tools used here, prefix either command with these process-local settings:

```sh
PATH="$PWD/build-tools/qemu/usr/bin:$PWD/build-tools/binutils/usr/bin:$PATH" \
  LD_LIBRARY_PATH="$PWD/build-tools/binutils/usr/lib/x86_64-linux-gnu" \
  make test
```

The reference packages are optional test inputs and are not vendored. The regular suite generates ELF fixtures with Python, so a RISC-V C cross-compiler is unnecessary. No RISC-V C cross-compiler was installed or used. QEMU comparisons cover process outcomes, LLVM MC checks decoding, and neither run substitutes for state lockstep or certification tests.

An independent optimized build in a second build directory in the same checkout produced the same CLI SHA-256 as the first build, `306af23052457cbd557aefa02609da9bbcd7a6f40f49cc22b131f886b9b7b39a`.

## Independent RV64I lockstep

`make lockstep LOCKSTEP_ARGS='--seeds 32'` passed 44 fixtures against the pinned QEMU 8.2.2 binary. It recorded 4,341 successful step comparisons, 34 process exits, seven faults, three classified environment-policy differences, 72 syscall boundaries and 258 memory-changing steps. The comparison covers all 32 GPRs, PC and a 512-byte writable region at every observable step. It uses explicit trap fixtures for illegal instructions, breakpoints, misaligned jumps and branches, fetch/load faults and stores to RX pages. See the [reference contract](docs/adr/0004-qemu-lockstep.md) for observation limits and the distinction between traps and Linux-user policy.

## RV64M

The RV64IM lockstep run with 32 seeds passed 76 fixtures, with 17,205 successful comparisons, 66 exits, seven trap cases, three policy cases, 136 syscall boundaries and 836 memory-changing steps. The suite covered all M encodings, discarded destinations, same-register operands, zero divisors, signed minimum divided by −1 and low-word operand truncation. The ordinary and ASan/UBSan suites passed 39,742 assertions per backend and 48 CLI runs, including 448 RV64I and 312 RV64M Python-oracle vectors per backend. LLVM MC decoded 4,431 fixture words and rejected six malformed words. Ten process-level QEMU comparisons passed.

## Native x86-64

`make lockstep LOCKSTEP_ARGS='--backend native --seeds 32'` passed the same 76
fixtures, including 2,769 steps that executed generated host code. Its 17,205
successful steps, 66 exits, seven faults, three policy cases, 136 syscall
boundaries and 836 memory-changing steps agreed with the independent reference.

The optimized and ASan/UBSan suites each passed 39,743 assertions for the
interpreter and portable blocks, 39,744 for native, and 72 CLI runs across all
three backends. LLVM MC and QEMU process oracle counts were unchanged from
RV64M. A cached two-instruction native loop ran under a 17-instruction budget
and reported 16 native retirements, one portable retirement, and the expected
PC and register state. Trace fallback reported zero native retirements while
matching interpreter traces. Leak detection stayed disabled due to the sandbox.

A synthetic mismatch check exercised the reducer independently of QEMU. It
preserved the original PC and differing register while reducing 12 candidate
words to two active words in 18 trials. A competing failure on another register
was not accepted as a reproduction.
