"""Test the CLI with generated ELF binaries and an independent arithmetic oracle."""

import ctypes
import ctypes.util
import errno
from pathlib import Path
import random
import shutil
import struct
import subprocess
import sys

from fixtures import (
    DATA, ECALL, MASK, TEXT, addi, branch, branch_and_bss, elf, hello,
    immediate, lui, register, store, terminate, write,
)


def signed(value, width):
    value %= 1 << width
    return value if value < 1 << (width - 1) else value - (1 << width)


def arithmetic():
    """Compare all binary and immediate integer ALU families using Python integers."""
    reg64 = [
        (0, 0, lambda a, b: a + b),
        (0, 32, lambda a, b: a - b),
        (1, 0, lambda a, b: a << (b % 64)),
        (2, 0, lambda a, b: signed(a, 64) < signed(b, 64)),
        (3, 0, lambda a, b: a < b),
        (4, 0, lambda a, b: a ^ b),
        (5, 0, lambda a, b: a >> (b % 64)),
        (5, 32, lambda a, b: signed(a, 64) >> (b % 64)),
        (6, 0, lambda a, b: a | b),
        (7, 0, lambda a, b: a & b),
    ]
    reg32 = [
        (0, 0, lambda a, b: a + b),
        (0, 32, lambda a, b: a - b),
        (1, 0, lambda a, b: a << (b % 32)),
        (5, 0, lambda a, b: (a % (1 << 32)) >> (b % 32)),
        (5, 32, lambda a, b: signed(a, 32) >> (b % 32)),
    ]
    rng = random.Random(0x58454E)
    for opcode, width, operations in [(0x33, 64, reg64), (0x3B, 32, reg32),
                                       (0x13, 64, reg64), (0x1B, 32, reg32)]:
        words, data, expected = [lui(5, DATA), lui(16, DATA + 4096)], [], []
        for f3, f7, model in operations:
            if opcode in (0x13, 0x1B) and f3 == 0 and f7:
                continue
            for index in range(16):
                a = [0, MASK, 1 << 63, 1 << 31][index] if index < 4 else rng.getrandbits(64)
                b = [0, MASK, 63, 32][index] if index < 4 else rng.getrandbits(64)
                data.extend((a, b))
                words.append(immediate(0x03, 6, 3, 5, 0))
                if opcode in (0x33, 0x3B):
                    words.append(immediate(0x03, 7, 3, 5, 8))
                    words.append(register(opcode, 8, f3, 6, 7, f7))
                else:
                    if f3 in (1, 5):
                        b %= width
                        encoded = b | (f7 << 5)
                    else:
                        encoded = b % 4096
                        b = signed(encoded, 12) & MASK
                    words.append(immediate(opcode, 8, f3, 6, encoded))
                words += [store(3, 8, 16, 0), addi(5, 5, 16), addi(16, 16, 8)]
                result = model(a, b)
                expected.append(signed(result, width) & MASK)
        data_bytes = struct.pack(f"<{len(data)}Q", *data).ljust(4096, b"\x00")
        output = struct.pack(f"<{len(expected)}Q", *expected)
        words += [lui(11, DATA + 4096)] + write(1, len(output)) + terminate(0)
        yield words, elf(words, data_bytes, len(output)), output


def m_expected(funct3, a, b, width):
    a, b = a % (1 << width), b % (1 << width)
    sa, sb = signed(a, width), signed(b, width)
    if funct3 < 4:
        product = (a * b, sa * sb, sa * b, a * b)[funct3]
        return product if funct3 == 0 else product >> width
    if b == 0:
        return -1 if funct3 < 6 else a
    if funct3 in (4, 6):
        quotient = abs(sa) // abs(sb)
        if (sa < 0) != (sb < 0):
            quotient = -quotient
        return quotient if funct3 == 4 else sa - sb * quotient
    return (a // b) if funct3 == 5 else (a % b)


def arithmetic_m():
    """Arbitrary-precision reference including architectural exceptional operands."""
    for width, opcode, functions in [(64, 0x33, range(8)), (32, 0x3B, (0, 4, 5, 6, 7))]:
        minimum = 1 << (width - 1)
        rng = random.Random(0x4d00 + width)
        edges = [(0, 0), (1, 0), (MASK, 0), (minimum, 0), (minimum, MASK),
                 (minimum, minimum), (MASK, MASK), (MASK - 6, 3), (7, MASK - 2),
                 (MASK - 6, MASK - 2), (minimum - 1, 2), (0xffffffff, 1),
                 (0xaabbccdd80000000, 0x100000000)]
        words, data, output = [lui(5, DATA), lui(16, DATA + 4096)], [], []
        for f3 in functions:
            for a, b in edges + [(rng.getrandbits(64), rng.getrandbits(64)) for _ in range(11)]:
                data.extend((a, b))
                words += [
                    immediate(0x03, 6, 3, 5, 0), immediate(0x03, 7, 3, 5, 8),
                    register(opcode, 8, f3, 6, 7, 1),
                    store(3, 8, 16, 0), addi(5, 5, 16), addi(16, 16, 8),
                ]
                output.append(signed(m_expected(f3, a, b, width), width) & MASK)
        data_bytes = struct.pack(f"<{len(data)}Q", *data).ljust(4096, b"\x00")
        expected = struct.pack(f"<{len(output)}Q", *output)
        words += [lui(11, DATA + 4096)] + write(1, len(expected)) + terminate(0)
        yield words, elf(words, data_bytes, len(expected)), expected


def llvm_oracle(words):
    """Cross-check widths of the generated RV64I corpus using the installed LLVM MC."""
    path = ctypes.util.find_library("LLVM-18") or ctypes.util.find_library("LLVM-17")
    for candidate in filter(None, [path, "libLLVM.so.18.1", "libLLVM-17.so.1"]):
        try:
            library = ctypes.CDLL(candidate)
            break
        except OSError:
            continue
    else:
        print("SKIP LLVM MC differential decode (LLVM library unavailable)")
        return
    for name in ("TargetInfo", "TargetMC", "Disassembler"):
        initialize = getattr(library, f"LLVMInitializeRISCV{name}")
        initialize.restype = None
        initialize()
    create = library.LLVMCreateDisasmCPUFeatures
    create.argtypes = [ctypes.c_char_p] * 3 + [ctypes.c_void_p, ctypes.c_int] + [ctypes.c_void_p] * 2
    create.restype = ctypes.c_void_p
    context = create(b"riscv64", b"generic-rv64", b"-c,+m", None, 0, None, None)
    assert context, "LLVM could not create an RV64 disassembler"
    decode = library.LLVMDisasmInstruction
    decode.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint64,
                       ctypes.c_uint64, ctypes.c_void_p, ctypes.c_size_t]
    decode.restype = ctypes.c_size_t
    dispose = library.LLVMDisasmDispose
    dispose.argtypes = [ctypes.c_void_p]
    dispose.restype = None
    buffer = ctypes.create_string_buffer(128)
    try:
        for index, word in enumerate(words):
            data = ctypes.create_string_buffer(struct.pack("<I", word))
            assert decode(context, data, 4, TEXT + index * 4, buffer, len(buffer)) == 4, hex(word)
        for word in [0, 0xFFFFFFFF, 0x00000001, 0x04001013, 0x00007003, 0x00004023]:
            data = ctypes.create_string_buffer(struct.pack("<I", word))
            assert decode(context, data, 4, TEXT, buffer, len(buffer)) == 0, hex(word)
    finally:
        dispose(context)
    print(f"LLVM MC ({library._name}) decoded {len(words)} fixture words and rejected 6 malformed words")


def run_suite(executable, output_dir):
    output_dir.mkdir(parents=True, exist_ok=True)
    cases = 0
    qemu_cases = 0
    qemu = shutil.which("qemu-riscv64") or shutil.which("qemu-riscv64-static")

    def case(name, binary, status, stdout=b"", stderr=b"", options=(), differential=False,
             exact_stderr=True):
        nonlocal cases, qemu_cases
        fixture = output_dir / f"{name}.elf"
        fixture.write_bytes(binary)
        result = subprocess.run([executable, *options, fixture], capture_output=True, timeout=10)
        assert result.returncode == status and result.stdout == stdout, (
            name, result.returncode, result.stderr, result.stdout[:80])
        assert (result.stderr == stderr if exact_stderr else stderr in result.stderr), (
            name, result.stderr)
        for backend in ("blocks", "native", "adaptive"):
            alternate = subprocess.run([executable, "--backend", backend, *options, fixture],
                                       capture_output=True, timeout=10)
            stderr_output = alternate.stderr
            if backend in ("native", "adaptive") and "--stats" in options:
                lines = stderr_output.splitlines(keepends=True)
                counts = [line for line in lines if line.startswith(b"native-retired=")]
                assert len(counts) == 1
                if "--trace" in options:
                    assert counts[0] == b"native-retired=0\n"
                stderr_output = b"".join(line for line in lines if not line.startswith(b"native-"))
            assert (alternate.returncode, alternate.stdout, stderr_output) == (
                result.returncode, result.stdout, result.stderr), (name, backend, alternate.stderr)
        cases += 4
        if differential and qemu:
            fixture.chmod(fixture.stat().st_mode | 0o100)  # qemu-user requires execute permission.
            reference = subprocess.run([qemu, fixture], capture_output=True, timeout=10)
            assert (reference.returncode, reference.stdout, reference.stderr) == (
                result.returncode, result.stdout, result.stderr), (name, reference.returncode, reference.stdout[:80], reference.stderr)
            qemu_cases += 1
        return result

    words, image = hello()
    case("hello", image, 42, b"hello from RV64I\n", differential=True)
    first = case("deterministic-trace", image, 42, b"hello from RV64I\n", b"retired=8\n",
                 ("--trace", "--stats"), exact_stderr=False)
    second = case("deterministic-trace", image, 42, b"hello from RV64I\n", first.stderr,
                  ("--trace", "--stats"))
    assert first.stderr == second.stderr and b"word=0x00000073" in first.stderr
    case("zero-limit", image, 124, stderr=b"instruction limit reached", options=("--max-instructions", "0"),
         exact_stderr=False)
    case("six-limit", image, 124, b"hello from RV64I\n", b"instruction limit reached",
         options=("--max-instructions", "6"), exact_stderr=False)
    invalid_after_nop = elf([addi(5, 0, 7), 0xFFFFFFFF])
    case("budget-before-illegal", invalid_after_nop, 124, stderr=b"pc=0x11004",
         options=("--max-instructions", "1"), exact_stderr=False)
    case("illegal-after-nop", invalid_after_nop, 125, stderr=b"illegal-instruction pc=0x11004",
         options=("--max-instructions", "2"), exact_stderr=False)
    one_nop = elf([addi(5, 0, 7)])
    case("budget-before-fetch-fault", one_nop, 124, stderr=b"pc=0x11004",
         options=("--max-instructions", "1"), exact_stderr=False)
    case("fetch-fault-after-nop", one_nop, 125, stderr=b"instruction-access-fault pc=0x11004",
         exact_stderr=False)
    case("invalid-elf", image[:63], 125, stderr=b"ELF file size", exact_stderr=False)
    bss_words, bss_image = branch_and_bss()
    words += bss_words
    case("branch-and-bss", bss_image, 55, differential=True)
    dual = [lui(11, DATA)] + write(2, 3) + write(1, 3) + terminate(-1)
    case("both-descriptors", elf(dual, b"abc"), 255, b"abc", b"abc", differential=True)
    for name, fd, length, address, options, expected in [
        ("bad-fd", 3, 1, DATA, (), errno.EBADF),
        ("bad-pointer", 1, 1, 0, (), errno.EFAULT),
        ("zero-write", 1, 0, 0, (), 0),
        ("output-budget", 1, 1, DATA, ("--max-output", "0"), errno.ENOSPC),
    ]:
        check = [lui(11, address)] + write(fd, length) + [
            addi(5, 0, -expected), branch(1, 10, 5, 16)
        ] + terminate(0) + terminate(1)
        case(name, elf(check, b"A"), 0, options=options)
    case("unknown-syscall", elf([addi(17, 0, 999), ECALL]), 125,
         stderr=b"unsupported-syscall pc=0x11004", exact_stderr=False)
    for index, (code, binary, expected) in enumerate(arithmetic()):
        words += code
        case(f"arithmetic-{index}", binary, 0, expected, differential=True)
    for index, (code, binary, expected) in enumerate(arithmetic_m()):
        words += code
        case(f"arithmetic-m-{index}", binary, 0, expected, differential=True)
    assembler = shutil.which("riscv64-linux-gnu-as")
    linker = shutil.which("riscv64-linux-gnu-ld")
    if assembler and linker:
        obj = output_dir / "guest.o"
        linked = output_dir / "guest-linked.elf"
        source = Path(__file__).with_name("guest.S")
        subprocess.run([assembler, "-march=rv64i", "-mabi=lp64", "-o", obj, source],
                       check=True, timeout=10)
        subprocess.run([linker, "-m", "elf64lriscv", "-static", "--no-relax", "-o", linked, obj],
                       check=True, timeout=10)
        case("assembled", linked.read_bytes(), 23, b"assembled RV64I\n", differential=True)
    else:
        print("SKIP GNU assembler/linker fixture (RV64 binutils unavailable)")
    print(f"{cases} CLI fixture runs passed, including 448 I and 312 M arithmetic vectors per backend")
    llvm_oracle(words)
    if qemu:
        print(f"{qemu_cases} QEMU user-mode exit/output comparisons passed")
    else:
        print("SKIP QEMU user-mode differential execution (qemu-riscv64 unavailable)")


if __name__ == "__main__":
    run_suite(Path(sys.argv[1]).resolve(), Path(sys.argv[2]))
