"""Controlled A64 encodings used by portable regressions and QEMU comparison."""

from dataclasses import dataclass
import random
import struct

from fixtures import DATA, MASK, elf_text

SVC = 0xD4000001
MEMORY_SIZE = 512


def mov(rd, imm, half=0):
    return 0xD2800000 | half << 21 | imm << 5 | rd


def add(rd, rn, imm, *, sf=1, sub=False, flags=False):
    return 0x11000000 | sf << 31 | sub << 30 | flags << 29 | imm << 10 | rn << 5 | rd


def mem(rt, rn, offset, *, size=3, load=True):
    return 0x39000000 | size << 30 | load << 22 | (offset >> size) << 10 | rn << 5 | rt


def indexed(rt, rn, rm, *, option=3, scaled=False, size=3, load=True):
    return (0x38200800 | size << 30 | load << 22 | rm << 16 | option << 13 |
            scaled << 12 | rn << 5 | rt)


def writeback(rt, rn, offset, *, pre=False, size=3, opc=1):
    return (0x38000400 | size << 30 | opc << 22 | (offset & 511) << 12 |
            pre << 11 | rn << 5 | rt)


def pair(rt, rt2, rn, offset=0, *, mode=2, wide=True, load=True):
    return (0x28000000 | wide << 31 | mode << 23 | load << 22 |
            (offset // (8 if wide else 4) & 127) << 15 | rt2 << 10 | rn << 5 | rt)


def vector_pair(rt, rt2, rn, offset=0, *, mode=2, quad=True, load=True):
    return (0x2c000000 | (2 if quad else 1) << 30 | mode << 23 | load << 22 |
            (offset // (16 if quad else 8) & 127) << 15 | rt2 << 10 | rn << 5 | rt)


def branch(offset, condition=None):
    if condition is None:
        return 0x14000000 | ((offset // 4) & 0x3FFFFFF)
    return 0x54000000 | (((offset // 4) & 0x7FFFF) << 5) | condition


def div(rd, rn, rm, *, sf=1, signed=False):
    return 0x1AC00800 | sf << 31 | rm << 16 | signed << 10 | rn << 5 | rd


def select(rd, rn, rm, cond, *, sf=1, else_op=0):
    return (0x1A800000 | sf << 31 | (else_op >> 1) << 30 | rm << 16 |
            cond << 12 | (else_op & 1) << 10 | rn << 5 | rd)


def end(status):
    return [mov(0, status), mov(8, 93), SVC]


def write(length):
    return [mov(0, 1), add(1, 28, 0), mov(2, length), mov(8, 64), SVC]


@dataclass(frozen=True)
class Case:
    name: str
    words: tuple
    data: bytes
    output: bytes | None = None
    status: int = 0
    fault: str | None = None
    fault_address: int | None = None
    partial_store: tuple[int, bytes] | None = None

    def elf(self):
        code = struct.pack(f"<{len(self.words)}I", *self.words)
        return elf_text(code, self.data, compressed=False, machine=183)


def setup():
    # Linux-user initial SP and NZCV are environment choices. Normalize both.
    return [mov(28, DATA >> 16, 1), add(31, 28, MEMORY_SIZE), 0xAB1F03FF]


def vector_case():
    # Build independently specified arithmetic/flag outcomes directly.
    operands = (1 << 63, MASK, 0x80000000, 0xffffffff)
    words = setup()
    words += [mem(i + 3, 28, i * 8) for i in range(4)]
    words += [
        div(7, 3, 4, signed=True),         # INT64_MIN / -1
        div(8, 5, 6, sf=0, signed=True),   # INT32_MIN / -1 zero-extends
        div(9, 3, 31, signed=True),        # zero divisor
        add(10, 6, 1, sf=0, flags=True),   # W carry and zero
        select(11, 31, 31, 2, else_op=1), # CS true
        add(12, 5, 1, sf=0, sub=True, flags=True),
        select(13, 4, 31, 6),             # VS true
        add(31, 31, 16, sub=True),        # SP
        mem(13, 31, 8, load=False),
        mem(14, 31, 8),
        add(31, 31, 16),
    ]
    values = (1 << 63, 0x80000000, 0, 0, 0, 0x7fffffff, MASK, MASK)
    words += [mem(i + 7, 28, i * 8, load=False) for i in range(len(values))]
    words += write(len(values) * 8) + end(37)
    data = struct.pack("<4Q", *operands).ljust(MEMORY_SIZE, b"\x00")
    return Case("vectors", tuple(words), data, struct.pack("<8Q", *values), 37)


def generated(seed):
    rng = random.Random(seed)
    words = setup()
    values = [0, 1, MASK, 1 << 63, 0x80000000] + [rng.getrandbits(64) for _ in range(59)]
    words += [mem(i, 28, i * 8) for i in range(20)]
    for _ in range(72):
        rd, rn, rm = [rng.randrange(20) for _ in range(3)]
        sf = rng.randrange(2)
        choice = rng.randrange(8)
        if choice == 0:
            words.append(add(rd, rn, rng.randrange(4096), sf=sf, sub=rng.choice((0, 1)), flags=True))
        elif choice == 1:
            words.append(div(rd, rn, rm, sf=sf, signed=rng.choice((0, 1))))
        elif choice == 2:
            words.append(select(rd, rn, rm, rng.randrange(16), sf=sf, else_op=rng.randrange(4)))
        elif choice == 3:
            words.append(0x0A000000 | sf << 31 | rng.randrange(4) << 29 | rng.randrange(4) << 22 |
                         rng.randrange(2) << 21 | rm << 16 | rng.randrange(32 << sf) << 10 | rn << 5 | rd)
        elif choice == 4:
            words.append(0x1B000000 | sf << 31 | rm << 16 | rng.randrange(20) << 10 | rn << 5 | rd)
        elif choice in (5, 6):
            size = rng.randrange(4)
            words.append(mem(rd, 28, rng.randrange(MEMORY_SIZE >> size) << size, size=size, load=choice == 5))
        else:
            words.extend((branch(8, rng.randrange(16)), add(rd, rn, 1, sf=sf)))
    words.extend(write(32) + end(0))
    return Case(f"generated-{seed:x}", tuple(words), struct.pack("<64Q", *values))


def native_cases():
    # Exercise flag preservation, ordinary and inverted conditions, and W results.
    condition_words = setup() + [
        mov(4, 1), add(31, 4, 2, sub=True, flags=True),  # N, borrow, no overflow
        select(5, 4, 31, 3), branch(8, 4), mov(5, 99),
        add(5, 5, 1, sf=0, sub=True, flags=True),       # Z, no borrow
        select(6, 4, 31, 1, sf=0, else_op=2),
        select(7, 31, 4, 1, sf=0, else_op=3),
        0xEA04009F,                                   # ANDS XZR,X4,X4 clears C and V.
        0xB5000047, mov(7, 99),                        # CBNZ X7,+8
    ]
    yield Case("native-conditions", tuple(condition_words + end(0)), bytes(MEMORY_SIZE))

    index_words = setup() + [mov(4, 2), 0x92800005, add(9, 28, 8), mov(7, 19), branch(4)]
    index_words += [
        indexed(7, 28, 4, option=2, scaled=True, load=False),  # UXTW
        indexed(10, 9, 5, option=6, scaled=True),             # SXTW -1
        indexed(11, 28, 4, scaled=True),                      # X index
        indexed(12, 31, 5, option=7, scaled=True),            # SXTX and SP
    ]
    yield Case("native-indexed", tuple(index_words + end(0)), bytes([31]) * MEMORY_SIZE)
    yield writeback_case()
    yield Case("thread-pointer", tuple(setup() + [
        mov(4, 0x1234), 0xd51bd044, 0xd53bd045, 0xd53bd05f, 0xd51bd05f, 0xd53bd046, *end(0),
    ]), bytes(MEMORY_SIZE))
    yield floating_point_case()
    yield Case("simd-memory", tuple(setup() + [
        mov(4, 0x7fa7),
        0x4e010c80, 0x0e010c81,             # DUP V0.16B,V1.8B from W4
        0x4e083c05, 0x4e183c26,             # UMOV low V0.D, upper V1.D
        add(9, 28, 64),
        vector_pair(0, 1, 9, -32, mode=3, load=False),
        vector_pair(2, 3, 9, 32, mode=1),
        vector_pair(3, 2, 9, quad=False, load=False),
        vector_pair(4, 5, 9, quad=False),
        vector_pair(4, 5, 9, 32, load=False),
        *end(0),
    ]), bytes(MEMORY_SIZE))
    yield Case("stdio-abi", tuple(setup() + [
        0x3dc0039f,  # LDR Q31,[X28]
        0x3d80079f,  # STR Q31,[X28,#16]
        add(9, 28, 16),
        0x3cc10d3e,  # LDR Q30,[X9,#16]!
        0x3c81053e,  # STR Q30,[X9],#16
        0xfd40039f,  # LDR D31,[X28] clears the upper half.
        0x3d800b9f,  # STR Q31,[X28,#32]
        0xfd00139e,  # STR D30,[X28,#32]
        mov(4, 0x81), 0x5ac00085, 0xdac00086, 0x5ac01087, 0xdac013e8,
        0x7a410887,  # CCMP W4,#1,#7,EQ (true from setup)
        0xfa43108a,  # CCMP X4,X3,#10,NE
        0xba440088,  # CCMN X4,X4,#8,EQ (false)
        0x13850c8b,  # EXTR W11,W4,W5,#3
        0x93c5fc8c,  # EXTR X12,X4,X5,#63
        0x1385008d,  # EXTR W13,W4,W5,#0
        0xd503241f, 0xd503245f, 0xd503249f, 0xd50324df,  # BTI hints without guarded pages
        mov(30, 0x4321),
        0xd503233f, 0xd50323bf,  # PACIASP/AUTIASP preserve LR without FEAT_PAuth.
        *end(0),
    ]), bytes(range(MEMORY_SIZE // 2)) * 2)


def floating_point_case():
    def quad(reg, offset, load=True):
        return 0x3d800380 | load << 22 | (offset // 16) << 10 | reg

    def compare(left, right=0, *, wide=True, signal=False, zero=False):
        return 0x1e202000 | wide << 22 | right << 16 | left << 5 | signal << 4 | zero << 3

    operands = struct.pack("<8Q", 0xbff0000000000000, 0x1234567887654321,
                           0x3ff0000000000000, 0xffeeddccbbaa0099,
                           0x7ff8000000000001, 0x7ff0000000000001,
                           0x8000000000000000, 1)
    words = setup() + [
        quad(0, 0), quad(1, 16), quad(2, 32), quad(3, 48),
        0x9e660005, 0x9eae0006, 0x9e6700a4, 0x9eaf00c4, quad(4, 64, False),
        0x1e260007, 0x1e2700e4, quad(4, 80, False),
        0x1e604004, quad(4, 96, False),       # FMOV D4,D0
        0x1e204024, quad(4, 112, False),      # FMOV S4,S1
        0x4ea11c04, quad(4, 128, False),      # ORR V4.16B,V0.16B,V1.16B
        0x0ea11c04, quad(4, 144, False),      # ORR V4.8B,V0.8B,V1.8B
        0xd53b4407, 0xd51b443f,             # Read default FPCR and clear FPSR.
        compare(0, 1), compare(1, 0), compare(3, zero=True),
        compare(2, 1), 0xd53b4428,          # Quiet NaN leaves IOC clear.
        compare(2, 1, signal=True), 0xd53b4429,
        compare(0, 0), 0xd53b442a,          # IOC remains sticky.
        0xd51b443f, 0x9eae0045, 0x9e6700a4, compare(4, 1), 0xd53b442b,
        mov(5, 1), 0x1e2700a4, compare(4, wide=False, zero=True), # Positive subnormal.
        mov(5, 0x7f80, 1), 0x1e2700a4, compare(4, wide=False, zero=True), # +infinity.
        mov(5, 0xffff), 0xd51b4425, 0xd53b442c,
        *end(0),
    ]
    return Case("floating-point-abi", tuple(words), operands.ljust(MEMORY_SIZE, b"\x00"))


def writeback_case():
    words = setup() + [add(9, 28, 24), mov(4, 0xff80), mov(5, 0xbeef),
                       add(31, 28, 128), branch(4)]
    words += [
        pair(4, 5, 31, -16, mode=3, load=False), # STP pre-index with SP
        pair(6, 7, 31, 16, mode=1),             # LDP post-index with SP
        pair(4, 31, 9, -8, mode=3, wide=False, load=False),
        pair(9, 8, 9, wide=False),               # offset LDP may alias base
        add(11, 9, 0),
        add(9, 28, 49),
        writeback(4, 9, -1, pre=True, size=0, opc=0),
        writeback(10, 9, 4, size=0, opc=3),     # signed byte into W10
        writeback(31, 9, 0, size=2),            # discarded load still accesses memory
    ]
    words += [mem(reg, 28, 8 * i, load=False) for i, reg in enumerate((6, 7, 11, 8, 10))]
    expected = struct.pack("<5Q", 0xff80, 0xbeef, 0xff80, 0, 0xffffff80)
    return Case("native-writeback", tuple(words + write(len(expected)) + end(0)),
                bytes(MEMORY_SIZE), expected)


def faults():
    data = bytes(MEMORY_SIZE)
    prefix = setup()
    yield Case("illegal", tuple(prefix + [0xffffffff]), data, fault="illegal-instruction")
    yield Case("breakpoint", tuple(prefix + [0xd4200000]), data, fault="breakpoint")
    yield Case("write-rx", tuple(prefix + [mov(1, 1, 1), mem(0, 1, 0, load=False)]), data,
               fault="store-access-fault")
    yield Case("read-gap", tuple(prefix + [mov(1, 4, 1), mem(0, 1, 0)]), data,
               fault="load-access-fault")
    yield Case("exclusive-read-gap", tuple(prefix + [mov(9, 4, 1), 0xc85f7d25]), data,
               fault="load-access-fault", fault_address=0x40000)
    yield Case("guard-write-rx", tuple(prefix + [mov(1, DATA >> 16, 1), branch(4),
        mem(0, 1, 0, load=False), mov(1, 1, 1), branch(-8)]), data,
        fault="store-access-fault")
    yield Case("guard-index-unmapped", tuple(prefix + [mov(4, 0), mov(7, 7), branch(4),
        indexed(7, 28, 4, option=2, scaled=True, load=False), mov(4, 0x8000), branch(-8)]),
        data, fault="store-access-fault", fault_address=DATA + (0x8000 << 3))
    # Faults at the next virtual page are visible in both ELF loaders. The
    # first successful iteration compiles a pair for the previous address.
    page = bytes(4096)
    yield Case("simd-pair-store-gap", tuple(prefix + [
        mov(4, 0xa7), 0x4e010c80, add(9, 28, 1), add(9, 9, 4095),
        vector_pair(0, 0, 9, -16, mode=3, load=False),
    ]), page, fault="store-access-fault", fault_address=DATA + 4096,
        partial_store=(4080, b"\xa7" * 16))
    for load in (False, True):
        suffix = "load" if load else "store"
        cause = suffix + "-access-fault"
        first = None if load else (4088, struct.pack("<Q", 0x62))
        yield Case(f"guard-pair-{suffix}", tuple(prefix + [add(9, 28, 4080), mov(4, 0x31),
            mov(5, 0x43), branch(4), pair(4, 5, 9, 8, mode=1, load=load),
            mov(4, 0x62), branch(-8)]), page, fault=cause, fault_address=DATA + 4096,
            partial_store=first)
    yield Case("guard-writeback-load", tuple(prefix + [add(9, 28, 4088), branch(4),
        writeback(4, 9, 8), branch(-4)]), page, fault="load-access-fault", fault_address=DATA + 4096)


def integration(executable, directory):
    import subprocess
    directory.mkdir(parents=True, exist_ok=True)
    cases = [vector_case(), writeback_case(), *faults()]
    for case in cases:
        fixture = directory / (case.name + ".elf")
        fixture.write_bytes(case.elf())
        for backend in ("interpreter", "blocks", "native"):
            result = subprocess.run([executable, "--backend", backend, "--stats", fixture],
                                    capture_output=True, timeout=10)
            if case.fault:
                assert result.returncode == 125 and case.fault.encode() in result.stderr, result
            else:
                assert (result.returncode, result.stdout) == (case.status, case.output), result
            if backend == "native":
                assert b"native-retired=0\n" not in result.stderr, result
    print(f"AArch64 arithmetic and writeback vectors and {len(cases) - 2} fault cases passed on all three backends")


if __name__ == "__main__":
    import sys
    from pathlib import Path
    integration(Path(sys.argv[1]).resolve(), Path(sys.argv[2]))
